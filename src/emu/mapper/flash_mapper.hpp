#pragma once

#include <base/log.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>
#include <cstring>

namespace mite {

// A board whose PRG ROM is an SST39SF040 flash chip, which games save to by rewriting sectors. As the ROM can't
// change, the first 8 KiB pieces they write to are copied to RAM and shown in place of the ROM's: reads need no check,
// and the copies are kept as the battery RAM (cart.prg_nvram_size), followed by a byte per copy (cart.chip_ram_size)
// saying which piece it holds (+1, so that a blank save has none).
//
// Limitations:
// * writes to pieces beyond those are ignored
// * erasing the whole flash is ignored, and it can't answer with its ID, reading as ROM instead
// * $6000-$7FFF reads as the first copy on a board with flash, rather than open bus
class FlashMapper : public BasicMapper
{
protected:
    FlashMapper()
    {
        flash_copies_ = cart.prg_nvram_size != 0 ? reinterpret_cast<u8*>(mem_battery_ram().begin()) : nullptr;
    }

    bool has_flash() const
    {
        return flash_copies_ != nullptr;
    }

    // Bank switches point the CPU back at the ROM
    MITE_NEVER_INLINE void show_flash_copies()
    {
        const u8* kept = flash_copies_ + cart.prg_nvram_size;
        u8 chunk_bits = cart.prg_rom_bits - 13;
        for (u8 copy = 0; copy < cart.chip_ram_size && kept[copy] != 0; copy++) {
            u8 piece = kept[copy] - 1;
            for (u8 slot = 0; slot < 4 >> chunk_bits; slot++) {
                if (mem_banks.prg[slot].index % cart.prg_rom_bank_count == piece >> chunk_bits) {
                    u32 chunk = (u32)slot << chunk_bits | (piece & ((1 << chunk_bits) - 1));
                    prg_data[4 + chunk] = flash_copies_ + copy * FLASH_PIECE_SIZE - (0x8000 + chunk * FLASH_PIECE_SIZE);
                }
            }
        }
    }

    // As an SST39SF040's commands. The chip needs time for what it's told, which games wait for by
    // reading until two reads agree: here it's done at once.
    MITE_COLD void flash_write(u16 addr, u8 val)
    {
        u32 bank_offset = addr & ((1u << cart.prg_rom_bits) - 1);
        u32 chip_addr = ((u32)mem_banks.prg[(addr & 0x7FFF) >> cart.prg_rom_bits].index << cart.prg_rom_bits | bank_offset) & 0x7FFF;
        u8 step = state_.flash_step;
        state_.flash_step = FLASH_UNLOCK_1;
        switch (step) {
        case FLASH_UNLOCK_1:
        case FLASH_ERASE_UNLOCK_1:
            if (chip_addr == 0x5555 && val == 0xAA) {
                state_.flash_step = step + 1;
            }
            break;
        case FLASH_UNLOCK_2:
        case FLASH_ERASE_UNLOCK_2:
            if (chip_addr == 0x2AAA && val == 0x55) {
                state_.flash_step = step + 1;
            }
            break;
        case FLASH_COMMAND:
            if (chip_addr == 0x5555 && val == 0x80) {
                state_.flash_step = FLASH_ERASE_UNLOCK_1;
            } else if (chip_addr == 0x5555 && val == 0xA0) {
                state_.flash_step = FLASH_PROGRAM;
            }
            break;
        case FLASH_ERASE:
            if (val == 0x30) {
                if (u8* copy = flash_copy_of(addr)) {
                    memset(copy + (addr & 0x1000), 0xFF, 4_KiB);
                } else {
                    MITE_LOGW("Ignoring a flash erase: only %u pieces can change", (uint)cart.chip_ram_size);
                }
            }
            break;
        case FLASH_PROGRAM:
            if (u8* copy = flash_copy_of(addr)) {
                copy[addr & 0x1FFF] &= val;
            }
            break;
        }
    }

private:
    static constexpr u32 FLASH_PIECE_SIZE = 8_KiB;

    enum FlashStep : u8
    {
        FLASH_UNLOCK_1,
        FLASH_UNLOCK_2,
        FLASH_COMMAND,
        FLASH_ERASE_UNLOCK_1,
        FLASH_ERASE_UNLOCK_2,
        FLASH_ERASE,
        FLASH_PROGRAM,
    };

    MITE_COLD void hard_reset() final
    {
        BasicMapper::hard_reset();
        state_ = {};
        if (has_flash()) {
            set_prg_r_bank_kind(BANK_BINDING_DISCONNECTED);
            show_flash_copies();
        }
    }

    Span<byte> state() final
    {
        return state_bytes(state_);
    }

    MITE_COLD void on_state_loaded() final
    {
        if (has_flash()) {
            show_flash_copies();
        }
    }

    // The copy of the piece holding addr, made if there's room for one, or nullptr
    MITE_COLD u8* flash_copy_of(u16 addr)
    {
        u8 slot = (addr & 0x7FFF) >> cart.prg_rom_bits;
        u32 chunk = (addr & ((1u << cart.prg_rom_bits) - 1)) >> 13;
        u32 piece = (u32)(mem_banks.prg[slot].index % cart.prg_rom_bank_count) << (cart.prg_rom_bits - 13) | chunk;
        u8* kept = flash_copies_ + cart.prg_nvram_size;
        for (u8 copy = 0; copy < cart.chip_ram_size; copy++) {
            u8* data = flash_copies_ + copy * FLASH_PIECE_SIZE;
            if (kept[copy] == 0) {
                memcpy(data, cart.prg_rom + piece * FLASH_PIECE_SIZE, FLASH_PIECE_SIZE);
                kept[copy] = (u8)(piece + 1);
                show_flash_copies();
            }
            if (kept[copy] == piece + 1) {
                return data;
            }
        }
        return nullptr;
    }

    struct State final
    {
        u8 flash_step;
    };

    State state_ = {};
    u8* flash_copies_;
};

} // namespace mite
