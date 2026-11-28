#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/cycle_irq.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/nametable_layout.hpp>

namespace mite {

// Bandai FCG-1 / FCG-2 (submapper 4) and LZ93D50 (submapper 5 and mapper 159), which differ in where their registers
// are and in whether writes reach the IRQ counter itself or a latch that $800A copies to it. Not knowing which,
// submapper 0 is an LZ93D50 that also answers at the FCG's addresses.
//
// Mapper 153 is an LZ93D50 with CHR RAM and PRG RAM, whose CHR registers' bit 0 instead selects a 256 KiB outer bank.
//
// Mapper 157 is the Datach Joint ROM System: an LZ93D50 with unbanked CHR RAM and a barcode reader, which isn't emulated,
// so it reads as if nothing was scanned.
//
// Saves are in a serial EEPROM on some LZ93D50 carts, a 24C02 or, on mapper 159, an X24C01. All of $6000-$7FFF reads as
// one byte holding its output, which games check by itself, so that reads there need no hook. Battle Rush (157) adds an
// X24C01 of its own, clocked by bit 3 of the CHR registers: it shares the data line, and either chip can pull the output
// low. The chip RAM holds the 24C02's bytes, then its own.
class Mapper16 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_CYCLE_IRQ;
    static constexpr u8 STATE_VERSION = 1;

private:
    static constexpr u8 SUBMAPPER_FCG = 4;
    static constexpr u8 SUBMAPPER_LZ93D50 = 5;
    static constexpr u8 EEPROM_SCL = 0x20; // $800D's bits
    static constexpr u8 EEPROM_SDA = 0x40;
    static constexpr u16 EXTRA_EEPROM_START = 256;

    enum EepromMode : u8
    {
        EEPROM_IDLE,
        EEPROM_CONTROL, // receiving the first byte
        EEPROM_ADDRESS,
        EEPROM_READ,
        EEPROM_WRITE,
        EEPROM_SEND_ACK,
        EEPROM_WAIT_ACK,
    };

    struct Eeprom final
    {
        u8 mode;
        u8 next_mode;
        u8 address;
        u8 data; // the byte coming in or going out
        u8 bit_count;
        u8 output;
        u8 lines; // SCL and SDA as last seen
    };

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.irq.time = emu_device_time();
        state_.irq.cycles_left = 1;
        set_prg_bank_index(1, 0x0F);
        if (cart.chr_ram_size != 0) {
            for (u8 slot = 0; slot < 8; slot++) {
                set_chr_bank_index(slot, slot);
            }
        }
        if (cart.chip_ram_size != 0) {
            eeprom_ = mem_chip_ram();
            eeprom_output_ = mem_open_bus().begin();
        }
        state_.extra_eeprom.output = 1; // released, also when missing
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (cart.mapper_id == 153) {
            Mapper::mem_write_low_range(addr, val);
        } else if (0x6000 <= addr && cart.mapper_id == 16 && cart.submapper != SUBMAPPER_LZ93D50) {
            write_register(addr, val);
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (cart.submapper != SUBMAPPER_FCG) {
            write_register(addr, val);
        }
    }

