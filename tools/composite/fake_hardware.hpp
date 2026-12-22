#pragma once

// Just enough of the Pico SDK for composite.cpp to run on a PC, where harness.hpp plays the DMA.
// The scripts give every SDK header it includes this content.

#include <cstddef>
#include <cstdint>

#define __scratch_x(group)
#define NUM_BANK0_GPIOS 30

using uint = unsigned int;

struct FakeChannel final
{
    uintptr_t read_addr;
};
struct FakeDma final
{
    FakeChannel ch[2];
    uint32_t ints0;
};
struct FakeDmaDebug final
{
    struct
    {
        uint32_t dbg_tcr;
    } ch[2];
};
inline FakeDma fake_dma;
inline FakeDmaDebug fake_dma_debug;
#define dma_hw           (&fake_dma)
#define dma_debug_hw     (&fake_dma_debug)
#define DMA_IRQ_0        0
#define pio0             (&fake_pio)
#define PIO_FIFO_JOIN_TX 0
enum
{
    GPIO_DRIVE_STRENGTH_12MA
};

static constexpr uint32_t FAKE_CTRL_INCREMENT = 1; // the only bits of a block's ctrl the test reads
static constexpr uint32_t FAKE_CTRL_IRQ = 2;
struct dma_channel_config final
{
    uint32_t ctrl;
};
inline uint fake_next_channel;
inline uint dma_claim_unused_channel(bool)
{
    return fake_next_channel++;
}
inline dma_channel_config dma_channel_get_default_config(uint)
{
    return {FAKE_CTRL_INCREMENT};
}
inline void channel_config_set_read_increment(dma_channel_config* c, bool on)
{
    c->ctrl = (c->ctrl & ~FAKE_CTRL_INCREMENT) | (on ? FAKE_CTRL_INCREMENT : 0);
}
inline void channel_config_set_irq_quiet(dma_channel_config* c, bool quiet)
{
    c->ctrl = (c->ctrl & ~FAKE_CTRL_IRQ) | (quiet ? 0 : FAKE_CTRL_IRQ);
}
inline void channel_config_set_write_increment(dma_channel_config*, bool)
{
}
inline void channel_config_set_dreq(dma_channel_config*, uint)
{
}
inline void channel_config_set_chain_to(dma_channel_config*, uint)
{
}
inline void channel_config_set_high_priority(dma_channel_config*, bool)
{
}
inline void channel_config_set_ring(dma_channel_config*, bool, uint)
{
}
inline uint32_t channel_config_get_ctrl_value(const dma_channel_config* c)
{
    return c->ctrl;
}
inline void dma_channel_configure(uint channel, const dma_channel_config*, volatile void*, const void* read, uint, bool)
{
    fake_dma.ch[channel].read_addr = (uintptr_t)read;
}
inline void dma_channel_set_irq0_enabled(uint, bool)
{
}
inline void dma_start_channel_mask(uint32_t)
{
}
inline void (*fake_irq)();
inline void irq_set_exclusive_handler(uint, void (*handler)())
{
    fake_irq = handler;
}
inline void irq_set_enabled(uint, bool)
{
}

struct FakePio final
{
    volatile uint32_t txf[4];
};
using PIO = FakePio*;
inline FakePio fake_pio;
struct pio_sm_config final
{
};
struct pio_program final
{
};
inline const pio_program composite_dac_program{};
inline uint pio_add_program(PIO, const pio_program*)
{
    return 0;
}
inline void pio_set_gpio_base(PIO, uint)
{
}
inline void pio_sm_set_pins_with_mask64(PIO, uint, uint64_t, uint64_t)
{
}
inline void pio_sm_set_consecutive_pindirs(PIO, uint, uint, uint, bool)
{
}
inline void pio_gpio_init(PIO, uint)
{
}
inline void gpio_set_drive_strength(uint, int)
{
}
inline void gpio_set_input_enabled(uint, bool)
{
}
inline pio_sm_config composite_dac_program_get_default_config(uint)
{
    return {};
}
inline void sm_config_set_out_pins(pio_sm_config*, uint, uint)
{
}
inline void sm_config_set_out_shift(pio_sm_config*, bool, bool, uint)
{
}
inline void sm_config_set_fifo_join(pio_sm_config*, int)
{
}
inline void pio_sm_init(PIO, uint, uint, const pio_sm_config*)
{
}
inline uint pio_get_dreq(PIO, uint, bool)
{
    return 0;
}
inline bool pio_sm_is_tx_fifo_full(PIO, uint)
{
    return true;
}
inline void pio_enable_sm_mask_in_sync(PIO, uint32_t)
{
}

inline void tight_loop_contents()
{
}
inline void __sev()
{
}
void __wfe(); // sends a line
inline uint32_t time_us_32()
{
    return 0;
}
inline void multicore_launch_core1(void (*entry)())
{
    entry();
}
