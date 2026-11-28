#pragma once

#include <base/span.hpp>
#include <base/units.hpp>
#include <emu/common.hpp>
#include <emu/nametable_layout.hpp>

namespace mite {

struct CartConfig;

// Holds the cart's PRG RAM, CHR RAM and nametable RAM (MITE_CART_RAM_KIB). 48 KiB fits the largest boards: SXROM
// (32 KiB PRG RAM + 8 KiB CHR RAM), MMC5's EWROM (32 KiB PRG RAM + 1 KiB ExRAM + 1 KiB fill-mode nametable), four-screen
// UNROM 512 (32 KiB CHR RAM + 4 KiB nametable RAM + 8 KiB for open bus or a flash piece + 1 KiB saying which piece), and
// test ROMs for the Namco 163 with 32 KiB CHR RAM.
inline constexpr u32 MEM_POOL_SIZE = MITE_CART_RAM_KIB * 1_KiB;

extern u8* ram_data; // 2 KiB over $0000-$07FF (CPU address space)
extern MITE_MAPPER_API u8* vram_data; // 1 KiB nametable RAM pages (see NametableLayout)
extern u8 vram_read_only_pages; // bit mask of the vram_data pages that ignore writes (MMC5 fill mode, ROM nametables)
// Where a write to a nametable on a read-only page goes instead (nametable RAM for J.Y. Company's ROM nametables). It's
// dropped if that page is read-only too, as page 3, the default, is whenever a page is.
extern MITE_MAPPER_API NametableLayout vram_write_layout;

enum BankBindingKind : u8
{
    BANK_BINDING_DISCONNECTED,
    BANK_BINDING_ROM,
    BANK_BINDING_RAM,
    BANK_BINDING_READ_ONLY_RAM, // ignores writes (MMC5)
};

struct BankBinding final
{
    u16 index;
    BankBindingKind kind;
    u8 padding_; // saved
};

// saved as a whole
struct MemBanks final
{
    BankBinding prg_r; // 2 KiB / 8 KiB bank
    BankBinding prg[4]; // 8 KiB / 16 KiB / 32 KiB PRG banks
    BankBinding chr[8]; // 1 KiB / 2 KiB / 4 KiB / 8 KiB CHR banks (sprites, and the background unless chr_bg_separate)
    BankBinding chr_bg[8]; // CHR banks for the background if chr_bg_separate (MMC5 with 8x16 sprites)
    u8 vram; // 4 KiB nametable RAM page (GTROM)
    bool chr_bg_separate;
};

extern MITE_MAPPER_API MemBanks mem_banks;

extern const u8* prg_r_data; // 2 KiB / 8 KiB over $6000-$7FFF (CPU address space)
// 8 KiB chunks over $8000-$FFFF (CPU address space) in entries 4-7, offset so that
// prg_data[addr >> 13][addr] reads addr
extern MITE_MAPPER_API const u8* prg_data[8];
extern const u8* chr_data[8]; // 1 KiB chunks over 0x0000-0x1FFF (PPU address space)
extern const u8* chr_bg_data[8]; // the same for background fetches

extern MITE_MAPPER_API u8* prg_r_data_writable;
extern MITE_MAPPER_API u8* prg_data_writable[4];
extern u8* chr_data_writable[8];

// MMC5 extended attributes: an ExRAM byte per background tile picks its palette (bits 6-7) and 4 KiB CHR bank (bits 0-5)
struct ExtAttributes final
{
    const u8* data; // ExRAM, indexed like a nametable, or nullptr when off
    const u8* chr_data; // the 256 KiB of CHR that the banks index
    u8 chr_bank_mask;
};

extern ExtAttributes ext_attributes;

// MMC5 vertical split: the background tiles on one side of a tile column come from ExRAM, with
// their own vertical scroll and CHR bank
struct VerticalSplit final
{
    const u8* exram; // indexed like a nametable, or nullptr when off
    const u8* chr_data; // the 4 KiB bank
    u8 mode; // $5200: the side in bit 6 (set: right), the first tile on the right in bits 0-4
    u8 scroll; // $5201
};

extern VerticalSplit vertical_split;

u32 mem_pool_size(const CartConfig& cart); // needed by the cart, at most MEM_POOL_SIZE

// The whole pool (4-byte aligned), for other uses while no cart is loaded
Span<byte> mem_pool();

// The part of the cart's PRG RAM kept by its battery, and on some carts the chip's RAM after it, in
// the pool (empty without a battery)
MITE_MAPPER_API Span<byte> mem_battery_ram();

// Its size for a cart, before it's loaded
u32 mem_battery_ram_size(const CartConfig& cart);

// What $6000-$7FFF reads return on a cart without PRG RAM, set on reset: a mapper's hard_reset() may change it
MITE_MAPPER_API Span<u8> mem_open_bus();

// the RAM inside the mapper chip (cart.chip_ram_size bytes)
MITE_MAPPER_API u8* mem_chip_ram();

// the start of the PRG RAM
MITE_MAPPER_API u8* mem_prg_ram();

// Clears the memory, except the battery RAM
void mem_hard_reset();

void mem_enable_notifications();

MITE_MAPPER_API void set_vram_bank_index(u8 index); // 4 KiB bank

MITE_MAPPER_API void update_prg_r_bank_pointer();

MITE_MAPPER_API void update_prg_bank_pointers();

MITE_MAPPER_API void update_chr_bank_pointers();

MITE_MAPPER_API void set_ext_attributes(const u8* data, u8 chr_upper_bits); // nullptr data turns them off; upper bits from $5130

MITE_MAPPER_API void set_vertical_split(const u8* exram, u8 mode, u8 scroll, u8 chr_bank); // nullptr exram turns it off

inline void set_prg_r_bank_index(u8 index)
{
    if (mem_banks.prg_r.index != index) {
        mem_banks.prg_r.index = index;
        update_prg_r_bank_pointer();
    }
}

inline void set_prg_r_bank_kind(BankBindingKind kind)
{
    if (mem_banks.prg_r.kind != kind) {
        mem_banks.prg_r.kind = kind;
        update_prg_r_bank_pointer();
    }
}

inline void set_prg_r_bank(u8 index, BankBindingKind kind)
{
    if (mem_banks.prg_r.index != index || mem_banks.prg_r.kind != kind) {
        mem_banks.prg_r.index = index;
        mem_banks.prg_r.kind = kind;
        update_prg_r_bank_pointer();
    }
}

inline void set_prg_bank_index(u8 slot, u8 index)
{
    auto& bank = mem_banks.prg[slot];
    if (bank.index != index) {
        bank.index = index;
        update_prg_bank_pointers();
    }
}

inline void set_prg_bank_index(u8 base_slot, u8 index0, u8 index1)
{
    auto& bank0 = mem_banks.prg[base_slot];
    auto& bank1 = mem_banks.prg[base_slot + 1];
    if (bank0.index != index0 || bank1.index != index1) {
        bank0.index = index0;
        bank1.index = index1;
        update_prg_bank_pointers();
    }
}

inline void set_prg_bank_index(u8 index0, u8 index1, u8 index2, u8 index3)
{
    auto& banks = mem_banks.prg;
    if (banks[0].index != index0 || banks[1].index != index1 || banks[2].index != index2 || banks[3].index != index3) {
        banks[0].index = index0;
        banks[1].index = index1;
        banks[2].index = index2;
        banks[3].index = index3;
        update_prg_bank_pointers();
    }
}

inline void set_prg_bank_kind(u8 slot, BankBindingKind kind)
{
    auto& bank = mem_banks.prg[slot];
    if (bank.kind != kind) {
        bank.kind = kind;
        update_prg_bank_pointers();
    }
}

inline void set_prg_bank(u8 slot, u8 index, BankBindingKind kind)
{
    auto& bank = mem_banks.prg[slot];
    if (bank.index != index || bank.kind != kind) {
        bank.index = index;
        bank.kind = kind;
        update_prg_bank_pointers();
    }
}

inline void set_chr_bank_index(u8 slot, u16 index)
{
    auto& bank = mem_banks.chr[slot];
    if (bank.index != index) {
        bank.index = index;
        update_chr_bank_pointers();
    }
}

inline void set_chr_bank_index(u8 base_slot, u16 index0, u16 index1)
{
    auto& bank0 = mem_banks.chr[base_slot];
    auto& bank1 = mem_banks.chr[base_slot + 1];
    if (bank0.index != index0 || bank1.index != index1) {
        bank0.index = index0;
        bank1.index = index1;
        update_chr_bank_pointers();
    }
}

inline void set_chr_bank_kind(u8 slot, BankBindingKind kind)
{
    auto& bank = mem_banks.chr[slot];
    if (bank.kind != kind) {
        bank.kind = kind;
        update_chr_bank_pointers();
    }
}

inline void set_chr_bank(u8 slot, u16 index, BankBindingKind kind)
{
    auto& bank = mem_banks.chr[slot];
    if (bank.index != index || bank.kind != kind) {
        bank.index = index;
        bank.kind = kind;
        update_chr_bank_pointers();
    }
}

inline void set_chr_bg_separate(bool separate)
{
    if (mem_banks.chr_bg_separate != separate) {
        mem_banks.chr_bg_separate = separate;
        update_chr_bank_pointers();
    }
}

template <typename Serializer>
void mem_serialize(Serializer& s);

} // namespace mite