    MITE_NEVER_INLINE void write_register(u16 addr, u8 val)
    {
        u8 reg = addr & 0x0F;
        switch (reg) {
        case 0x8:
            set_prg_bank_index(0, (val & 0x0F) | outer_bank());
            break;
        case 0x9:
            emu_set_nametable_layout(NAMETABLE_LAYOUTS[(val & 0x03) ^ 0x02]);
            break;
        case 0xA:
            state_.irq.catch_up();
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            state_.irq.enabled = (val & 0x01) != 0;
            // a counter that ended holds $FFFF, unless replaced by the latch
            state_.irq.cycles_left = (cart.submapper == SUBMAPPER_FCG ? irq_count() : state_.irq_latch) + 1u;
            state_.irq.schedule();
            break;
        case 0xB:
        case 0xC: {
            u8 shift = (reg - 0xB) * 8;
            auto with_byte = [&](u16 count) {
                return (u16)((count & ~(0xFF << shift)) | (val << shift));
            };
            if (cart.submapper == SUBMAPPER_FCG) {
                state_.irq.catch_up();
                state_.irq.cycles_left = with_byte(irq_count()) + 1u;
                state_.irq.schedule();
            } else {
                state_.irq_latch = with_byte(state_.irq_latch);
            }
            break;
        }
        case 0xD:
            if (cart.mapper_id == 153) {
                set_prg_r_bank_kind((val & 0x20) ? BANK_BINDING_RAM : BANK_BINDING_DISCONNECTED);
            } else if (cart.chip_ram_size != 0) {
                write_eeprom_lines(state_.eeprom, val, false);
                if (has_extra_eeprom()) {
                    write_eeprom_lines(state_.extra_eeprom, (state_.extra_eeprom.lines & EEPROM_SCL) | val, true);
                }
            }
            break;
        default:
            if (reg < 8) {
                if (cart.mapper_id == 153) {
                    write_outer_bank_bit(reg, val & 0x01);
                } else if (cart.mapper_id != 157) {
                    set_chr_bank_index(reg, val);
                } else if (reg < 4 && has_extra_eeprom()) {
                    u8 scl = (val & 0x08) ? EEPROM_SCL : 0;
                    write_eeprom_lines(state_.extra_eeprom, scl | (state_.extra_eeprom.lines & EEPROM_SDA), true);
                }
            }
            break;
        }
    }

    // Games write the same value to them all, while running from code both outer banks hold
    void write_outer_bank_bit(u8 reg, u8 bit)
    {
        state_.outer_bank_bits = (u8)((state_.outer_bank_bits & ~(1 << reg)) | (bit << reg));
        set_prg_bank_index(0, (mem_banks.prg[0].index & 0x0F) | outer_bank());
        set_prg_bank_index(1, 0x0F | outer_bank());
    }

    u8 outer_bank() const
    {
        return state_.outer_bank_bits != 0 ? 0x10 : 0x00;
    }

    // the IRQ comes on the cycle after the counter holds zero, which Famicom Jump II and Magical Taruruuto-kun 2 both
    // need
    u16 irq_count() const
    {
        return (u16)(state_.irq.cycles_left - 1);
    }

    bool has_extra_eeprom() const
    {
        return cart.chip_ram_size > EXTRA_EEPROM_START;
    }

    // The X24C01 has no device byte: its first byte holds the address and whether to read, the bits in the opposite
    // order to the 24C02's, as other emulators keep them.
    struct EepromChip final
    {
        u8* memory;
        u8 address_mask;
        bool x24c01;

        u8 bit_mask(u8 bit_count) const
        {
            return x24c01 ? (u8)(1 << bit_count) : (u8)(0x80 >> bit_count);
        }
    };

    void eeprom_clock_rises(Eeprom& e, const EepromChip& chip, bool sda)
    {
        switch (e.mode) {
        case EEPROM_CONTROL:
        case EEPROM_ADDRESS:
        case EEPROM_WRITE:
            if (e.bit_count < 8) {
                u8 mask = chip.bit_mask(e.bit_count);
                e.data = sda ? (e.data | mask) : (e.data & ~mask);
                e.bit_count++;
            }
            break;
        case EEPROM_READ:
            if (e.bit_count < 8) {
                e.output = (e.data & chip.bit_mask(e.bit_count)) != 0;
                e.bit_count++;
            }
            break;
        case EEPROM_SEND_ACK:
            e.output = 0;
            break;
        case EEPROM_WAIT_ACK:
            e.next_mode = sda ? EEPROM_IDLE : EEPROM_READ;
            e.data = chip.memory[e.address];
            break;
        default:
            break;
        }
    }

