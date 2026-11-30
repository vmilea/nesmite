#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

inline constexpr u8 DMA_PENDING_CPU_HALT = 0x01;
inline constexpr u8 DMA_PENDING_DMC_ABORT = 0x02;

// saved as a whole
struct Dma final
{
    u8 pending;
    bool dmc_running; // DMC
    bool need_dummy_cycle; // DMC
    bool oam_running; // OAM
    u8 oam_page; // OAM
    u8 oam_value; // OAM
    u16 oam_progress; // OAM
};

extern Dma dma;

#ifndef MITE_MCU
// What the DMA last read, which stays on the bus for the CPU's next read (test ROMs time the DMA by it)
struct DmaOpenBus final
{
    u32 time;
    u8 value;
};

extern DmaOpenBus dma_open_bus;
#endif

MITE_ALWAYS_INLINE bool is_oam_dma_running()
{
    return dma.oam_running;
}

void dma_reset();

void dma_start_dmc_transfer();

void dma_stop_dmc_transfer();

void dma_execute(u16 repeated_read_addr);

//
// serialization
//

template <typename Serializer>
void dma_serialize(Serializer& s);

} // namespace mite
