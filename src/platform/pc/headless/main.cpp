#include <base/data_buffer.hpp>
#include <base/hash.hpp>
#include <base/log.hpp>
#include <base/min_max.hpp>
#include <emu/bus.hpp>
#include <emu/cpu.hpp>
#include <emu/emu.hpp>
#include <emu/frontend_emu.hpp>
#include <emu/memory.hpp>
#include <emu/palette.hpp>
#include <emu/ppu_bus.hpp>
#include <emu/state_codec.hpp>
#include <platform/common/audio/time_stretch.hpp>
#include <platform/common/output_hash.hpp>
#include <platform/common/storage/io.hpp>
#include <platform/common/storage/nes20_db.hpp>
#include <platform/common/storage/rom_folder.hpp>
#include <platform/pc/input/input_script.hpp>
#include <platform/pc/storage/rom_file.hpp>
#include <platform/pc/video/frame_buffer.hpp>
#include <ui/home.hpp>
#include <ui/menu.hpp>
#include <ui/overlay.hpp>
#include <ui/settings.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace mite {

// Exit codes
static constexpr int EXIT_PASS = 0;
static constexpr int EXIT_FAIL = 1;
static constexpr int EXIT_TIMEOUT = 2;
static constexpr int EXIT_ERROR = 3;
static constexpr int EXIT_REFUSED = 4;

struct Capture final
{
    u32 frame;
    const char* path;
    bool colors; // as NES colors rather than an image
};

struct App final
{
    FrameBuffer screen;
    DataBuffer rom_data;
    DataBuffer fds_bios; // for an FDS game
    DataBuffer nes20_db; // empty with --no-nes20-db
    std::vector<s16> audio;
    OutputHash hash;
    TimeStretch stretch;
    u32 stretch_input; // samples before the next piece
    u32 speed; // of the recorded audio
    bool record_audio;
    bool hash_output;
    bool hash_frame;
    bool show_frame;
    bool capture_frame;
    u8 controller1_state;
    bool flip_ab;
    CropMode crop_overscan;
};

static App app;
alignas(32) static u32 captured_pixels[240][256]; // ARGB

Span<const byte> frontend_get_rom_data()
{
    return app.rom_data.span();
}

Span<const byte> frontend_get_fds_bios()
{
    return app.fds_bios.span();
}

void frontend_load_mapper_code(MapperFamily family)
{
}

u16 frontend_get_controller_states()
{
    return app.flip_ab ? flip_ab(app.controller1_state) : app.controller1_state;
}

// never called: no light gun is plugged in
LightGunState frontend_get_light_gun_state()
{
    return {};
}

void frontend_set_colors(const ScanlineColors& colors)
{
    app.screen.set_colors(colors);
}

Scanline* frontend_get_scanline(u8 y)
{
    return app.show_frame ? &app.screen.begin_scanline(y) : nullptr;
}

void frontend_end_frame()
{
    auto samples = emu_audio_samples();
    if (app.record_audio && app.speed == 1) {
        app.audio.insert(app.audio.end(), samples.begin(), samples.end());
    } else if (app.record_audio) {
        // a piece every so many samples, as the output's queue would ask for them at a steady speed
        for (size_t i = 0; i < samples.size();) {
            size_t size = min(samples.size() - i, (size_t)min(TimeStretch::MAX_PUSH, app.stretch_input));
            app.stretch.push(samples.sub(i, size));
            i += size;
            app.stretch_input -= (u32)size;
            if (app.stretch_input == 0) {
                app.stretch_input = TimeStretch::HALF * app.speed;
                if (app.stretch.ready()) {
                    auto piece = app.stretch.next_piece();
                    app.audio.insert(app.audio.end(), piece.begin(), piece.end());
                }
            }
        }
    }
    if (app.hash_output) {
        app.hash.add_audio(samples);
    }
    if (app.hash_output && app.hash_frame && app.show_frame) {
        for (u8 y = 0; y < 240; y++) {
            const ScanlineColors& colors = app.screen.line_colors(y);
            if (y == 0 || &colors != &app.screen.line_colors(y - 1)) {
                app.hash.set_colors(colors);
            }
            app.hash.add_scanline(app.screen.line(y));
        }
    }
    if (app.capture_frame) {
        app.screen.decode(captured_pixels[0], overlay, app.crop_overscan);
    }
}

