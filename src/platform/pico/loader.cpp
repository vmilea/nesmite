#include <base/crc32.hpp>
#include <platform/pico/storage/image.hpp>
#include <hardware/irq.h>
#include <hardware/structs/watchdog.h>
#include <hardware/sync.h>
#include <pico/bootrom.h>
#if !PICO_RP2040
#include <boot/picoboot_constants.h>
#endif
#include <cstddef>
#include <iterator>

using namespace mite;

// Starts the firmware installed in flash (image.hpp) at power-up, if it's intact, as is the cold code
// it runs from flash. Otherwise idles, as with blank flash.
int main()
{
    auto& image = *reinterpret_cast<const ImageHeader*>(IMAGE_BASE);
    u32 checked = offsetof(ImageHeader, data_size);
    bool intact = image.magic == IMAGE_MAGIC && image.data_size <= IMAGE_SIZE - PAGE_SIZE && image.segment_count <= std::size(image.segments) && image.check == crc32(reinterpret_cast<const byte*>(&image) + checked, PAGE_SIZE - checked + image.data_size) && image.cold_text_crc == crc32(reinterpret_cast<const byte*>(COLD_TEXT_BASE), image.cold_text_size);
    if (intact) {
        if (watchdog_hw->scratch[0] != HOST_MAGIC) {
            watchdog_hw->scratch[0] = STANDALONE_MAGIC;
        }
        for (uint n = 0; n * 32 < NUM_IRQS; n++) {
            irq_set_mask_n_enabled(n, ~0u, false);
        }
        // Overwrites the loader's own data, but for the stack (device.py checks): no globals or
        // library calls from here on.
        auto src = reinterpret_cast<const u32*>(IMAGE_BASE + PAGE_SIZE);
        for (u32 i = 0; i < image.segment_count; i++) {
            auto dst = reinterpret_cast<volatile u32*>(image.segments[i].addr);
            for (u32 n = (image.segments[i].size + 3) / 4; n != 0; n--) {
                *dst++ = *src++;
            }
        }
#if PICO_RP2040
        ((void (*)())image.entry)(); // sets the firmware's vector table and stack
#else
        rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_RAM_IMAGE | REBOOT2_FLAG_NO_RETURN_ON_SUCCESS, 1, SRAM_BASE, image.ram_image_size);
#endif
    }
    for (;;) {
        __wfi();
    }
}
