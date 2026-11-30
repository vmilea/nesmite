#pragma once

#include <emu/apu_bus.hpp>
#include <emu/bus.hpp>
#include <emu/common.hpp>
#include <emu/dma.hpp>
#include <emu/emu_internal.hpp>
#include <emu/frontend_emu.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/ppu_bus.hpp>

namespace mite {

MITE_ALWAYS_INLINE u8 mem_read_i_ram_inlined(u16 addr)
{
    MITE_ASSERT(addr < 0x0800);

    return ram_data[addr];
}

// $4016, $4017 Controllers 1 and 2
// Official controllers return 1 after the 8 buttons. The upper bits are open bus, and Mindscape's
// games need them (Paperboy accepts only $41 as a press).
MITE_ALWAYS_INLINE u8 controller_read(u32 port)
{
    u8& latch = emu.controller_latches[port];
    u8 tmp = latch & 1;
    if (!(emu.controller_outputs & 1)) {
        latch = (latch >> 1) | 0x80;
    }
    return tmp | 0x40;
}

// $4017 while port2_device is set
MITE_NEVER_INLINE u8 port2_read();

MITE_ALWAYS_INLINE u8 mem_read_inlined(u16 addr)
{
    switch (addr >> 12) {
    case 0:
        [[fallthrough]];
    case 1: // $0000-$1FFF RAM
        return ram_data[addr & 0x07FF];

    case 2:
        [[fallthrough]];
    case 3: // $2000-$2007 PPU (mirrored)
        return ppu_mem_read(addr);

    case 4:
        switch (addr) {
        case 0x4015: // $4015 APU status
            return apu_mem_read(addr);
        case 0x4017:
            if (port2_device) {
                return port2_read();
            }
            [[fallthrough]];
        case 0x4016:
            return controller_read(addr & 1);
        default:
            return addr < 0x4020 ? open_bus_read(addr) : mapper->mem_read_low_range(addr);
        }

    case 5:
        return mapper->mem_read_low_range(addr);

    case 6:
        [[fallthrough]];
    case 7: // $6000-$7FFF PRG RAM
        return prg_r_data[addr & cart.prg_ram_bits_mask];

    default:
        return prg_data[addr >> 13][addr];
    }
}

// reads without side effects anywhere (I/O registers as 0), e.g. code
MITE_ALWAYS_INLINE u8 mem_pure_read_inlined(u16 addr)
{
    if (0x8000 <= addr) [[likely]] {
        // $8000-$FFFF PRG ROM
        return prg_data[addr >> 13][addr];
    }
    if (addr < 0x2000) [[likely]] {
        // $0000-$1FFF RAM
        return ram_data[addr & 0x07FF];
    }
    if (0x6000 <= addr) [[unlikely]] {
        // $6000-$7FFF PRG RAM
        return prg_r_data[addr & cart.prg_ram_bits_mask];
    }
    return 0;
}

MITE_ALWAYS_INLINE void mem_write_i_ram_inlined(u16 addr, u8 val)
{
    MITE_ASSERT(addr < 0x0800);

    ram_data[addr] = val;
}

MITE_ALWAYS_INLINE void mem_write_inlined(u16 addr, u8 val)
{
    switch (addr >> 12) {
    case 0:
        [[fallthrough]];
    case 1: // $0000-$1FFF RAM
        ram_data[addr & 0x07FF] = val;
        break;

    case 2:
        [[fallthrough]];
    case 3: // $2000-$2007 PPU (mirrored)
        ppu_mem_write(addr, val);
        break;

    case 4:
        if (addr <= 0x4017) {
            if ((u8)addr == 0x14) {
                // $4014 OAM DMA
                dma.pending |= DMA_PENDING_CPU_HALT; // BUG: may delay DMC DMA by an additional cycle
                dma.oam_running = true;
                dma.oam_page = val;
            } else if ((u8)addr == 0x16) {
                // $4016 Controllers 1 and 2, latched while bit 0 is set (the state when it was set,
                // here). Their d-pads can't press opposite directions (some games break), so both are
                // released.
                emu.controller_outputs = val & 7;
                if (val & 1) {
                    u16 states = frontend_get_controller_states();
                    if (cart.mapper_id == 105) {
                        states |= (states & 0x08) << 8; // Start on controller 1 presses it on 2 too, which starts the competition
                    }
                    u16 opposite = states & (states >> 1) & 0x5050; // up and down, left and right
                    states &= ~(opposite * 3);
                    emu.controller_latches[0] = (u8)states;
                    emu.controller_latches[1] = (u8)(states >> 8);
                }
            } else {
                // $4000-$4013, $4015, $4017 APU
                apu_mem_write(addr, val);
            }
        } else if (0x4020 <= addr) {
            mapper->mem_write_low_range(addr, val);
        }
        break;

    case 5:
        [[fallthrough]];
    case 6:
        [[fallthrough]];
    case 7:
        // $5000-$7FFF (PRG RAM starts at $6000)
        mapper->mem_write_low_range(addr, val);
        break;

    default: {
        // $8000-$FFFF PRG ROM
        mapper->mem_write(addr, val);
        break;
    }
    }
}

} // namespace mite