// as a binary PPM
static IOResult write_capture(const char* path)
{
    char header[32];
    int header_size = snprintf(header, sizeof(header), "P6\n256 240\n255\n");
    DataBuffer file;
    file.resize(header_size + 256 * 240 * 3);
    memcpy(file.data(), header, header_size);
    u8* p = reinterpret_cast<u8*>(file.data()) + header_size;
    for (auto& row : captured_pixels) {
        for (u32 argb : row) {
            *p++ = (u8)(argb >> 16);
            *p++ = (u8)(argb >> 8);
            *p++ = (u8)argb;
        }
    }
    return write_file(path, file.span());
}

// Each line as its 32 NES colors, its emphasis and its 256 indices into them, for tools/composite/
static IOResult write_capture_colors(const char* path)
{
    static constexpr size_t LINE_SIZE = 32 + 1 + 256;
    DataBuffer file;
    file.resize(240 * LINE_SIZE);
    u8* p = reinterpret_cast<u8*>(file.data());
    for (u8 y = 0; y < 240; y++, p += LINE_SIZE) {
        const ScanlineColors& colors = app.screen.line_colors(y);
        memcpy(p, colors.colors, 32);
        p[32] = (u8)colors.emphasis;
        for (u32 x = 0; x < 256; x++) {
            p[33 + x] = app.screen.line(y).pixel(x);
        }
    }
    return write_file(path, file.span());
}

} // namespace mite

