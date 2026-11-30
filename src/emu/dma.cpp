#include <emu/dma.hpp>
#include <emu/apu_emu.hpp>
#include <emu/bus.hpp>
#include <emu/emu_cpu.hpp>
#include <emu/ppu_bus.hpp>
#include <emu/serializer.hpp>

namespace mite {

MITE_ALWAYS_INLINE static bool dma_tick(u16 repeated_read_addr)
{
    MITE_ASSERT(dma.dmc_running || is_oam_dma_running());

    bool dma_running = true;
    if (emu.cpu_time & 0x01) {
        // get cycle
        if (dma.dmc_running && !(dma.pending & DMA_PENDING_CPU_HALT) && !dma.need_dummy_cycle) [[unlikely]] {
            // DMC DMA is ready to read a byte (both halt and dummy cycle were performed before this).
            u8 value = mem_read(apu_dmc_read_address());
            dma.dmc_running = false;
            dma.pending &= ~DMA_PENDING_DMC_ABORT;
            if (!is_oam_dma_running()) {
                // resume CPU execution
                dma_running = false;
            }
            apu_dmc_set_read_buffer(value);
#ifndef MITE_MCU
            dma_open_bus.value = value;
#endif
        } else if (is_oam_dma_running()) [[likely]] {
            // DMC DMA is not running or not ready, so run OAM DMA. Note that OAM DMA cycles count as
            // halt / dummy cycles for the DMC DMA when both run at the same time.
            u16 addr = (dma.oam_page << 8) | (dma.oam_progress >> 1);
            if (addr < 0x0800) [[likely]] {
                // optimize the common case - reading from internal RAM
                dma.oam_value = ram_data[addr];
            } else {
                dma.oam_value = mem_read(addr);
            }
            dma.oam_progress++;
#ifndef MITE_MCU
            dma_open_bus.value = dma.oam_value;
#endif
        } else {
            // halt / dummy cycle
            mem_read(repeated_read_addr);
        }
    } else {
        // put cycle
        // OAM DMA write follows an OAM DMA read. If the OAM DMA read was preempted by DMC DMA,
        // it has to perform an additional alignment cycle.
        if (dma.oam_progress & 0x01) [[likely]] {
            ppu_oam_write(dma.oam_value);

            if (++dma.oam_progress == 512) [[unlikely]] {
                // OAM DMA transfer done
                dma.oam_running = false;
                dma.oam_page = 0;
                dma.oam_value = 0;
                dma.oam_progress = 0;
                if (!dma.dmc_running) {
                    // resume CPU execution
                    dma_running = false;
                }
            }
        } else {
            // halt / dummy / alignment cycle
            mem_read(repeated_read_addr);
        }
    }

    if (dma.pending & DMA_PENDING_CPU_HALT) [[unlikely]] {
        dma.pending &= ~DMA_PENDING_CPU_HALT;
    } else {
        dma.need_dummy_cycle = false;
    }
    return dma_running;
}

#ifndef MITE_MCU
DmaOpenBus dma_open_bus;

u8 dma_open_bus_read(u16 addr)
{
    return emu.cpu_time == dma_open_bus.time ? dma_open_bus.value : (u8)(addr >> 8);
}
#endif

MITE_COLD void dma_reset()
{
    memset(&dma, 0, sizeof(dma));
#ifndef MITE_MCU
    dma_open_bus = {~0u, 0};
#endif
}

void dma_start_dmc_transfer()
{
    dma.pending |= DMA_PENDING_CPU_HALT;
    dma.need_dummy_cycle = true;
    dma.dmc_running = true;
}

void dma_stop_dmc_transfer()
{
    if (dma.dmc_running) {
        dma.pending |= DMA_PENDING_DMC_ABORT;
    }
}

MITE_NEVER_INLINE void dma_execute(u16 repeated_read_addr)
{
    // Runs the OAM DMA get / put pairs that nothing can observe at once: those from RAM before the
    // next event, the next relevant PPU dot and the last pair (which ends the transfer).
    auto run_oam_pairs = [] {
        if (!is_oam_dma_running() || dma.dmc_running || dma.pending || (emu.cpu_time & 0x01) || (dma.oam_progress & 0x01) || 0x08 <= dma.oam_page) {
            return;
        }
        s32 pairs = (510 - dma.oam_progress) / 2;
        pairs = min(pairs, (s32)(next_event_time - emu.cpu_time) / 2);
        pairs = min(pairs, ((s32)first_relevant_dot_for_tick - emu.dot - 1) / 6);
        if (pairs <= 0 || !ppu_oam_write_run(&ram_data[(dma.oam_page << 8) | (dma.oam_progress >> 1)], (u32)pairs)) {
            return;
        }
        dma.oam_progress += (u16)(2 * pairs);
        dma.need_dummy_cycle = false;
        emu.cpu_time += (u32)(2 * pairs);
        emu.dot += (u16)(6 * pairs);
    };

    do {
        run_oam_pairs();
        dma_advance();
    } while (dma_tick(repeated_read_addr));
}

//
// serialization
//

template <typename Serializer>
MITE_COLD void dma_serialize(Serializer& s)
{
    // serialization not allowed during DMA
    if constexpr (!std::is_same_v<Serializer, Deserializer>) {
        MITE_ASSERT(dma.oam_value == 0);
        MITE_ASSERT(dma.oam_progress == 0);
    }

    s(dma);
}

template void dma_serialize<Serializer>(Serializer& s);
template void dma_serialize<Deserializer>(Deserializer& s);

} // namespace mite
