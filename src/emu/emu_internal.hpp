#pragma once

#include <emu/cart.hpp>
#include <emu/common.hpp>
#include <emu/memory.hpp>
#include <emu/nametable_layout.hpp>
#include <optional>

namespace mite {

class Mapper;
struct Scanline;

inline constexpr u8 IRQ_SOURCE_EXTERNAL = 0x01;
inline constexpr u8 IRQ_SOURCE_APU_FRAME_COUNTER = 0x02;
inline constexpr u8 IRQ_SOURCE_DMC = 0x04;

extern MITE_MAPPER_API Cart cart;
extern Mapper* mapper;

// saved as a whole
struct Emu final
{
    u32 cpu_time; // CPU clocks
    u32 frame; // Frame counter
    u32 mapper_deadline; // valid if has_mapper_deadline (std::optional would save garbage when empty)
    u16 scan_y; // Scanline Y (0-261)
    u16 dot; // Horizontal position of PPU (1-341)
    NametableLayout nametable_layout;
    u8 controller_latches[2]; // $4016, $4017
    // $4016 bits 0-2: bit 0 strobes the controllers (the latches reload, and reads don't shift them),
    // bit 2 enables the Family BASIC keyboard
    u8 controller_outputs;
    u8 interrupt_flags;
    bool nmi;
    u8 irq_sources;
    bool has_mapper_deadline;
};

extern MITE_MAPPER_API Emu emu;

// emu_set_light_gun_connected()
extern bool light_gun_connected;
// $4017 reads go through port2_read(), for the light gun or the Family BASIC keyboard
extern bool port2_device;

// Overclocking: during the extra lines, only the CPU runs. The devices that keep time (the APU, the
// mapper's deadline and sound) stand still, their times delayed past the extra lines, and the CPU's
// accesses to them take effect when they resume.
extern MITE_MAPPER_API bool devices_paused;
extern MITE_MAPPER_API u32 devices_resume_time;

// $4011 writes since the previous extra lines' start or emu_run_frame(). Games playing samples write
// it in a loop: they get no extra lines then, as the writes made during them would all take effect at
// once.
extern u16 pcm_writes;

// Whether this frame's vblank began with an NMI. Games starting up or loading a screen run with the
// NMI off, and get no extra vblank lines then: turning it on again in a longer vblank would raise one
// right away, where they don't expect it.
extern bool vblank_nmi;

// whether the devices stand still now, the CPU's accesses to them taking effect at devices_resume_time
MITE_ALWAYS_INLINE bool emu_devices_frozen()
{
    return devices_paused && (s32)(emu.cpu_time - devices_resume_time) < 0;
}

// the time the APU and the mapper's timers see
MITE_ALWAYS_INLINE u32 emu_device_time()
{
    if (emu_devices_frozen()) [[unlikely]] {
        return devices_resume_time;
    }
    return emu.cpu_time;
}

MITE_MAPPER_API void emu_set_nametable_layout(NametableLayout value);

void emu_set_nmi_flag();

void emu_clear_nmi_flag();

MITE_MAPPER_API void emu_add_irq_source(u8 irq_source);

MITE_MAPPER_API void emu_remove_irq_source(u8 irq_source);

MITE_MAPPER_API void emu_set_mapper_deadline(std::optional<u32> deadline);

void emu_update_next_event_time(); // call when a deadline changes

Scanline* emu_get_scanline(); // destination of the current scanline, or nullptr to skip drawing it (whole frames)

void emu_end_frame();

// Overclocking: at the start of line 240, returns whether extra post-render lines come first (with
// the devices standing still, repeating line 240), before the frame ends.
bool emu_begin_extra_postrender_lines();

// at the end of line 260, returns whether extra vblank lines come first (repeating line 260)
bool emu_begin_extra_vblank_lines();

// at the end of an extra line, returns whether another follows
bool emu_next_extra_line();

} // namespace mite