int main(int argc, char** argv)
{
    using namespace mite;

    const char* rom_path = nullptr;
    const char* wav_path = nullptr;
    const char* from_state_path = nullptr;
    const char* to_state_path = nullptr;
    const char* recent_path = nullptr;
    const char* battery_path = nullptr;
    u32 max_frames = 600;
    u32 blank_from = UINT32_MAX;
    u32 show_every = 1;
    u32 hash_every = 1;
    Settings settings = DEFAULT_SETTINGS;
    settings.palette = PALETTE_FBX_SMOOTH; // the tests' hashes cover the colors
    bool verbose = false;
    bool round_trip = false;
    bool state_hash = false;
    bool use_nes20_db = true;
    bool usage = false, help = false;
    std::vector<const char*> pass_texts;
    std::vector<const char*> fail_texts;
    std::vector<InputStep> input_steps;
    std::vector<Capture> captures;

    auto lines = [](const char* arg) {
        return (u16)clamp(atoi(arg), 0, (int)MAX_OVERCLOCK_LINES);
    };
    for (int i = 1; i < argc; i++) {
        bool has_value = i + 1 < argc;
        if (!strcmp(argv[i], "--frames") && has_value) {
            max_frames = (u32)atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--pass") && has_value) {
            pass_texts.push_back(argv[++i]);
        } else if (!strcmp(argv[i], "--fail") && has_value) {
            fail_texts.push_back(argv[++i]);
        } else if (!strcmp(argv[i], "--fail-blank") && has_value) {
            blank_from = (u32)atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--input") && has_value && parse_input_script(argv[i + 1], input_steps)) {
            i++;
        } else if (!strcmp(argv[i], "--from-state") && has_value) {
            from_state_path = argv[++i];
        } else if (!strcmp(argv[i], "--to-state") && has_value) {
            to_state_path = argv[++i];
        } else if (!strcmp(argv[i], "--recent") && has_value) {
            recent_path = argv[++i];
        } else if (!strcmp(argv[i], "--battery") && has_value) {
            battery_path = argv[++i];
        } else if (!strcmp(argv[i], "--wav") && has_value) {
            wav_path = argv[++i];
        } else if (!strcmp(argv[i], "--speed") && has_value && atoi(argv[i + 1]) >= 1) {
            app.speed = (u32)atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--show-every") && has_value) {
            show_every = (u32)atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--overclock") && has_value) {
            settings.overclock_lines = lines(argv[++i]);
            settings.overclock_in_vblank = false;
        } else if (!strcmp(argv[i], "--overclock-vblank") && has_value) {
            settings.overclock_lines = lines(argv[++i]);
            settings.overclock_in_vblank = true;
        } else if (!strcmp(argv[i], "--no-sprite-limit")) {
            settings.sprite_limit = false;
        } else if (!strcmp(argv[i], "--no-nes20-db")) {
            use_nes20_db = false;
        } else if (!strcmp(argv[i], "--flip-ab")) {
            settings.flip_ab = true;
        } else if (!strcmp(argv[i], "--hash-every") && has_value) {
            hash_every = (u32)atoi(argv[++i]);
        } else if ((!strcmp(argv[i], "--capture") || !strcmp(argv[i], "--capture-colors")) && i + 2 < argc && (captures.empty() || captures.back().frame < (u32)atoi(argv[i + 1]))) {
            captures.push_back({(u32)atoi(argv[i + 1]), argv[i + 2], !strcmp(argv[i], "--capture-colors")});
            i += 2;
        } else if (!strcmp(argv[i], "--round-trip")) {
            round_trip = true;
        } else if (!strcmp(argv[i], "--state-hash")) {
            state_hash = true;
        } else if (!strcmp(argv[i], "--output-hash")) {
            app.hash_output = true;
        } else if (!strcmp(argv[i], "-v")) {
            verbose = true;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage = help = true;
            break;
        } else if (rom_path == nullptr && argv[i][0] != '-') {
            rom_path = argv[i];
        } else {
            usage = true;
            break;
        }
    }

    usage = usage || (battery_path != nullptr && rom_path == nullptr);
    if (usage) {
        fprintf(stderr,
            "Usage: %s [rom.nes] [--frames N] [--pass TEXT]... [--fail TEXT]... [--fail-blank FRAME]\n"
            "          [--input SEQ]... [--wav PATH] [--speed N] [--show-every N] [--round-trip]\n"
            "          [--state-hash] [--output-hash] [--hash-every N] [--capture FRAME PATH]...\n"
            "          [--capture-colors FRAME PATH]... [--from-state PATH]\n"
            "          [--to-state PATH] [--battery PATH] [--overclock LINES]\n"
            "          [--overclock-vblank LINES]\n"
            "          [--no-sprite-limit] [--no-nes20-db] [--flip-ab] [--recent PATH] [-v]\n"
            "\n"
            "Runs a test ROM without video. ROMs using the blargg $6000 protocol are detected\n"
            "automatically and may finish early. Otherwise, the ROM runs for N frames (default\n"
            "600) and the on-screen nametable text is matched: it fails if it contains any\n"
            "--fail TEXT, and passes if any --pass TEXT is a whole line (ignoring indentation).\n"
            "--fail-blank FRAME fails if fewer than 10 frames from FRAME on have more than one\n"
            "color, as when a game doesn't run (a glitch may flash).\n"
            "\n"
            "--input plays controller 1 from frame 0 as steps, each holding buttons for some\n"
            "frames, e.g. \"60 A6 54 TR10\": nothing for 60 frames, A for 6, nothing for 54,\n"
            "Start+Right for 10, then nothing. Buttons: A B S (Select) T (Start) U D L R; M opens\n"
            "the quick menu, which the buttons then drive; the game pauses meanwhile, and frames\n"
            "are counted on. Several --input continue one another.\n"
            "--wav writes the audio (48 kHz mono s16). --speed N runs N times faster, the audio at\n"
            "the same pitch, as fast-forwarding plays it.\n"
            "--show-every N draws only every Nth frame (0: none), as fast-forwarding does.\n"
            "\n"
            "--round-trip saves, resets and reloads after every frame, uncompressed. --state-hash\n"
            "prints the hash and size of the final state, to compare runs. --output-hash prints\n"
            "the video and audio hashes every 60 frames and at the end:\n"
            "\"HASH <frames> <video> <audio>\".\n"
            "--hash-every N hashes the video of every Nth frame only (0: none), to compare with\n"
            "--show-every N. --capture saves a frame (counted from 0, in increasing order) as a\n"
            "PPM image, --capture-colors as NES colors for tools/composite/ (in one order).\n"
            "--from-state starts from a saved state (frames are counted from there),\n"
            "--to-state saves the final state.\n"
            "--battery keeps the cart's battery RAM in a file, as a power cycle would: read at the\n"
            "start if it exists, and written at the end. It's an error without a ROM, or for a\n"
            "cart without a battery or a file of another size. Without the file, the RAM starts\n"
            "from the .sav beside the ROM if it has the RAM's size (as some ROMs come with it), else\n"
            "blank.\n"
            "--overclock adds LINES post-render lines per frame where only the CPU runs,\n"
            "--overclock-vblank LINES vblank lines (after the NMI), up to 262; the last one given\n"
            "counts.\n"
            "--no-sprite-limit draws up to 32 sprites per scanline instead of 8, against flicker.\n"
            "--no-nes20-db keeps the ROM's own header, without needing nes20.db in the current\n"
            "folder.\n"
            "\n"
            "Prints PASS, FAIL [code] or TIMEOUT, then the state hash, then the output text\n"
            "(always with -v).\n"
            "\n"
            "Without a ROM, starts in Home with the ROMs of ../roms, which --input drives: A starts\n"
            "the focused one, and the quick menu's Quit returns to Home. A run ending in Home prints\n"
            "HOME. --recent keeps the ROMs it opened in a file, as mite/recent.txt does for mite\n"
            "(none without).\n"
            "Exit code: 0 pass, 1 fail, 2 timeout, 3 error, 4 ROM refused (e.g. a PAL game or an\n"
            "unsupported mapper).\n",
            argv[0]);
        return help ? EXIT_SUCCESS : EXIT_ERROR;
    }
    if (use_nes20_db && !load_nes20_db(app.nes20_db)) {
        return EXIT_ERROR;
    }

    app.record_audio = wav_path != nullptr;
    app.speed = max(app.speed, (u32)1);
    app.stretch_input = TimeStretch::HALF * app.speed;
    srand(0);

    Menu menu;
    DataBuffer save_slots[SAVE_SLOTS];
    Home home;
    RomFolder roms;
    bool in_home = rom_path == nullptr;
    // Kept as recently opened if from Home. Returns EXIT_PASS, or the exit code after logging a failure.
    auto start_game = [&](const char* path, bool from_home) {
        IOResult read = read_rom(path, app.nes20_db, app.rom_data, app.fds_bios);
        if (from_home) {
            // in the list's memory, unused until the game or Home takes it again
            roms.update_recent(path, read == IO_OK, mem_pool());
        }
        if (read != IO_OK) {
            if (read == IO_NOT_FOUND) {
                MITE_LOGE("No ROM %s", path);
            }
            return EXIT_ERROR;
        }
        apply_settings(settings);
        app.flip_ab = settings.flip_ab;
        app.crop_overscan = settings.crop_overscan;
        auto initialized = emu_initialize();
        if (!initialized) {
            MITE_LOGE("Couldn't load ROM %s: %s", path, initialized.error());
            return EXIT_REFUSED;
        }
        IOResult battery_read = IO_NOT_FOUND;
        if (battery_path != nullptr && !from_home) {
            Span<byte> ram = emu_battery_ram();
            u32 size = 0;
            battery_read = ram.is_empty() ? IO_ERROR : read_file(battery_path, ram, size);
            if (read_failed(battery_read) || (battery_read == IO_OK && size != ram.size())) {
                MITE_LOGE("Couldn't use battery RAM %s: %u bytes in the file, %u in the cart", battery_path, (uint)size, (uint)ram.size());
                return EXIT_ERROR;
            }
        }
        if (battery_read == IO_NOT_FOUND) {
            load_rom_sav(path);
        }
        emu_hard_reset();
        menu.reset();
        for (DataBuffer& slot : save_slots) {
            slot.resize(0);
        }
        in_home = false;
        return EXIT_PASS;
    };
    // closing the game, if any
    auto show_home = [&] {
        if (!in_home) {
            emu_deinitialize();
        }
        in_home = true;
        select_home_palette();
        roms.show(home, mem_pool(), recent_path);
    };
    if (in_home) {
        show_home();
    } else if (int exit_code = start_game(rom_path, false); exit_code != EXIT_PASS) {
        return exit_code;
    }

    if (from_state_path != nullptr && !in_home) {
        DataBuffer state;
        if (IOResult read = read_file(from_state_path, state); read != IO_OK) {
            if (read == IO_NOT_FOUND) {
                MITE_LOGE("No state %s", from_state_path);
            }
            return EXIT_ERROR;
        }
        if (auto loaded = emu_load_state(state.span()); !loaded) {
            MITE_LOGE("Couldn't load state %s: %s", from_state_path, loaded.error());
            return EXIT_ERROR;
        }
    }

    // blargg protocol: signature DE B0 61 at $6001, status at $6000, text at $6004
    auto has_signature = [] {
        return mem_peek(0x6001) == 0xDE && mem_peek(0x6002) == 0xB0 && mem_peek(0x6003) == 0x61;
    };
    auto sram_text = [] {
        std::string text;
        for (u16 addr = 0x6004; addr < 0x8000; addr++) {
            char c = (char)mem_peek(addr);
            if (c == 0) {
                break;
            }
            text += c;
        }
        return text;
    };

    // Text in each nametable, assuming tile index = ASCII. Blank rows and duplicates (mirrors) are
    // dropped.
    auto screen_text = [] {
        auto same_tiles = [](u16 a, u16 b) {
            for (u16 i = 0; i < 0x3C0; i++) {
                if (ppu_nametable_peek(a + i) != ppu_nametable_peek(b + i)) {
                    return false;
                }
            }
            return true;
        };

        std::string text;
        for (u16 nt = 0; nt < 4; nt++) {
            u16 base = 0x2000 + nt * 0x400;
            bool duplicate = false;
            for (u16 prev = 0; prev < nt && !duplicate; prev++) {
                duplicate = same_tiles(base, 0x2000 + prev * 0x400);
            }
            if (duplicate) {
                continue;
            }
            for (u16 row = 0; row < 30; row++) {
                std::string line;
                for (u16 col = 0; col < 32; col++) {
                    u8 tile = ppu_nametable_peek(base + row * 32 + col);
                    line += (0x20 <= tile && tile < 0x7F) ? (char)tile : ' ';
                }
                line.erase(line.find_last_not_of(' ') + 1);
                if (!line.empty()) {
                    text += line;
                    text += '\n';
                }
            }
        }
        return text;
    };

    // Returns the first needle found, or nullptr.
    auto find_text = [](const std::string& text, const std::vector<const char*>& needles) -> const char* {
        for (auto needle : needles) {
            if (text.find(needle) != std::string::npos) {
                return needle;
            }
        }
        return nullptr;
    };
    // Matches a whole line, ignoring indentation (lines are already trimmed on the right).
    auto contains_line = [](const std::string& text, const std::vector<const char*>& needles) {
        for (auto needle : needles) {
            for (size_t pos = 0; (pos = text.find(needle, pos)) != std::string::npos; pos++) {
                size_t prev = (pos == 0) ? std::string::npos : text.find_last_not_of(' ', pos - 1);
                bool at_line_begin = prev == std::string::npos || text[prev] == '\n';
                size_t end = pos + strlen(needle);
                if (at_line_begin && (end == text.size() || text[end] == '\n')) {
                    return true;
                }
            }
        }
        return false;
    };

    auto save_state = [](DataBuffer& state) {
        if (auto saved = emu_save_state(state); !saved) {
            MITE_LOGE("Couldn't save state: %s", saved.error());
            exit(EXIT_ERROR);
        }
    };

    auto write_wav = [&] {
        struct WavHeader final
        {
            char riff[4];
            u32 riff_size;
            char wave[4];
            char fmt[4];
            u32 fmt_size;
            u16 format;
            u16 channels;
            u32 sample_rate;
            u32 byte_rate;
            u16 block_align;
            u16 bits_per_sample;
            char data[4];
            u32 data_size;
        };
        static_assert(sizeof(WavHeader) == 44);

        u32 data_size = (u32)(app.audio.size() * sizeof(s16));
        // mono s16 at the core's default rate
        WavHeader header = {{'R', 'I', 'F', 'F'}, 36 + data_size, {'W', 'A', 'V', 'E'}, {'f', 'm', 't', ' '}, 16, 1,
            1, 48000, 48000 * 2, 2, 16, {'d', 'a', 't', 'a'}, data_size};
        DataBuffer file;
        file.resize(sizeof(header) + data_size);
        memcpy(file.data(), &header, sizeof(header));
        memcpy(file.data() + sizeof(header), app.audio.data(), data_size);
        return write_file(wav_path, file.span());
    };

    u32 frames_run = 0;
    auto print_output_hash = [&] {
        printf("HASH %u %08X %08X\n", frames_run, app.hash.video, app.hash.audio);
    };

    auto report = [&](int exit_code, const char* status, const std::string& text) {
        if (app.hash_output && frames_run % OutputHash::CHECKPOINT_FRAMES != 0) {
            print_output_hash();
        }
        if (wav_path != nullptr) {
            if (write_wav() != IO_OK) {
                exit_code = EXIT_ERROR;
            }
        }
        if (in_home) {
            printf("%s\n", status);
            return exit_code;
        }
        if (battery_path != nullptr && write_file(battery_path, emu_battery_ram()) != IO_OK) {
            exit_code = EXIT_ERROR;
        }
        if (to_state_path != nullptr) {
            DataBuffer state;
            save_state(state);
            if (write_file(to_state_path, state.span()) != IO_OK) {
                exit_code = EXIT_ERROR;
            }
        }
        printf("%s\n", status);
        if (state_hash) {
            DataBuffer state;
            save_state(state);
            printf("STATE %08X (%zu bytes)\n", (uint)fnv1a(state.span()), state.size());
        }
        if (verbose || exit_code != EXIT_PASS) {
            for (size_t begin = 0; begin < text.size();) {
                size_t end = text.find('\n', begin);
                end = (end == std::string::npos) ? text.size() : end;
                printf("  | %.*s\n", (int)(end - begin), text.data() + begin);
                begin = end + 1;
            }
        }
        emu_deinitialize();
        return exit_code;
    };

    u8 reset_delay = 0;
    bool reset_pressed = false;
    size_t next_input_step = 0;
    u32 input_step_end = 0;
    size_t next_capture = 0;
    u8 speed = 1; // as the menu shows it
    u16 input = 0;
    u32 content_frames = 0; // from blank_from on
    auto is_blank = [] {
        u32 first = nes_color(app.screen.line_colors(0).emphasis, app.screen.line_colors(0).colors[app.screen.line(0).pixel(0)]);
        for (u8 y = 0; y < 240; y++) {
            const ScanlineColors& colors = app.screen.line_colors(y);
            for (u32 x = 0; x < 256; x++) {
                if (nes_color(colors.emphasis, colors.colors[app.screen.line(y).pixel(x)]) != first) {
                    return false;
                }
            }
        }
        return true;
    };
    for (u32 frame = 0; frame < max_frames; frame++) {
        u16 previous_input = input;
        if (frame == input_step_end) {
            InputStep step = next_input_step < input_steps.size() ? input_steps[next_input_step++] : InputStep{};
            input = step.buttons;
            input_step_end += step.frames;
        }
        app.controller1_state = (u8)input;
        if ((input & ~previous_input & INPUT_MENU) != 0 && !menu.is_open() && !in_home) {
            u32 used_slots = 0;
            for (u32 slot = 0; slot < SAVE_SLOTS; slot++) {
                if (save_slots[slot].size() != 0) {
                    used_slots |= 1u << slot;
                }
            }
            // the slots don't outlive the game, so the menu knows the newest: its last used
            menu.open(true, used_slots, 0, speed, MAX_SPEED, emu_disk_side_count(), emu_disk_side(), settings);
        }
        app.show_frame = (show_every != 0 && frame % show_every == 0) || blank_from <= frame;
        app.hash_frame = hash_every != 0 && frame % hash_every == 0;
        app.capture_frame = next_capture < captures.size() && captures[next_capture].frame == frame;
        app.show_frame |= app.capture_frame;
        HomeAction home_action = in_home ? home.update(app.controller1_state, settings) : HOME_NONE;
        MenuAction action = menu.is_open() ? menu.update(app.controller1_state, settings) : MENU_NONE;
        if (in_home && app.capture_frame) {
            app.screen.draw_home(home, settings);
            app.screen.decode(captured_pixels[0], overlay, CROP_OFF);
        }
        if (home_action == HOME_START_ROM) {
            char path[RomFolder::ENTRY_PATH_SIZE];
            if (roms.entry_path(home.entry(), path) == nullptr) {
                MITE_LOGE("ROM path too long");
                return EXIT_ERROR;
            }
            if (int exit_code = start_game(path, true); exit_code != EXIT_PASS) {
                return exit_code;
            }
        } else if (home_action == HOME_OPEN_FOLDER || home_action == HOME_PARENT_FOLDER || home_action == HOME_LOAD_ENTRIES) {
            roms.browse(home, home_action);
        } else if (action == MENU_SETTINGS_CHANGED) {
            apply_settings(settings);
            app.flip_ab = settings.flip_ab;
            app.crop_overscan = settings.crop_overscan;
        } else if (action == MENU_SPEED_CHANGED) {
            speed = menu.speed();
        } else if (action == MENU_SAVE_STATE) {
            save_state(save_slots[menu.slot()]);
            menu.slot_done(nullptr);
        } else if (action == MENU_LOAD_STATE) {
            if (auto loaded = emu_load_state(save_slots[menu.slot()].span()); !loaded) {
                MITE_LOGE("Couldn't load state: %s", loaded.error());
                return EXIT_ERROR;
            }
            menu.slot_done(nullptr);
        } else if (action == MENU_INSERT_DISK) {
            emu_insert_disk(menu.disk_side());
        } else if (action == MENU_RESET) {
            emu_soft_reset();
        } else if (action == MENU_QUIT) {
            show_home();
        }
        if (in_home || home_action == HOME_START_ROM) {
            // Home's frame
        } else if (!menu.is_open()) {
            emu_run_frame();
            content_frames += blank_from <= frame && !is_blank();
        } else if (app.capture_frame) {
            // paused: the last frame shown again, under the menu
            app.screen.decode(captured_pixels[0], overlay, app.crop_overscan);
        }
        frames_run = frame + 1;
        if (app.capture_frame) {
            const Capture& capture = captures[next_capture++];
            if ((capture.colors ? write_capture_colors(capture.path) : write_capture(capture.path)) != IO_OK) {
                return EXIT_ERROR;
            }
        }
        if (app.hash_output && frames_run % OutputHash::CHECKPOINT_FRAMES == 0) {
            print_output_hash();
        }
        if (in_home) {
            continue;
        }

        if (round_trip) {
            state_codec_raw = true;
            // reset first, so that state missing from the save can't survive the load
            DataBuffer state;
            save_state(state);
            emu_hard_reset();
            if (auto loaded = emu_load_state(state.span()); !loaded) {
                MITE_LOGE("Couldn't load state: %s", loaded.error());
                return EXIT_ERROR;
            }
            state_codec_raw = false;
        }

        if (!has_signature()) {
            continue;
        }
        u8 status = mem_peek(0x6000);
        if (status == 0x80) {
            reset_pressed = false;
            continue;
        }
        if (status == 0x81) {
            // Press reset after at least 100 ms. The status stays $81 until the test reinitializes.
            if (!reset_pressed && ++reset_delay == 6) {
                reset_delay = 0;
                reset_pressed = true;
                emu_soft_reset();
            }
            continue;
        }
        char buf[16];
        snprintf(buf, sizeof(buf), "FAIL %u", status);
        return status == 0 ? report(EXIT_PASS, "PASS", sram_text()) : report(EXIT_FAIL, buf, sram_text());
    }

    if (in_home) {
        return report(EXIT_PASS, "HOME", "");
    }
    char timeout[32];
    snprintf(timeout, sizeof(timeout), "TIMEOUT (PC=$%04X)", cpu_registers().pc);
    if (has_signature()) {
        return report(EXIT_TIMEOUT, timeout, sram_text());
    }
    auto text = screen_text();
    if (blank_from < frames_run && content_frames < 10) {
        return report(EXIT_FAIL, "FAIL blank screen", text);
    }
    if (auto fail_text = find_text(text, fail_texts)) {
        std::string status = std::string("FAIL ") + fail_text;
        return report(EXIT_FAIL, status.c_str(), text);
    }
    if (contains_line(text, pass_texts)) {
        return report(EXIT_PASS, "PASS", text);
    }
    return report(EXIT_TIMEOUT, timeout, text);
}
