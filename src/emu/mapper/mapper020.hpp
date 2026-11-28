#pragma once

#include <base/log.hpp>
#include <base/min_max.hpp>
#include <emu/apu_mapper.hpp>
#include <emu/bus.hpp>
#include <emu/common.hpp>
#include <emu/cpu.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <cstring>

namespace mite {

// Per wave step and volume step (Q14), by $4089's master volume (full, 2/3, 2/4, 2/5): at full volume,
// 2.4 times an APU square, as on a Famicom
static constexpr MITE_HOT_RODATA_ALONE u16 FDS_MASTER_VOLUMES[4] = {6868, 4579, 3434, 2747};

// The modulation counter's step by table entry, entry 4 resetting it
static constexpr MITE_HOT_RODATA_ALONE s8 FDS_MOD_STEPS[8] = {0, 1, 2, 4, 0, -4, -2, -1};

// The Famicom Disk System's RAM adapter: 32 KiB of PRG RAM at $6000-$DFFF, the BIOS at $E000, 8 KiB of
// CHR RAM, a timer IRQ, and the disk drive. The drive: once the motor runs and
// the game asks it to scan, the head starts from the side's start, and a byte passes under it every
// 149 1/3 CPU cycles until the side's end, where the motor stops. A .fds file holds only the blocks:
// the gaps before them and their CRCs are made up as the head passes, and
// CRCs are always taken as good.
//
// Saving: games write blocks the way they're read, through the BIOS: a gap, the $80 mark, then the
// block's bytes. Those bytes replace the side's data from the head's position on.
//
// The disk itself is read-only (in flash, on the boards). So when a game changes a byte, the piece of
// the side holding it (FDS_PIECE_SIZE bytes) is copied to the chip RAM, and the copy changes instead.
// Up to FDS_PIECE_COPIES pieces can be copied: changes to others are dropped. After the copies, a
// 2-byte tag per copy says which piece it holds: its number on the disk plus 1, so that 0 means
// unused and a blank save holds none. The battery keeps the copies and their tags.
//
// Sound: a 64-step wave whose pitch a modulator bends, with envelopes for its volume and the
// modulation's depth. The wave and the modulator step every 16 CPU cycles, as on the chip, and volume changes take effect where the wave restarts. The chip's 2 kHz low-pass
// filter isn't modeled.
class Mapper20 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_FDS;
    static constexpr u8 STATE_VERSION = 1;

private:
    static constexpr u8 NO_DISK = 0xFF;
    static constexpr u32 START_CYCLES = 50000; // from the scan's start to the first byte
    static constexpr u32 INSERT_CYCLES = 1789773; // a second, from ejecting to inserting
    static constexpr u16 LEAD_IN_SIZE = 28300 / 8; // the gap before the first block
    static constexpr u16 GAP_SIZE = 976 / 8; // between blocks
    static constexpr u32 DISK_ID_OFFSET = 15; // in the disk info block: maker, name, version, side...
    static constexpr u32 DISK_ID_SIZE = 10;
    static constexpr u16 ID_CHECK_RETURN = 0xE447; // as pushed by the BIOS's JSR at $E445
    static constexpr u32 ID_CHECK_DEPTH = 16; // the stack bytes searched for it

    // $4025
    static constexpr u8 CONTROL_SCAN = 0x01; // 0: the drive stays at the side's start
    static constexpr u8 CONTROL_MOTOR_OFF = 0x02;
    static constexpr u8 CONTROL_READ = 0x04; // else write
    static constexpr u8 CONTROL_H_MIRRORING = 0x08;
    static constexpr u8 CONTROL_CRC_TRANSFER = 0x10; // writes the CRC rather than $4024
    static constexpr u8 CONTROL_CRC_ENABLED = 0x40; // 0: reading waits for a block's start
    static constexpr u8 CONTROL_IRQ = 0x80; // on each byte transferred

    static constexpr u32 AUDIO_TICK_CYCLES = 16;
    static constexpr u8 ENVELOPE_OFF = 0x80; // $4080, $4084
    static constexpr u8 ENVELOPE_INCREASE = 0x40;
    static constexpr u8 WAVE_HALT = 0x80; // $4083
    static constexpr u8 ENVELOPES_HALT = 0x40;
    static constexpr u8 MOD_OFF = 0x80; // $4087
    static constexpr u8 MOD_FORCE_STEP = 0x40;
    static constexpr u8 WAVE_WRITE = 0x80; // $4089

