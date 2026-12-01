#include <platform/pico/storage/psram.hpp>
#include <platform/pico/board.hpp>

#ifdef MITE_PSRAM_CS_GPIO
#include <base/math.hpp>
#include <base/min_max.hpp>
#include <hardware/gpio.h>
#include <hardware/structs/qmi.h>
#include <hardware/structs/xip_ctrl.h>
#include <hardware/xip_cache.h>
#include <cstring>
#endif

namespace mite {

#ifdef MITE_PSRAM_CS_GPIO

// The window of chip select 1 follows the 16 MiB of flash
static constexpr u32 PSRAM_OFFSET = 16u << 20;
static constexpr u32 PSRAM_MAX_SIZE = 16u << 20;

static MITE_COLD_BSS u32 psram_size;

// The modes and limits that the usual QSPI PSRAM chips share: commands, addresses and data on four
// lines (QPI), reads (EBh) with 6 wait cycles, writes (38h), a clock of at most 133 MHz within 1 KiB
// pages (the APS6404L rates 109 MHz at 3.3 V, yet runs fine at 133), high and low for at least
// 3.15 ns each, a select of at most 4 µs, held 20 ns after the last rising clock edge (the QMI
// maximum, near enough), and 50 ns between two.
static void set_modes(u32 sys_khz)
{
    static constexpr u32 MAX_PSRAM_KHZ = 133000;
    u32 clkdiv = max<u32>((sys_khz + MAX_PSRAM_KHZ - 1) / MAX_PSRAM_KHZ, 2);
    // an odd divider makes one half a system cycle shorter
    while (clkdiv / 2 * 100000000 < 315 * sys_khz) {
        clkdiv++;
    }
    // sampling half a system cycle later past 84 MHz, where the data can come more than half a
    // clock late
    u32 rxdelay = clkdiv + (sys_khz / clkdiv > 84000);
    u32 max_select = 4000 * sys_khz / (64 * 1000000); // in 64 system clocks
    u32 min_deselect = (50 * sys_khz + 999999) / 1000000; // in system clocks, of which the QMI adds clkdiv / 2
    min_deselect -= min(min_deselect, (clkdiv + 1) / 2);
    qmi_hw->m[1].timing = (1 << QMI_M1_TIMING_COOLDOWN_LSB) | (QMI_M1_TIMING_PAGEBREAK_VALUE_1024 << QMI_M1_TIMING_PAGEBREAK_LSB) | QMI_M1_TIMING_SELECT_HOLD_BITS | (max_select << QMI_M1_TIMING_MAX_SELECT_LSB) | (min_deselect << QMI_M1_TIMING_MIN_DESELECT_LSB) | (rxdelay << QMI_M1_TIMING_RXDELAY_LSB) | (clkdiv << QMI_M1_TIMING_CLKDIV_LSB);
    qmi_hw->m[1].rfmt = (QMI_M1_RFMT_PREFIX_WIDTH_VALUE_Q << QMI_M1_RFMT_PREFIX_WIDTH_LSB) | (QMI_M1_RFMT_ADDR_WIDTH_VALUE_Q << QMI_M1_RFMT_ADDR_WIDTH_LSB) | (QMI_M1_RFMT_SUFFIX_WIDTH_VALUE_Q << QMI_M1_RFMT_SUFFIX_WIDTH_LSB) | (QMI_M1_RFMT_DUMMY_WIDTH_VALUE_Q << QMI_M1_RFMT_DUMMY_WIDTH_LSB) | (QMI_M1_RFMT_DATA_WIDTH_VALUE_Q << QMI_M1_RFMT_DATA_WIDTH_LSB) | (QMI_M1_RFMT_PREFIX_LEN_VALUE_8 << QMI_M1_RFMT_PREFIX_LEN_LSB) | (QMI_M1_RFMT_DUMMY_LEN_VALUE_24 << QMI_M1_RFMT_DUMMY_LEN_LSB);
    qmi_hw->m[1].rcmd = 0xEB << QMI_M1_RCMD_PREFIX_LSB;
    qmi_hw->m[1].wfmt = (QMI_M1_WFMT_PREFIX_WIDTH_VALUE_Q << QMI_M1_WFMT_PREFIX_WIDTH_LSB) | (QMI_M1_WFMT_ADDR_WIDTH_VALUE_Q << QMI_M1_WFMT_ADDR_WIDTH_LSB) | (QMI_M1_WFMT_SUFFIX_WIDTH_VALUE_Q << QMI_M1_WFMT_SUFFIX_WIDTH_LSB) | (QMI_M1_WFMT_DUMMY_WIDTH_VALUE_Q << QMI_M1_WFMT_DUMMY_WIDTH_LSB) | (QMI_M1_WFMT_DATA_WIDTH_VALUE_Q << QMI_M1_WFMT_DATA_WIDTH_LSB) | (QMI_M1_WFMT_PREFIX_LEN_VALUE_8 << QMI_M1_WFMT_PREFIX_LEN_LSB);
    qmi_hw->m[1].wcmd = 0x38 << QMI_M1_WCMD_PREFIX_LSB;
    hw_set_bits(&xip_ctrl_hw->ctrl, XIP_CTRL_WRITABLE_M1_BITS);
}

void psram_start(u32 sys_khz)
{
    gpio_set_function(PSRAM_CS_GPIO, GPIO_FUNC_XIP_CS1);
    // Sends a one-byte command, on one line or four, slowly enough for any clock
    auto command = [](u8 code, bool quad) {
        qmi_hw->direct_tx = code | QMI_DIRECT_TX_NOPUSH_BITS | (quad ? QMI_DIRECT_TX_OE_BITS | (QMI_DIRECT_TX_IWIDTH_VALUE_Q << QMI_DIRECT_TX_IWIDTH_LSB) : 0);
        while ((qmi_hw->direct_csr & (QMI_DIRECT_CSR_TXEMPTY_BITS | QMI_DIRECT_CSR_BUSY_BITS)) != QMI_DIRECT_CSR_TXEMPTY_BITS) {
        }
    };
    qmi_hw->direct_csr = (30 << QMI_DIRECT_CSR_CLKDIV_LSB) | QMI_DIRECT_CSR_EN_BITS | QMI_DIRECT_CSR_AUTO_CS1N_BITS;
    // A reset of the RP2350 leaves the chip powered, maybe in QPI: it leaves it first, which a chip
    // in SPI mode takes for an unfinished command
    command(0xF5, true);
    command(0x66, false); // reset enable
    command(0x99, false); // reset
    command(0x35, false); // enter QPI
    qmi_hw->direct_csr = 0;
    set_modes(sys_khz);

    // A chip ignores the address bits past its size, so a write at its size lands at its start
    auto word = [](u32 offset)->volatile u32&
    {
        return *reinterpret_cast<volatile u32*>(XIP_NOCACHE_NOALLOC_BASE + PSRAM_OFFSET + offset);
    };
    static constexpr u32 PATTERN = 0x5AC33CA5;
    word(0) = PATTERN;
    word(4) = ~PATTERN;
    u32 size = 0;
    if (word(0) == PATTERN && word(4) == ~PATTERN) {
        for (size = 1u << 20; size < PSRAM_MAX_SIZE; size *= 2) {
            word(size) = ~PATTERN;
            if (word(0) != PATTERN) {
                break;
            }
        }
    }
    psram_size = size;
    if (size == 0) {
        hw_clear_bits(&xip_ctrl_hw->ctrl, XIP_CTRL_WRITABLE_M1_BITS);
        gpio_set_function(PSRAM_CS_GPIO, GPIO_FUNC_NULL);
    }
}

void psram_enter_xip(u32 sys_khz)
{
    if (psram_size != 0) {
        set_modes(sys_khz);
    }
}

MITE_COLD Span<const byte> psram()
{
    return {reinterpret_cast<const byte*>(XIP_BASE + PSRAM_OFFSET), psram_size};
}

MITE_COLD void psram_write(u32 offset, Span<const byte> data)
{
    memcpy(reinterpret_cast<void*>(XIP_NOCACHE_NOALLOC_BASE + PSRAM_OFFSET + offset), data.begin(), data.size());
    // the lines cached from what was there
    u32 start = (u32)align_down(offset, XIP_CACHE_LINE_SIZE);
    xip_cache_invalidate_range(PSRAM_OFFSET + start, align_up(offset + data.size(), XIP_CACHE_LINE_SIZE) - start);
}

#else

void psram_start(u32)
{
}

void psram_enter_xip(u32)
{
}

Span<const byte> psram()
{
    return {};
}

void psram_write(u32, Span<const byte>)
{
}

#endif

} // namespace mite
