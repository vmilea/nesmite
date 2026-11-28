#include <platform/pico/cycle_counter.hpp>
#include <pico.h>

#if PICO_RP2040
#include <hardware/structs/scb.h>
#include <hardware/structs/systick.h>
#elif !defined(__riscv)
#include <hardware/structs/m33.h>
#endif

namespace mite {

#if PICO_RP2040
// The M0+ has no cycle counter: SysTick counts down 24 bits at the system clock, and its wraps
static volatile u32 systick_wraps;

extern "C" MITE_EXPORT void isr_systick()
{
    systick_wraps = systick_wraps + 1;
}
#endif

void cycle_counter_start()
{
#ifdef __riscv
    asm volatile("csrci mcountinhibit, 1"); // enable mcycle
#elif PICO_RP2040
    systick_hw->rvr = 0xFFFFFF;
    systick_hw->cvr = 0;
    systick_hw->csr = M0PLUS_SYST_CSR_CLKSOURCE_BITS | M0PLUS_SYST_CSR_TICKINT_BITS | M0PLUS_SYST_CSR_ENABLE_BITS;
#else
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
#endif
}

u32 cycle_count()
{
#ifdef __riscv
    u32 cycles;
    asm volatile("csrr %0, mcycle" : "=r"(cycles));
    return cycles;
#elif PICO_RP2040
    // A wrap whose interrupt is still pending counts if the count read follows it.
    u32 wraps, count, pending;
    do {
        wraps = systick_wraps;
        count = systick_hw->cvr;
        pending = scb_hw->icsr & M0PLUS_ICSR_PENDSTSET_BITS;
    } while (wraps != systick_wraps);
    wraps += pending && count >= 0x800000 ? 1 : 0;
    return (wraps << 24) | (0xFFFFFF - count);
#else
    return m33_hw->dwt_cyccnt;
#endif
}

} // namespace mite
