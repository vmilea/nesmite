#pragma once

#include <platform/mcu/storage/rom_cache.hpp>
#include <cstdint>

namespace mite {

// Mailbox through which scripts/device.py drives the firmware over SWD. The script mirrors this
// layout: keep both in sync and bump CONTROL_VERSION on changes.

inline constexpr u32 CONTROL_MAGIC = 0x43444D4E; // "NMDC"
inline constexpr u32 CONTROL_VERSION = 6;

inline constexpr u32 INPUT_CAPACITY = 256;
// an input entry: (frame << INPUT_FRAME_SHIFT) | INPUT_MENU | controller 1's buttons
inline constexpr u32 INPUT_FRAME_SHIFT = 9;
inline constexpr u32 INPUT_MENU = 1 << 8; // opens the quick menu, as Select+Start does
inline constexpr u32 CHECKPOINT_CAPACITY = 32;
inline constexpr u32 STATE_CHUNK_SIZE = 256 * 4; // shares the capture's space

enum ControlStatus : u32
{
    STATUS_BOOTING, // not written by the firmware: the host clears the block before booting
    STATUS_READY, // waiting for COMMAND_RUN
    STATUS_RUNNING,
    STATUS_CAPTURE, // capture[] holds line capture_y, the host resumes by setting STATUS_RUNNING
    STATUS_DONE,
    STATUS_ERROR, // see error
    STATUS_ROM_MISSING, // entry_addr, rom.seq, and rom.extent tell where to write it, then reboot
    STATUS_STATE_IN, // the host writes the next state_chunk_size bytes of the initial state, then sets STATUS_RUNNING
    STATUS_STATE_OUT, // state_chunk holds the next state_chunk_size bytes of the final state, as above
};

inline constexpr u32 COMMAND_RUN = 1;
inline constexpr u32 COMMAND_STOP = 2; // ends the run after the current frame

inline constexpr u32 FLAG_HASH_OUTPUT = 1; // fills video_hash, audio_hash, and checkpoints
inline constexpr u32 FLAG_REWRITE_ROM = 2; // reports the ROM missing even if present
inline constexpr u32 FLAG_LIVE = 4; // on the video and audio outputs, at their pace (needs their clock)
inline constexpr u32 FLAG_GAMEPAD = 8; // controllers from the USB and NES gamepads instead of input[]
inline constexpr u32 FLAG_TO_STATE = 16; // streams the final state out (STATUS_STATE_OUT)
inline constexpr u32 FLAG_NO_SPRITE_LIMIT = 32; // see emu_set_limit_sprites()
// mounts the SD card: settings from it, which the menus change, and save states
inline constexpr u32 FLAG_SD = 64;
inline constexpr u32 FLAG_HOME = 128; // starts in Home instead of the ROM
inline constexpr u32 FLAG_QUIT_TO_HOME = 256; // the quick menu's Quit returns to Home instead of ending the run

inline constexpr u32 NO_CAPTURE = ~0u;

struct Control final
{
    u32 magic;
    u32 version;
    u32 status;

    // set by the host before COMMAND_RUN
    u32 command;
    u32 sys_clock_khz; // 0: the output's, replaced with the actual clock
    u32 voltage_mv; // 0: the output's
    u32 frames;
    u32 flags;
    u32 capture_frame; // or NO_CAPTURE
    u32 input_count;
    u32 speed; // when live, the initial speed (see main.cpp): 1 for normal, 0 for half
    u32 overclock; // extra post-render lines, see emu_set_extra_postrender_lines()
    u32 overclock_vblank; // extra vblank lines
    u32 scaling; // 1 + the ScalingMode, or 0 for the card's or the default one
    u32 scanlines; // 1 + the ScanlineMode, likewise
    u32 audio_output; // 1 + the AudioOutput, likewise
    u32 resolution; // the Resolution sent: RESOLUTION_480P but for HDMI from the HSTX
    u32 from_state_size; // if not 0, the initial state, streamed in (STATUS_STATE_IN)

    // results
    u32 entry_addr; // of the game's ROM cache entry, or if missing, of the space reserved for it
    u32 xip_clkdiv;
    u32 xip_rxdelay;
    u32 frames_done;
    u32 frames_paused; // in the menu, left out of the cycle counts
    u32 cycles_lo; // total, over all frames
    u32 cycles_hi;
    u32 min_frame_cycles;
    u32 max_frame_cycles;
    u32 frames_shown; // when live
    u32 uneven_frames; // fast-forwarding, shown after other than as many frames as the speed
    u32 output_lines; // when live, sent during the frames
    u32 late_lines; // when live, see output_late_lines()
    u32 unfinished_lines; // when live, see output_unfinished_lines()
    u32 audio_underruns; // when live, see audio_underruns()
    u32 xip_accesses; // XIP cache counters over all frames, saturating
    u32 xip_hits;
    u32 video_hash;
    u32 audio_hash;
    u32 state_hash; // FNV-1a of the final save state
    u32 state_size;
    u32 capture_y;
    u32 state_chunk_size;
    char error[64];

    // The ROM's identity, set by the host, looked up in the ROM cache and checked before running. If
    // missing, the firmware sets seq and extent for the new entry.
    CachedRomHeader rom;

    u32 input[INPUT_CAPACITY]; // by increasing frame, as `--input`
    u32 checkpoints[CHECKPOINT_CAPACITY][2]; // video and audio hash every CHECKPOINT_FRAMES
    union
    {
        u32 capture[256];
        u8 state_chunk[STATE_CHUNK_SIZE];
    };
};

} // namespace mite