    enum Drive : u8
    {
        DRIVE_STOPPED, // the head is back at the side's start
        DRIVE_STARTING,
        DRIVE_SCANNING,
    };

    // what the head is over
    enum Segment : u8
    {
        SEGMENT_GAP, // zeros
        SEGMENT_MARK, // the $80 ending a gap
        SEGMENT_BLOCK, // the file's bytes
        SEGMENT_CRC,
        SEGMENT_END, // zeros to the side's end
    };

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.control = CONTROL_MOTOR_OFF | CONTROL_READ;
        state_.disk_regs_enabled = true;
        state_.side = 0; // side A, inserted
        set_prg_bank(0, 1, BANK_BINDING_RAM);
        set_prg_bank(1, 2, BANK_BINDING_RAM);
        set_prg_bank(2, 3, BANK_BINDING_RAM);
        state_.audio_time = emu_device_time() + 1;
        state_.envelope_speed = 0xE8; // as the BIOS sets it
        state_.sound_enabled = true;
        copies_ = mem_chip_ram();
        wave_ = copies_ + FDS_DISK_CHANGES_SIZE;
        full_logged_ = false;
        update_wave_pitch();
    }

    u8 mem_read_low_range(u16 addr) override
    {
        auto& s = state_;
        switch (addr) {
        case 0x4030: {
            u8 val = (s.timer_irq ? 0x01 : 0x00) | (s.control & CONTROL_H_MIRRORING) | (s.transfer_flag ? 0x80 : 0x00);
            s.timer_irq = false;
            update_irq();
            return val;
        }
        case 0x4031:
            s.transfer_flag = false;
            s.disk_irq = false;
            update_irq();
            return s.read_data;
        case 0x4032: {
            bool no_disk = s.side == NO_DISK;
            return (open_bus_read(addr) & 0xF8) | (no_disk ? 0x05 : 0x00) | (no_disk || s.drive != DRIVE_SCANNING ? 0x02 : 0x00);
        }
        case 0x4033:
            return (s.motor_on ? 0x80 : 0x00) | s.ext_out; // the battery is good
        case 0x4090:
            return (open_bus_read(addr) & 0xC0) | s.volume_gain;
        case 0x4092:
            return (open_bus_read(addr) & 0xC0) | s.mod_gain;
        default:
            if (0x4040 <= addr && addr < 0x4080) {
                catch_up_audio(emu_device_time());
                return (open_bus_read(addr) & 0xC0) | wave_[(s.master & WAVE_WRITE) ? addr & 0x3F : wave_position()];
            }
            return open_bus_read(addr);
        }
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            Mapper::mem_write_low_range(addr, val);
            return;
        }
        if (0x4040 <= addr && addr <= 0x408A) {
            write_audio(addr, val);
            return;
        }
        auto& s = state_;
        if (!s.disk_regs_enabled && 0x4024 <= addr && addr <= 0x4026) {
            return;
        }
        switch (addr) {
        case 0x4020:
            s.timer_reload = (s.timer_reload & 0xFF00) | val;
            break;
        case 0x4021:
            s.timer_reload = (u16)((s.timer_reload & 0x00FF) | (val << 8));
            break;
        case 0x4022:
            s.timer_repeat = (val & 0x01) != 0;
            s.timer_enabled = (val & 0x02) && s.disk_regs_enabled;
            if (s.timer_enabled) {
                s.timer_time = emu_device_time() + s.timer_reload + 1;
            } else {
                s.timer_irq = false;
                update_irq();
            }
            schedule();
            break;
        case 0x4023:
            if (!(val & 0x02) && s.sound_enabled) {
                // the sound's reset: volume envelope off, modulation counter cleared
                write_audio(0x4080, ENVELOPE_OFF);
                write_audio(0x4085, 0);
            }
            s.sound_enabled = (val & 0x02) != 0;
            s.disk_regs_enabled = (val & 0x01) != 0;
            if (!s.disk_regs_enabled) {
                s.timer_enabled = false;
                s.timer_irq = false;
                s.ext_out = 0x7F;
                write_control(CONTROL_MOTOR_OFF | CONTROL_READ);
            }
            break;
        case 0x4024:
            s.write_data = val;
            s.transfer_flag = false;
            s.disk_irq = false;
            update_irq();
            break;
        case 0x4025:
            write_control(val);
            break;
        case 0x4026:
            s.ext_out = val & 0x7F;
            break;
        }
    }

    void on_deadline() override
    {
        auto& s = state_;
        u32 now = emu_device_time();
        auto due = [now](u32 time) {
            return (s32)(now - time) >= 0;
        };
        if (s.timer_enabled && due(s.timer_time)) {
            s.timer_irq = true;
            update_irq();
            s.timer_time += s.timer_reload + 1;
            s.timer_enabled = s.timer_repeat;
        }
        if (s.inserting && due(s.insert_time)) {
            s.inserting = false;
            s.side = s.next_side;
            update_drive();
        }
        if (s.drive != DRIVE_STOPPED && due(s.drive_time)) {
            if (s.drive == DRIVE_STARTING) {
                s.drive = DRIVE_SCANNING;
                s.segment = SEGMENT_GAP;
                s.segment_left = LEAD_IN_SIZE;
                s.offset = 0;
                s.head = 0;
                s.gap_ended = false;
            }
            transfer_byte();
        }
        schedule();
    }

    void pause(u32 cycles) override
    {
        state_.timer_time += cycles;
        state_.drive_time += cycles;
        state_.insert_time += cycles;
        state_.audio_time += cycles;
    }

    bool has_expansion_audio() const override
    {
        return true;
    }

    MITE_NEVER_INLINE void catch_up_audio(u32 time) override
    {
        auto& s = state_;
        if ((s32)(time - s.audio_time) < 0) {
            return;
        }
        // the wave alone up to the ticks where an envelope or the modulator steps (none while halted)
        u32 ticks = (time - s.audio_time) / AUDIO_TICK_CYCLES + 1;
        while (ticks != 0) {
            u32 quiet = min(ticks, quiet_ticks());
            skip_quiet_ticks(quiet);
            ticks -= quiet;
            if (ticks != 0) {
                audio_tick(s.audio_time);
                s.audio_time += AUDIO_TICK_CYCLES;
                ticks--;
            }
        }
    }

    s32 resync_audio(u32 time) override
    {
        level_ = audio_level();
        return level_;
    }

    MITE_COLD void on_state_loaded() override
    {
        update_wave_pitch();
    }

    MITE_COLD u8 disk_side() override
    {
        return state_.inserting ? state_.next_side : state_.side;
    }

    MITE_COLD void insert_disk(u8 side) override
    {
        auto& s = state_;
        s.side = NO_DISK;
        s.next_side = side;
        s.inserting = true;
        s.insert_time = emu_device_time() + INSERT_CYCLES;
        update_drive();
        schedule();
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // $4025, or what disabling the disk registers sets it to
    MITE_COLD void write_control(u8 val)
    {
        auto& s = state_;
        if (writes_data(s.control) && !writes_data(val) && s.segment == SEGMENT_BLOCK) {
            // the game stopped writing the block's bytes: its CRC follows
            s.segment = SEGMENT_CRC;
            s.segment_left = 2;
        }
        s.control = val;
        emu_set_nametable_layout((val & CONTROL_H_MIRRORING) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
        s.disk_irq = false; // as FCEUX, puNES and Nintendulator do (unlicensed games show error $20 at power-on without)
        update_irq();
        s.motor_on = (val & CONTROL_MOTOR_OFF) == 0;
        update_drive();
        schedule();
    }

    // after the motor, the scan or the disk changed
    MITE_COLD void update_drive()
    {
        auto& s = state_;
        bool scan = (s.control & CONTROL_SCAN) != 0;
        if (!s.motor_on || s.side == NO_DISK) {
            s.drive = DRIVE_STOPPED;
        } else if (s.drive == DRIVE_STARTING && !scan) {
            s.drive = DRIVE_STOPPED;
        } else if (s.drive == DRIVE_STOPPED && scan) {
            pick_side();
            s.drive = DRIVE_STARTING;
            s.drive_time = emu_device_time() + START_CYCLES;
            s.drive_phase = 0;
        }
    }

    // Inserts the side the BIOS's disk ID check asks for, if it isn't in and only one matches, sparing a
    // flip when a game asks for a side without waiting to see the drive empty. The check runs as the
    // drive starts, with its return address on the stack (the core doesn't see the BIOS's code run)
    // and $00-$01 pointing to the ID, $FF matching any byte. Other routines (the BIOS's disk info,
    // games' own loaders) start the drive with something else at $00-$01.
    MITE_COLD void pick_side()
    {
        auto& s = state_;
        auto stack = [](u32 i) {
            return mem_peek((u16)(0x0100 | ((cpu_stack_pointer() + i) & 0xFF)));
        };
        bool checking = false;
        for (u32 i = 1; i < ID_CHECK_DEPTH && !checking; i++) {
            checking = stack(i) == (u8)ID_CHECK_RETURN && stack(i + 1) == ID_CHECK_RETURN >> 8;
        }
        if (!checking) {
            return;
        }
        u16 id = (u16)(mem_peek(0x0000) | mem_peek(0x0001) << 8);
        u32 matches = 0;
        u8 match = 0;
        for (u8 side = 0; side < cart.disk_side_count; side++) {
            bool same = true;
            for (u32 i = 0; i < DISK_ID_SIZE && same; i++) {
                u8 wanted = mem_peek((u16)(id + i));
                same = wanted == 0xFF || wanted == disk_byte(side, DISK_ID_OFFSET + i);
            }
            if (same) {
                matches++;
                match = side;
            }
        }
        if (matches == 1 && match != s.side) {
            MITE_LOGI("Inserting disk side %u, which the game asks for", (uint)match);
            s.side = match;
        }
    }

    // the byte under the head goes to or from the game (cold: only while the disk turns, between
    // bytes 149 cycles apart)
    MITE_COLD void transfer_byte()
    {
        auto& s = state_;
        bool irq = (s.control & CONTROL_IRQ) != 0;
        if (s.control & CONTROL_READ) {
            u8 data = head_byte();
            if ((s.control & CONTROL_CRC_ENABLED) == 0) {
                s.gap_ended = false;
            } else if (data != 0 && !s.gap_ended) {
                s.gap_ended = true; // the mark is transferred without an IRQ
                irq = false;
            }
            if (s.gap_ended) {
                s.transfer_flag = true;
                s.read_data = data;
                s.disk_irq |= irq;
            }
        } else {
            if ((s.control & CONTROL_CRC_TRANSFER) == 0) {
                s.transfer_flag = true;
                s.disk_irq |= irq;
                write_byte();
            }
            s.gap_ended = false;
        }

        if (advance_head()) {
            s.drive_time += s.drive_phase == 2 ? 150 : 149;
            s.drive_phase = s.drive_phase == 2 ? 0 : s.drive_phase + 1;
        } else {
            s.drive = DRIVE_STOPPED;
            s.motor_on = false;
            s.disk_irq |= irq; // Kosodate Gokko's disk copier waits for it
        }
        update_irq();
    }

    MITE_COLD u8 head_byte()
    {
        const auto& s = state_;
        switch (s.segment) {
        case SEGMENT_MARK:
            return 0x80;
        case SEGMENT_BLOCK:
            return disk_byte(s.side, s.offset);
        case SEGMENT_CRC:
            return s.segment_left == 2 ? 0x4D : 0x62;
        default:
            return 0x00;
        }
    }

    // moves the head to the next byte, returns false past the side's end
    MITE_COLD bool advance_head()
    {
        auto& s = state_;
        s.head++;
        if (s.segment == SEGMENT_BLOCK) {
            s.offset++;
        }
        if (--s.segment_left != 0) {
            return true;
        }
        switch (s.segment) {
        case SEGMENT_GAP:
            start_block();
            break;
        case SEGMENT_MARK:
            s.segment = SEGMENT_BLOCK;
            s.segment_left = s.block_size;
            break;
        case SEGMENT_BLOCK:
            if (s.offset == FDS_SIDE_SIZE) {
                start_end(); // after data that isn't a block
            } else {
                s.segment = SEGMENT_CRC;
                s.segment_left = 2;
            }
            break;
        case SEGMENT_CRC:
            s.segment = SEGMENT_GAP;
            s.segment_left = GAP_SIZE;
            break;
        default:
            return false;
        }
        return s.segment != SEGMENT_END || s.segment_left != 0;
    }

    // after a gap: the block's mark, or what follows the last block
    MITE_COLD void start_block()
    {
        auto& s = state_;
        if (s.offset == FDS_SIDE_SIZE) {
            start_end();
            return;
        }
        u8 type = disk_byte(s.side, s.offset);
        u32 size;
        switch (type) {
        case 1: // disk info
            size = 56;
            break;
        case 2: // file amount
            size = 2;
            break;
        case 3: // file header
            size = 16;
            break;
        case 4: // file data, sized by its header
            size = 1 + (s.offset < 3 ? 0 : disk_byte(s.side, s.offset - 3) | (disk_byte(s.side, s.offset - 2) << 8));
            break;
        default: // not a block: the rest of the side as is
            size = 0;
            break;
        }
        if (size == 0) {
            size = FDS_SIDE_SIZE - s.offset;
        } else if (FDS_SIDE_SIZE <= s.offset + size) {
            start_end(); // a block cut short is left out
            return;
        }
        s.data_end = (u16)(s.offset + size);
        if (type == 4 && s.data_end < FDS_SIDE_SIZE && disk_byte(s.side, s.data_end) > 3) {
            // followed by something other than a block (or the blank end): some unlicensed games hide
            // data there from the BIOS, behind a short file, and read the whole as one block
            size = FDS_SIDE_SIZE - s.offset;
        }
        s.segment = SEGMENT_MARK;
        s.segment_left = 1;
        s.block_size = (u16)size;
    }

    MITE_COLD void start_end()
    {
        auto& s = state_;
        s.segment = SEGMENT_END;
        s.segment_left = s.head < FDS_SIDE_SIZE ? (u16)(FDS_SIDE_SIZE - s.head) : 0;
    }

    // whether the drive writes $4024's bytes (else it reads, or writes zeros or the CRC)
    static bool writes_data(u8 control)
    {
        return (control & (CONTROL_READ | CONTROL_CRC_ENABLED | CONTROL_CRC_TRANSFER)) == CONTROL_CRC_ENABLED;
    }

    // writes $4024 or a zero: zeros make a gap, its first nonzero byte is the mark, and the bytes
    // after it go to the side's data
    MITE_COLD void write_byte()
    {
        auto& s = state_;
        bool data = writes_data(s.control);
        u8 val = data ? s.write_data : 0x00;
        if (data && s.segment == SEGMENT_BLOCK) {
            write_disk(s.offset, val);
        } else if (val != 0 && s.offset < FDS_SIDE_SIZE) {
            s.segment = SEGMENT_MARK;
            s.segment_left = 1;
            s.block_size = (u16)(FDS_SIDE_SIZE - s.offset); // until the game stops writing it
        } else if (s.segment != SEGMENT_END) {
            if (s.segment == SEGMENT_BLOCK) {
                s.offset = min(s.offset, s.data_end); // after a stretched file, as if its CRC and gap followed
            }
            s.segment = SEGMENT_GAP; // until the mark
            s.segment_left = GAP_SIZE;
        }
    }

    // the byte at offset on the side, from its piece's copy if it has one
    MITE_COLD u8 disk_byte(u8 side, u32 offset)
    {
        const u8* copy = piece_copy(side, offset, false);
        return copy != nullptr ? copy[offset % FDS_PIECE_SIZE] : cart.disk[side * FDS_SIDE_STRIDE + offset];
    }

    // changes the byte at offset on the inserted side
    MITE_COLD void write_disk(u32 offset, u8 val)
    {
        if (disk_byte(state_.side, offset) == val) {
            return; // saves a copy
        }
        if (u8* copy = piece_copy(state_.side, offset, true)) {
            copy[offset % FDS_PIECE_SIZE] = val;
        } else if (!full_logged_) {
            MITE_LOGW("Ignoring disk writes: only %u pieces can change", (uint)FDS_PIECE_COPIES);
            full_logged_ = true;
        }
    }

    // the copy of the piece holding offset on the side, or nullptr. With make, copies the piece if it
    // has no copy yet and there's room.
    MITE_COLD u8* piece_copy(u8 side, u32 offset, bool make)
    {
        static_assert(255 * FDS_SIDE_STRIDE / FDS_PIECE_SIZE < UINT16_MAX);
        u32 piece = (side * FDS_SIDE_STRIDE + offset) / FDS_PIECE_SIZE;
        u8* tags = copies_ + FDS_PIECE_COPIES * FDS_PIECE_SIZE; // little-endian
        for (u32 copy = 0; copy < FDS_PIECE_COPIES; copy++) {
            u8* data = copies_ + copy * FDS_PIECE_SIZE;
            u32 tag = tags[2 * copy] | tags[2 * copy + 1] << 8;
            if (tag == 0) {
                if (!make) {
                    return nullptr;
                }
                memcpy(data, cart.disk + piece * FDS_PIECE_SIZE, FDS_PIECE_SIZE);
                tag = piece + 1;
                tags[2 * copy] = (u8)tag;
                tags[2 * copy + 1] = (u8)(tag >> 8);
            }
            if (tag == piece + 1) {
                return data;
            }
        }
        return nullptr;
    }

    MITE_NEVER_INLINE void write_audio(u16 addr, u8 val)
    {
        auto& s = state_;
        u32 time = emu_device_time();
        catch_up_audio(time);
        if (!s.sound_enabled && (addr == 0x4080 || addr == 0x4085 || addr == 0x4088)) {
            return;
        }
        if (addr < 0x4080) {
            if (s.master & WAVE_WRITE) {
                wave_[addr & 0x3F] = val & 0x3F;
            }
            return;
        }
        switch (addr) {
        case 0x4080:
            write_envelope(s.volume_envelope, s.volume_gain, s.volume_envelope_left, val);
            if (wave_position() == 0 || s.volume_gain == 0) {
                s.output_gain = min<u8>(s.volume_gain, 32);
            }
            break;
        case 0x4082:
            s.pitch = (s.pitch & 0x0F00) | val;
            break;
        case 0x4083:
            s.pitch = (u16)((s.pitch & 0x00FF) | ((val & 0x0F) << 8));
            s.wave_control = val & (WAVE_HALT | ENVELOPES_HALT);
            if (val & WAVE_HALT) {
                s.wave_accumulator = 0;
                s.output_gain = min<u8>(s.volume_gain, 32);
            }
            if (val & ENVELOPES_HALT) {
                s.volume_envelope_left = envelope_period(s.volume_envelope);
                s.mod_envelope_left = envelope_period(s.mod_envelope);
            }
            break;
        case 0x4084:
            write_envelope(s.mod_envelope, s.mod_gain, s.mod_envelope_left, val);
            break;
        case 0x4085:
            s.mod_counter = val & 0x7F;
            break;
        case 0x4086:
            s.mod_pitch = (s.mod_pitch & 0x0F00) | val;
            break;
        case 0x4087:
            s.mod_pitch = (u16)((s.mod_pitch & 0x00FF) | ((val & 0x0F) << 8));
            s.mod_control = val & (MOD_OFF | MOD_FORCE_STEP);
            if (val & MOD_OFF) {
                s.mod_accumulator &= ~0x1FFFu; // keeps the table's position
            }
            break;
        case 0x4088:
            if (s.mod_control & MOD_OFF) {
                mod_table()[s.mod_accumulator >> 13] = val & 0x07;
                s.mod_accumulator = (s.mod_accumulator + 0x2000) & 0x3FFFF;
            }
            break;
        case 0x4089:
            if ((val & WAVE_WRITE) && !(s.master & WAVE_WRITE)) {
                s.held_level = (u16)audio_level(); // the output holds while the wave is written
            }
            s.master = val & (WAVE_WRITE | 0x03);
            break;
        case 0x408A:
            s.envelope_speed = val;
            break;
        }
        update_wave_pitch();
        update_audio_level(time);
    }

    // $4080 or $4084: the speed (or the gain, without the envelope), direction and mode
    void write_envelope(u8& envelope, u8& gain, s32& left, u8 val)
    {
        envelope = val;
        left = envelope_period(val);
        if (val & ENVELOPE_OFF) {
            gain = val & 0x3F;
        }
    }

    s32 envelope_period(u8 envelope) const
    {
        return 8 * ((envelope & 0x3F) + 1) * (state_.envelope_speed + 1);
    }

    // returns whether the gain changed
    MITE_ALWAYS_INLINE bool tick_envelope(u8 envelope, u8& gain, s32& left)
    {
        if (envelope & ENVELOPE_OFF) {
            return false;
        }
        left -= AUDIO_TICK_CYCLES;
        if (left > 0) {
            return false;
        }
        left += envelope_period(envelope);
        if ((envelope & ENVELOPE_INCREASE) && gain < 32) {
            gain++;
            return true;
        }
        if (!(envelope & ENVELOPE_INCREASE) && gain > 0) {
            gain--;
            return true;
        }
        return false;
    }

    MITE_ALWAYS_INLINE bool mod_running() const
    {
        return !(state_.mod_control & MOD_OFF) && state_.mod_pitch != 0;
    }

    bool envelopes_running() const
    {
        const auto& s = state_;
        return !(s.wave_control & (WAVE_HALT | ENVELOPES_HALT)) && s.envelope_speed != 0;
    }

    // the ticks before the next one where an envelope or the modulator steps
    MITE_ALWAYS_INLINE u32 quiet_ticks() const
    {
        const auto& s = state_;
        u32 quiet = UINT32_MAX;
        if (envelopes_running()) {
            if (!(s.volume_envelope & ENVELOPE_OFF)) {
                quiet = (u32)(s.volume_envelope_left - 1) / AUDIO_TICK_CYCLES;
            }
            if (!(s.mod_envelope & ENVELOPE_OFF)) {
                quiet = min(quiet, (u32)(s.mod_envelope_left - 1) / AUDIO_TICK_CYCLES);
            }
        }
        if (mod_running()) {
            if (s.mod_control & MOD_FORCE_STEP) {
                return 0;
            }
            quiet = min(quiet, (0xFFF - (s.mod_accumulator & 0xFFF)) / s.mod_pitch);
        }
        return quiet;
    }

    // ticks where only the wave steps
    MITE_NEVER_INLINE void skip_quiet_ticks(u32 ticks)
    {
        auto& s = state_;
        if (envelopes_running()) {
            s.volume_envelope_left -= (s.volume_envelope & ENVELOPE_OFF) ? 0 : ticks * AUDIO_TICK_CYCLES;
            s.mod_envelope_left -= (s.mod_envelope & ENVELOPE_OFF) ? 0 : ticks * AUDIO_TICK_CYCLES;
        }
        if (mod_running()) {
            s.mod_accumulator += ticks * s.mod_pitch; // without a carry into the table's position
        }
        u32 time = s.audio_time;
        s.audio_time += ticks * AUDIO_TICK_CYCLES;
        if (s.wave_control & WAVE_HALT) {
            return;
        }
        u32 accumulator = s.wave_accumulator;
        u32 pitch = wave_pitch_;
        u32 position = accumulator >> 18;
        s32 level = level_;
        u32 master = FDS_MASTER_VOLUMES[s.master & 0x03];
        u32 scale = s.output_gain * master;
        bool held = (s.master & WAVE_WRITE) != 0;
        for (; ticks != 0; ticks--, time += AUDIO_TICK_CYCLES) {
            accumulator = (accumulator + pitch) & 0xFFFFFF;
            if (accumulator >> 18 == position) {
                continue;
            }
            position = accumulator >> 18;
            if (position == 0) {
                s.output_gain = min<u8>(s.volume_gain, 32);
                scale = s.output_gain * master;
            }
            s32 next = held ? level : (s32)((wave_[position] * scale) >> 14);
            if (next != level) {
                apu_add_expansion_delta(time, next - level);
                level = next;
            }
        }
        s.wave_accumulator = accumulator;
        level_ = level;
    }

    // the wave and the modulator step
    MITE_ALWAYS_INLINE void audio_tick(u32 time)
    {
        auto& s = state_;
        bool halted = (s.wave_control & WAVE_HALT) != 0;
        bool pitch_changed = false;
        if (!halted && !(s.wave_control & ENVELOPES_HALT) && s.envelope_speed != 0) {
            tick_envelope(s.volume_envelope, s.volume_gain, s.volume_envelope_left);
            pitch_changed = tick_envelope(s.mod_envelope, s.mod_gain, s.mod_envelope_left);
        }
        if (mod_running()) {
            u32 old = s.mod_accumulator;
            u32 next = old + ((s.mod_control & MOD_FORCE_STEP) ? 0x1000 : s.mod_pitch);
            s.mod_accumulator = next & 0x3FFFF;
            if ((next ^ old) & 0x1000) {
                // a step of the table, each entry used twice
                u8 entry = mod_table()[old >> 13];
                s.mod_counter = entry == 4 ? 0 : (s.mod_counter + FDS_MOD_STEPS[entry]) & 0x7F;
                pitch_changed = true;
            }
        }
        if (pitch_changed) {
            update_wave_pitch();
        }
        if (!halted) {
            u32 position = wave_position();
            s.wave_accumulator = (s.wave_accumulator + wave_pitch_) & 0xFFFFFF;
            if (wave_position() == 0) {
                s.output_gain = min<u8>(s.volume_gain, 32);
            }
            if (wave_position() != position) {
                update_audio_level(time);
            }
        }
    }

    // the wave's step per tick: its pitch, bent by the modulator's counter times its gain
    MITE_NEVER_INLINE void update_wave_pitch()
    {
        const auto& s = state_;
        s32 counter = (s32)((u32)s.mod_counter << 25) >> 25;
        s32 offset = counter * s.mod_gain;
        if ((offset & 0x0F) && !(offset & 0x800)) {
            offset += 0x20; // rounds up when positive
        }
        u32 factor = (u32)((offset + 0x400) >> 4) & 0xFF;
        wave_pitch_ = (s.pitch * factor) & 0xFFFFF;
    }

    u32 wave_position() const
    {
        return state_.wave_accumulator >> 18;
    }

    MITE_ALWAYS_INLINE s32 audio_level() const
    {
        const auto& s = state_;
        if (s.master & WAVE_WRITE) {
            return s.held_level;
        }
        return (wave_[wave_position()] * s.output_gain * FDS_MASTER_VOLUMES[s.master & 0x03]) >> 14;
    }

    MITE_ALWAYS_INLINE void update_audio_level(u32 time)
    {
        s32 level = audio_level();
        if (level != level_) {
            apu_add_expansion_delta(time, level - level_);
            level_ = level;
        }
    }

    u8* mod_table() const
    {
        return wave_ + 64;
    }

    MITE_NEVER_INLINE void update_irq()
    {
        if (state_.timer_irq || state_.disk_irq) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        } else {
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
        }
    }

    MITE_NEVER_INLINE void schedule()
    {
        const auto& s = state_;
        std::optional<u32> deadline;
        auto consider = [&](bool active, u32 time) {
            if (active && (!deadline || (s32)(time - *deadline) < 0)) {
                deadline = time;
            }
        };
        consider(s.timer_enabled, s.timer_time);
        consider(s.drive != DRIVE_STOPPED, s.drive_time);
        consider(s.inserting, s.insert_time);
        emu_set_mapper_deadline(deadline);
    }

    // saved as a whole
    struct State final
    {
        u32 timer_time; // of the timer's next IRQ, if enabled
        u32 drive_time; // of the next byte under the head, unless stopped
        u32 insert_time; // of next_side, if inserting
        u32 head; // bytes from the side's start
        u32 audio_time; // of the next tick
        u32 wave_accumulator; // the position in bits 18-23
        u32 mod_accumulator; // the table's position in bits 12-17, each entry taking two
        s32 volume_envelope_left; // cycles to the envelope's next tick
        s32 mod_envelope_left;
        u16 timer_reload;
        u16 offset; // of the next block byte in the side's data
        u16 segment_left; // bytes, the head's included
        u16 block_size; // after the mark
        u16 data_end; // of the block being read, by its type or header, even if stretched
        u16 pitch; // $4082-$4083
        u16 mod_pitch; // $4086-$4087
        u16 held_level; // while the wave is written
        bool timer_enabled;
        bool timer_repeat;
        bool timer_irq;
        bool disk_irq;
        bool disk_regs_enabled; // $4023 bit 0
        bool motor_on; // until the side's end
        bool transfer_flag; // $4030 bit 7: a byte was transferred
        bool gap_ended; // reading a block
        bool inserting;
        bool sound_enabled; // $4023 bit 1
        u8 control; // $4025
        u8 write_data; // $4024
        u8 read_data; // $4031
        u8 ext_out; // $4026
        u8 side; // inserted, or NO_DISK
        u8 next_side;
        Drive drive;
        Segment segment;
        u8 drive_phase; // the byte period's thirds of a cycle
        u8 volume_envelope; // $4080
        u8 volume_gain;
        u8 output_gain; // the volume gain, taken where the wave restarts, at most 32
        u8 mod_envelope; // $4084
        u8 mod_gain;
        u8 mod_counter; // 7-bit signed
        u8 wave_control; // $4083's WAVE_HALT and ENVELOPES_HALT
        u8 mod_control; // $4087's MOD_OFF and MOD_FORCE_STEP
        u8 master; // $4089's WAVE_WRITE and master volume
        u8 envelope_speed; // $408A
        u8 padding_[3]; // saved
    };

    State state_ = {};
    u8* copies_ = nullptr; // the chip RAM's start: the copies, then their tags
    u8* wave_ = nullptr; // after the copies: the wave's 64 steps, then the modulation table's 32 entries
    bool full_logged_ = false; // not saved
    u32 wave_pitch_ = 0; // not saved: rebuilt by update_wave_pitch()
    s32 level_ = 0; // not saved: rebuilt by resync_audio()
};

} // namespace mite