    void eeprom_clock_falls(Eeprom& e, const EepromChip& chip)
    {
        bool byte_done = e.bit_count == 8;
        auto acknowledge_then = [&](u8 next_mode) {
            e.mode = EEPROM_SEND_ACK;
            e.next_mode = next_mode;
            e.output = 1;
        };
        auto start_reading = [&] {
            e.data = chip.memory[e.address];
            acknowledge_then(EEPROM_READ);
        };
        switch (e.mode) {
        case EEPROM_CONTROL:
            if (byte_done) {
                u8 control = e.data;
                if (chip.x24c01) {
                    e.address = control & chip.address_mask;
                    if (control & 0x80) {
                        start_reading();
                    } else {
                        acknowledge_then(EEPROM_WRITE);
                    }
                } else if ((control & 0xA0) != 0xA0) {
                    e.mode = EEPROM_IDLE;
                } else if (control & 0x01) {
                    start_reading();
                } else {
                    acknowledge_then(EEPROM_ADDRESS);
                }
            }
            break;
        case EEPROM_ADDRESS:
            if (byte_done) {
                e.address = e.data;
                acknowledge_then(EEPROM_WRITE);
            }
            break;
        case EEPROM_READ:
            if (byte_done) {
                e.mode = EEPROM_WAIT_ACK;
                e.address = (e.address + 1) & chip.address_mask;
            }
            break;
        case EEPROM_WRITE:
            if (byte_done) {
                chip.memory[e.address] = e.data;
                e.address = (e.address + 1) & chip.address_mask;
                acknowledge_then(EEPROM_WRITE);
            }
            break;
        case EEPROM_SEND_ACK:
        case EEPROM_WAIT_ACK:
            e.mode = e.next_mode;
            e.bit_count = 0;
            e.output = 1;
            break;
        default:
            break;
        }
    }

    // lines holds SCL and SDA in $800D's bits
    MITE_NEVER_INLINE void write_eeprom_lines(Eeprom& e, u8 lines, bool extra)
    {
        EepromChip chip;
        if (extra) {
            chip = {eeprom_ + EXTRA_EEPROM_START, 0x7F, true};
        } else {
            bool x24c01 = cart.chip_ram_size == 128;
            chip = {eeprom_, x24c01 ? (u8)0x7F : (u8)0xFF, x24c01};
        }
        bool clock_was_high = (e.lines & EEPROM_SCL) != 0;
        if (lines & EEPROM_SCL) {
            if (!clock_was_high) {
                eeprom_clock_rises(e, chip, (lines & EEPROM_SDA) != 0);
            } else if ((lines ^ e.lines) & EEPROM_SDA) { // data changing while the clock is high: start or stop
                e.mode = (lines & EEPROM_SDA) ? EEPROM_IDLE : EEPROM_CONTROL;
                e.bit_count = 0;
                e.output = 1;
            }
        } else if (clock_was_high) {
            eeprom_clock_falls(e, chip);
        }
        e.lines = lines & (EEPROM_SCL | EEPROM_SDA);
        show_eeprom_output();
    }

    // bit 4, the rest as open bus would read at $6000
    void show_eeprom_output()
    {
        *eeprom_output_ = (u8)(0x60 | ((state_.eeprom.output & state_.extra_eeprom.output) << 4));
    }

    void on_deadline() override
    {
        state_.irq.catch_up();
    }

    void pause(u32 cycles) override
    {
        state_.irq.time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    MITE_COLD void on_state_loaded() override
    {
        if (cart.chip_ram_size != 0) {
            show_eeprom_output();
        }
    }

    // saved as a whole
    struct State final
    {
        CycleIrq irq;
        u16 irq_latch;
        Eeprom eeprom;
        Eeprom extra_eeprom;
        u8 outer_bank_bits; // bit 0 of each CHR register (mapper 153)
        u8 padding_[3]; // saved
    };

    State state_ = {};
    u8* eeprom_ = nullptr;
    u8* eeprom_output_ = nullptr;
};

} // namespace mite
