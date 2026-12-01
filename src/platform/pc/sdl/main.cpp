#include <base/data_buffer.hpp>
#include <base/log.hpp>
#include <base/min_max.hpp>
#include <emu/emu.hpp>
#include <emu/frontend_emu.hpp>
#include <emu/memory.hpp>
#include <emu/palette.hpp>
#include <platform/common/frontend.hpp>
#include <platform/common/input/gamepad_input.hpp>
#include <platform/common/storage/data_files.hpp>
#include <platform/common/storage/io.hpp>
#include <platform/common/storage/nes20_db.hpp>
#include <platform/common/storage/rom_folder.hpp>
#include <platform/pc/input/input_script.hpp>
#include <platform/pc/sdl/audio.hpp>
#include <platform/pc/sdl/crt_decoder.hpp>
#include <platform/pc/sdl/crt_tube.hpp>
#include <platform/pc/storage/rom_file.hpp>
#include <platform/pc/video/frame_buffer.hpp>
#include <ui/home.hpp>
#include <ui/menu.hpp>
#include <ui/overlay.hpp>
#include <ui/settings.hpp>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace mite {

static constexpr int MAX_WINDOW_SCALE = 9;
// The CRT picture needs room for its lines: from here on (a 1080p screen's height), and sharp below
static constexpr int CRT_MIN_HEIGHT = 1080;
static constexpr u32 CRT_POINTS = CrtDecoder::POINTS * CrtDecoder::LINES;
static_assert(std::size(crt::TVS) == CRT_MODES * 2); // each type, with both colors
// Ctrl+Shift+R's recordings, for scripts/test_identical.py: how long they last at most
static constexpr u32 RECORDING_FRAMES = 2400;

// Controller 1 from a power cycle: Ctrl+Shift+R records it, Ctrl+Shift+P plays the game's input back
enum ScriptMode : u8
{
    SCRIPT_OFF,
    SCRIPT_RECORDING,
    SCRIPT_PLAYING
};

class FpsLogger final
{
public:
    FpsLogger() = default;

    void update()
    {
        fps_counter_++;

        if (next_log_ns_ <= SDL_GetTicksNS()) {
            MITE_LOGI("FPS: %zu, frame %u", fps_counter_, emu_frame_count());
            next_log_ns_ += SDL_NS_PER_SECOND;
            fps_counter_ = 0;
        }
    }

private:
    u64 next_log_ns_ = SDL_NS_PER_SECOND;
    size_t fps_counter_ = 0;
};

struct App final
{
    FrameBuffer screen;
    alignas(32) u32 pixels[256 * 240]; // ARGB, of the screen
    SDL_Window* window;
    SDL_Renderer* renderer;
    SDL_Texture* texture;
    const bool* key_state;
    std::string rom_path;
    DataBuffer rom_data;
    DataBuffer fds_bios; // for an FDS game
    DataBuffer nes20_db;
    FpsLogger fps_logger;
    u8 keyboard_state; // controller 1's buttons from the keyboard
    SDL_Gamepad* gamepads[2]; // for controller 1 (along with the keyboard) and 2
    GamepadState gamepad_states[2]; // all 0 without a gamepad
    u8 stick_buttons[2]; // see gamepad_controller_buttons()
    bool light_gun; // on port 2, in place of controller 2
    bool light_gun_trigger;
    int light_gun_x; // the frame's pixel under the pointer, or -1 off the picture
    int light_gun_y;
    SDL_Cursor* crosshair; // shown while the light gun is plugged in
    u32 frame; // emulated, for the gamepad's turbo buttons and Start shortcuts
    bool uncapped;
    double speed; // see step_speed()
    double frame_speed; // latched with the next frame's audio rate (Space forces 4x)
    bool muted;
    int window_scale; // of the native size, 1 to MAX_WINDOW_SCALE (Ctrl+1-9)
    bool skipping_frame;
    bool did_update;
    bool screenshot; // asked for, saved at the next present
    CrtDecoder crt_decoder;
    CrtTube crt_tube;
    alignas(32) u32 crt_points[CrtTube::MAX_FRAMES][CRT_POINTS]; // of the frame's phases
    u32 crt_phases; // decoded into crt_points
    bool crt_decoded; // into crt_points, and not yet shown
    bool crt_available; // the renderer takes the tube's shaders
    u64 crt_decoded_ns; // when a frame was last decoded
    CrtMode crt_mode_set; // what the decoder and tube were set up for, CRT_MODES at first
    bool crt_red_push_set;
    int shown_width; // of the window, at the last present
    int shown_height;
    ScriptMode script;
    std::vector<InputStep> script_steps; // recorded, or played
    u32 recorded_frames;
    size_t played_step;
    u32 played_frames; // of the step
    u16 played_buttons; // this frame
};

static App app;

// The menus, Home and the saves
struct SdlFrontend final : Frontend
{
    const char* load_entry(u32 index) override;
};

static SdlFrontend frontend;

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

// Each controller from its gamepad (see gamepad_controller_buttons()), and controller 1 also from
// the keyboard, with the Start shortcuts. A playback replaces them.
u16 frontend_get_controller_states()
{
    if (app.script == SCRIPT_PLAYING) {
        return app.played_buttons;
    }
    auto gamepad = [](u32 slot) {
        return gamepad_controller_buttons(app.gamepad_states[slot], app.frame, app.stick_buttons[slot]);
    };
    u16 states = (u16)(frontend.shortcuts.filter(app.keyboard_state | gamepad(0), app.frame) | gamepad(1) << 8);
    return frontend.settings.flip_ab ? flip_ab(states) : states;
}

// The light gun sees the pixel under the pointer as a CRT shows it: lit from when the beam draws it
// until the gun's sensor lets go, about 1 ms later. Uncapped mode hides frames, so the gun is put
// down then.
LightGunState frontend_get_light_gun_state()
{
    static constexpr int LIGHT_LINES = 16;

    if (app.uncapped || app.skipping_frame) {
        return {};
    }
    const int x = app.light_gun_x, y = app.light_gun_y, line = emu_scanline();
    bool light = x >= 0 && y < line && line - y <= LIGHT_LINES &&
        light_gun_sees(app.screen.line_colors((u8)y).colors[app.screen.line((u8)y).pixel((u32)x)]);
    return {.light = light, .trigger = app.light_gun_trigger};
}

void frontend_set_colors(const ScanlineColors& colors)
{
    app.screen.set_colors(colors);
}

Scanline* frontend_get_scanline(u8 y)
{
    return app.skipping_frame ? nullptr : &app.screen.begin_scanline(y);
}

// The window's size in pixels of the screen
static void output_size(int& width, int& height)
{
    if (!SDL_GetRenderOutputSize(app.renderer, &width, &height)) {
        width = height = 0;
    }
}

static bool fullscreen()
{
    return (SDL_GetWindowFlags(app.window) & SDL_WINDOW_FULLSCREEN) != 0;
}

// Whether the picture shows as a CRT, or sharp, at this size
static bool crt_shown()
{
    // how tall the picture wants to be, in pixels of the screen
    auto picture_height = [] {
        int width, height;
        output_size(width, height);
        return fullscreen() ? height : (int)std::lround(240.0f * (float)app.window_scale * SDL_GetWindowPixelDensity(app.window));
    };
    return app.crt_available && picture_height() >= CRT_MIN_HEIGHT;
}

// As a TV shows it, or as the scaling mode has it
static float pixel_aspect()
{
    return crt_shown() || frontend.settings.scaling == SCALING_WIDE ? 8.0f / 7 : 1;
}

// Where the picture goes in the window, as large as fits, in the middle
static SDL_FRect picture_rect()
{
    int width, height;
    output_size(width, height);
    float full_width = 256 * pixel_aspect();
    float scale = min((float)width / full_width, height / 240.0f);
    float w = std::round(full_width * scale), h = std::round(240 * scale);
    return {std::floor(((float)width - w) / 2), std::floor(((float)height - h) / 2), w, h};
}

// The frame's pixel at a point of the window, if it falls on the picture
static bool frame_pixel(float window_x, float window_y, int& x, int& y)
{
    float px, py;
    SDL_RenderCoordinatesFromWindow(app.renderer, window_x, window_y, &px, &py);
    SDL_FRect where = picture_rect();
    x = (int)std::floor((px - where.x) * 256 / where.w);
    y = (int)std::floor((py - where.y) * 240 / where.h);
    return x >= 0 && x < 256 && y >= 0 && y < 240;
}

// Decodes the frame for the tube, unless the display can't show it. Frames come as fast as the speed
// has them, so this alone keeps fast-forwarding off the GPU's back.
static void update_crt(CropMode crop)
{
    if (frontend.settings.crt != app.crt_mode_set || frontend.settings.crt_red_push != app.crt_red_push_set) {
        app.crt_mode_set = frontend.settings.crt;
        app.crt_red_push_set = frontend.settings.crt_red_push;
        const crt::Tv& tv = crt::TVS[frontend.settings.crt * 2 + (frontend.settings.crt_red_push ? 1 : 0)];
        app.crt_decoder.set_tv(tv);
        app.crt_tube.set_tv(tv);
    }
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(app.window));
    const float rate = mode != nullptr && mode->refresh_rate > 0 ? mode->refresh_rate : 60;
    const u64 now = SDL_GetTicksNS();
    if ((float)(now - app.crt_decoded_ns) < 0.9e9f / rate) {
        return;
    }
    app.crt_decoded_ns = now;
    // A NES alternates two phases, or three where odd frames don't skip a dot, which the eye averages:
    // shown one at a time, they read as a shimmer on a screen, and flicker where a display doesn't show
    // each frame the same number of times
    app.crt_phases = frontend.odd_frames_skip_dot() ? 2 : 3;
    for (u32 phase = 0; phase < app.crt_phases; phase++) {
        app.crt_decoder.decode(app.screen, overlay, phase, crop, app.crt_points[phase]);
    }
    app.crt_decoded = true;
}

// the screen with the overlay (Home uncropped)
static void update_texture()
{
    const CropMode crop = frontend.in_home ? CROP_OFF : frontend.settings.crop_overscan;
    if (crt_shown()) {
        update_crt(crop);
        return;
    }
    app.screen.decode(app.pixels, overlay, crop);
    if (!SDL_UpdateTexture(app.texture, nullptr, app.pixels, 256 * sizeof(u32))) {
        MITE_LOGF("SDL_UpdateTexture failed: %s", SDL_GetError());
        abort();
    }
}

void frontend_end_frame()
{
#ifndef NDEBUG
    static constexpr u32 UNCAPPED_PRESENT_INTERVAL = 99;
#else
    static constexpr u32 UNCAPPED_PRESENT_INTERVAL = 299;
#endif

    app.fps_logger.update();
    // latched here, where the next frame's audio rate is set
    app.frame_speed = app.key_state[SDL_SCANCODE_SPACE] ? 4 : app.speed;
    sdl_audio_set_gain(volume_gain(frontend.settings.volume()));
    sdl_audio_drain(app.frame_speed, !app.uncapped && !app.muted);

    bool skip = app.skipping_frame;
    app.skipping_frame = app.uncapped && ((emu_frame_count() % UNCAPPED_PRESENT_INTERVAL) != 0);
    if (skip) {
        return;
    }

    update_texture();
    app.did_update = true;
}

// Power cycles the game as scripts/test_identical.py starts it, for a script.
static void start_script(ScriptMode mode)
{
    frontend.battery = {}; // so that its RAM isn't written over the save file
    load_rom_sav(app.rom_path.c_str());
    emu_hard_reset();
    app.script = mode;
}

static void start_recording()
{
    start_script(SCRIPT_RECORDING);
    app.script_steps.clear();
    app.recorded_frames = 0;
}

// Runs scripts/triage.py input on the game, with an option (or none), which keeps its input: gives it the
// input text, and returns false if it fails, else its output
static bool run_triage(const char* option, const std::string& input, std::string& output)
{
    const char* args[] = {MITE_TRIAGE_SCRIPT, "input", app.rom_path.c_str(), option, nullptr};
    SDL_Process* process = SDL_CreateProcess(args, true);
    if (process == nullptr) {
        MITE_LOGE("Couldn't run %s: %s", MITE_TRIAGE_SCRIPT, SDL_GetError());
        return false;
    }
    SDL_IOStream* process_input = SDL_GetProcessInput(process);
    bool written = SDL_WriteIO(process_input, input.data(), input.size()) == input.size();
    SDL_CloseIO(process_input);
    size_t size = 0;
    int exit_code = -1;
    char* data = static_cast<char*>(SDL_ReadProcess(process, &size, &exit_code));
    if (data != nullptr) {
        output.assign(data, size);
        SDL_free(data);
    }
    SDL_DestroyProcess(process);
    return written && data != nullptr && exit_code == 0;
}

static void save_recording()
{
    app.script = SCRIPT_OFF;
    std::string output;
    if (!run_triage("--set", format_input_script(app.script_steps), output)) {
        frontend.menu.toast("COULDN'T SAVE INPUTS");
    }
}

// Plays back the game's input. Its M (the quick menu) only works in mite_headless.
static void start_playback()
{
    std::string line;
    bool read = run_triage(nullptr, "", line) && line.ends_with('\n');
    if (read) {
        line.pop_back();
    }
    std::vector<InputStep> steps;
    if (!read || !parse_input_script(line.c_str(), steps) || std::ranges::any_of(steps, [](const InputStep& step) { return step.buttons > 0xFF; })) {
        frontend.menu.toast("COULDN'T PLAY INPUTS");
        return;
    }
    start_script(SCRIPT_PLAYING);
    app.script_steps = std::move(steps);
    app.played_step = 0;
    app.played_frames = 0;
}

// Adds a frame of controller 1 (from frontend_get_controller_states()) to the recording, or stops it on
// other controllers, which the test can't replay.
static void record_frame(u16 states)
{
    if ((states >> 8) != 0) {
        app.script = SCRIPT_OFF;
        frontend.menu.toast("RECORDING STOPPED");
        return;
    }
    if (!app.script_steps.empty() && app.script_steps.back().buttons == states) {
        app.script_steps.back().frames++;
    } else {
        app.script_steps.push_back({states, 1});
    }
    if (++app.recorded_frames == RECORDING_FRAMES) {
        save_recording();
    }
}

// Takes the buttons of the playback's next frame, or ends it after the last step.
static void play_frame()
{
    const std::vector<InputStep>& steps = app.script_steps;
    if (app.played_step < steps.size() && app.played_frames == steps[app.played_step].frames) {
        app.played_step++;
        app.played_frames = 0;
    }
    if (app.played_step == steps.size()) {
        app.script = SCRIPT_OFF;
        return;
    }
    app.played_buttons = steps[app.played_step].buttons;
    app.played_frames++;
}

// The window fits the picture at a whole scale, as wide as it's shown
static int window_width()
{
    return (int)std::round(256 * pixel_aspect() * (float)app.window_scale);
}

static int window_height()
{
    return 240 * app.window_scale;
}

// The scale asked for, or the largest that fits the screen, leaving fullscreen
static void set_window_scale(int scale)
{
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(app.window), &usable)) {
        int top = 0;
        SDL_GetWindowBordersSize(app.window, &top, nullptr, nullptr, nullptr);
        scale = max(min(scale, (usable.h - top) / 240), 1);
    }
    app.window_scale = scale;
    SDL_SetWindowFullscreen(app.window, false);
}

// From 0.5x to 1x, then by 1x up to 4x
static void step_speed(bool faster)
{
    if (faster) {
        app.speed = app.speed < 1 ? 1 : min(app.speed + 1, 4.0);
    } else {
        app.speed = app.speed > 1 ? app.speed - 1 : 0.5;
    }
    MITE_LOGI("Speed: %gx", app.speed);
}

// Loads a ROM file for Frontend::start_game(), kept as recently opened if given its path from the
// storage's root (recent_path, else nullptr). Returns nullptr, or why it failed.
static const char* load_rom(const char* path, const char* recent_path)
{
    IOResult read = read_rom(path, app.nes20_db, app.rom_data, app.fds_bios);
    if (recent_path != nullptr) {
        // in the list's memory, unused until the game or Home takes it again
        frontend.folder.update_recent(recent_path, read == IO_OK, mem_pool());
    }
    if (read != IO_OK) {
        if (read == IO_NOT_FOUND) {
            MITE_LOGE("No ROM %s", path);
        }
        return "COULDN'T READ ROM";
    }
    frontend.rom_id = rom_id(app.rom_data.span());
    app.rom_path = path;
    app.script = SCRIPT_OFF;
    import_rom_sav(frontend.rom_id, app.rom_data.span(), path, mem_pool());
    return nullptr;
}

const char* SdlFrontend::load_entry(u32 index)
{
    char path[RomFolder::ENTRY_PATH_SIZE];
    return folder.entry_path(index, path) != nullptr ? load_rom(path, path) : "PATH TOO LONG";
}

// Starts a ROM file, kept as recently opened as load_rom() does. Returns nullptr, or why it failed
// (also logged).
static const char* start_file(const char* path, const char* recent_path)
{
    const char* error = load_rom(path, recent_path);
    return error != nullptr ? error : frontend.start_game();
}

static bool initialize(int argc, char** argv)
{
    auto sdl_failure = [](const char* function) {
        MITE_LOGE("%s failed: %s", function, SDL_GetError());
        return false;
    };

    frontend.storage = true;
    frontend.load_settings();
    auto lines = [](const char* arg) {
        return (u16)clamp(atoi(arg), 0, (int)MAX_OVERCLOCK_LINES);
    };
    const char* rom_path = nullptr;
    bool usage = false, help = false, start_fullscreen = false;
    app.window_scale = 2;
    for (int i = 1; i < argc && !usage; i++) {
        if (rom_path == nullptr && argv[i][0] != '-') {
            rom_path = argv[i];
        } else if (!strcmp(argv[i], "--overclock") && i + 1 < argc) {
            frontend.settings.overclock_lines = lines(argv[++i]);
            frontend.settings.overclock_in_vblank = false;
        } else if (!strcmp(argv[i], "--overclock-vblank") && i + 1 < argc) {
            frontend.settings.overclock_lines = lines(argv[++i]);
            frontend.settings.overclock_in_vblank = true;
        } else if (!strcmp(argv[i], "--no-sprite-limit")) {
            frontend.settings.sprite_limit = false;
        } else if (!strcmp(argv[i], "--scale") && i + 1 < argc) {
            app.window_scale = clamp(atoi(argv[++i]), 1, MAX_WINDOW_SCALE);
        } else if (!strcmp(argv[i], "--fullscreen")) {
            start_fullscreen = true;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage = help = true;
        } else {
            usage = true;
        }
    }
    if (usage) {
        fprintf(stderr,
            "Usage: %s [rom.nes] [--overclock LINES] [--overclock-vblank LINES] [--no-sprite-limit]\n"
            "          [--scale N] [--fullscreen]\n"
            "\n"
            "Without a ROM, shows Home with the ROMs of ../roms, and keeps those it opened in\n"
            "mite/recent.txt.\n"
            "\n"
            "--overclock adds LINES post-render lines per frame where only the CPU runs, e.g. 132\n"
            "for 50%% more CPU time (less slowdown), up to 262. --overclock-vblank adds them in\n"
            "vblank, after the NMI, for games that break with the former (the last one given\n"
            "counts). --no-sprite-limit draws up to 32 sprites per scanline instead of 8, against\n"
            "flicker. These override the settings saved in mite/settings.cfg (in the current\n"
            "folder). --scale sets the window's size, 1 to 9, and --fullscreen fills the screen.\n"
            "Pictures 1080 pixels tall and up show as a CRT TV.\n"
            "\n"
            "Keyboard:\n"
            "  W/A/S/D     D-pad\n"
            "  Keypad 5/4  A/B\n"
            "  X / Z       Start / Select\n"
            "  Esc         Quick menu\n"
            "  Ctrl+1-9    Window size, 1x to 9x, as far as it fits\n"
            "  F11         Toggle fullscreen\n"
            "  Tab         Toggle uncapped frame rate\n"
            "  Keypad +/-  Speed up / down (0.5x to 4x)\n"
            "  Space       Hold for 4x speed\n"
            "  M           Toggle mute\n"
            "  F2 / F4     Save / load state\n"
            "  R / Shift+R Reset / power cycle\n"
            "  F12         Screenshot, in screenshots/\n"
            "\n"
            "Gamepads (controllers 1 and 2 as connected, the shortcuts on 1):\n"
            "  D-pad, left stick     D-pad\n"
            "  Right / bottom face   A / B\n"
            "  Top / left face       Turbo A / B\n"
            "  Select + Start        Quick menu\n"
            "  Start + Down / Up     Save / load state\n"
            "  Start + Right / Left  Speed up / down\n",
            argv[0]);
        if (help) {
            exit(EXIT_SUCCESS);
        }
        return false;
    }
    if (!load_nes20_db(app.nes20_db)) {
        return false;
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return sdl_failure("SDL_Init");
    }
    app.key_state = SDL_GetKeyboardState(nullptr);
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        MITE_LOGW("Gamepads disabled: %s", SDL_GetError());
    }

    sdl_audio_open();

    app.window = SDL_CreateWindow("NESmite", 256 * app.window_scale, window_height(), SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (app.window == nullptr) {
        return sdl_failure("SDL_CreateWindow");
    }
    // The GPU renderer takes the CRT's shaders, in the format of the only ones built so far. Without one,
    // the picture stays sharp.
    SDL_PropertiesID renderer_properties = SDL_CreateProperties();
    SDL_SetPointerProperty(renderer_properties, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, app.window);
    SDL_SetStringProperty(renderer_properties, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
    SDL_SetBooleanProperty(renderer_properties, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN, true);
    app.renderer = SDL_CreateRendererWithProperties(renderer_properties);
    SDL_DestroyProperties(renderer_properties);
    if (app.renderer == nullptr) {
        MITE_LOGW("No CRT picture: %s", SDL_GetError());
        app.renderer = SDL_CreateRenderer(app.window, nullptr);
    }
    if (app.renderer == nullptr) {
        return sdl_failure("SDL_CreateRenderer");
    }
    app.crt_available = app.crt_tube.create(app.renderer);
    app.crt_mode_set = CRT_MODES;
    // run() paces presents, so the display (VRR) follows the emulator.
    if (!SDL_SetRenderVSync(app.renderer, SDL_RENDERER_VSYNC_DISABLED)) {
        return sdl_failure("SDL_SetRenderVSync");
    }
    app.crosshair = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
    app.texture = SDL_CreateTexture(app.renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, 256, 240);
    if (app.texture == nullptr) {
        return sdl_failure("SDL_CreateTexture");
    }
    // sharp, with the pixels mixed over each edge at Wide's fractional width
    if (!SDL_SetTextureScaleMode(app.texture, SDL_SCALEMODE_PIXELART)) {
        return sdl_failure("SDL_SetTextureScaleMode");
    }
    set_window_scale(app.window_scale);
    SDL_SetWindowFullscreen(app.window, start_fullscreen);

    app.speed = 1;
    app.frame_speed = 1;
    srand(0);
    frontend.home_memory = mem_pool();
    if (rom_path == nullptr) {
        frontend.show_home();
        return true;
    }
    return start_file(rom_path, nullptr) == nullptr;
}

static void deinitialize()
{
    if (!frontend.in_home) {
        frontend.battery.save();
        emu_deinitialize();
    }
    for (SDL_Gamepad* gamepad : app.gamepads) {
        if (gamepad != nullptr) {
            SDL_CloseGamepad(gamepad);
        }
    }
    if (app.crosshair != nullptr) {
        SDL_DestroyCursor(app.crosshair);
    }
    sdl_audio_close();
    if (app.texture != nullptr) {
        SDL_DestroyTexture(app.texture);
    }
    app.crt_tube.destroy();
    if (app.renderer != nullptr) {
        SDL_DestroyRenderer(app.renderer);
    }
    if (app.window != nullptr) {
        SDL_DestroyWindow(app.window);
    }
    SDL_Quit();
}

// Paces frames to the NTSC frame rate (~60.0988 Hz). Input is read shortly before each frame is
// due, leaving just enough time to emulate it.
static void run()
{
    // 89341.5 PPU dots per frame, 4 master clocks per dot, 236.25 / 11 MHz master clock.
    static constexpr u64 FRAME_NS = 16'639'263;
    static constexpr u64 INPUT_LEAD_NS = 3'000'000;

    auto sleep_until = [](u64 time_ns) {
        // Signed difference: a target that wrapped below zero counts as past.
        auto remaining = s64(time_ns - SDL_GetTicksNS());
        if (remaining > 0) {
            SDL_DelayPrecise(remaining);
        }
    };

    // Each gamepad takes the lowest free slot, which is its controller, until removed.
    auto update_gamepads = [](const SDL_Event& event) {
        SDL_JoystickID removed = event.type == SDL_EVENT_GAMEPAD_REMOVED ? event.gdevice.which : 0;
        for (u32 slot = 0; slot < std::size(app.gamepads); slot++) {
            if (app.gamepads[slot] != nullptr && SDL_GetGamepadID(app.gamepads[slot]) == removed) {
                MITE_LOGI("Gamepad %u disconnected", slot + 1);
                SDL_CloseGamepad(app.gamepads[slot]);
                app.gamepads[slot] = nullptr;
            }
        }
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; i < count; i++) {
            SDL_Gamepad** free = std::find(std::begin(app.gamepads), std::end(app.gamepads), nullptr);
            if (free != std::end(app.gamepads) && ids[i] != removed && SDL_GetGamepadFromID(ids[i]) == nullptr) {
                *free = SDL_OpenGamepad(ids[i]);
                if (*free != nullptr) {
                    MITE_LOGI("Gamepad %u connected: %s", (u32)(free - app.gamepads) + 1, SDL_GetGamepadName(*free));
                }
            }
        }
        SDL_free(ids);
    };

    // Port 2 takes the light gun on a left click on the picture, and controller 2 back on a right
    // click or any input from its gamepad.
    auto plug_light_gun = [](bool light_gun) {
        if (light_gun != app.light_gun) {
            app.light_gun = light_gun;
            emu_set_light_gun_connected(light_gun);
            SDL_SetCursor(light_gun ? app.crosshair : SDL_GetDefaultCursor());
            MITE_LOGI("Port 2: %s", light_gun ? "light gun" : "controller 2");
        }
    };

    // By position, as on the board (see GamepadState)
    auto read_gamepad = [](u32 slot) -> GamepadState {
        static constexpr struct
        {
            SDL_GamepadButton button;
            u32 mask;
        } buttons[] = {
            {SDL_GAMEPAD_BUTTON_EAST, GAMEPAD_EAST},
            {SDL_GAMEPAD_BUTTON_SOUTH, GAMEPAD_SOUTH},
            {SDL_GAMEPAD_BUTTON_BACK, GAMEPAD_SELECT},
            {SDL_GAMEPAD_BUTTON_START, GAMEPAD_START},
            {SDL_GAMEPAD_BUTTON_DPAD_UP, GAMEPAD_UP},
            {SDL_GAMEPAD_BUTTON_DPAD_DOWN, GAMEPAD_DOWN},
            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, GAMEPAD_LEFT},
            {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, GAMEPAD_RIGHT},
            {SDL_GAMEPAD_BUTTON_NORTH, GAMEPAD_NORTH},
            {SDL_GAMEPAD_BUTTON_WEST, GAMEPAD_WEST},
            {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_L1},
            {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, GAMEPAD_R1},
            {SDL_GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_L3},
            {SDL_GAMEPAD_BUTTON_RIGHT_STICK, GAMEPAD_R3},
            {SDL_GAMEPAD_BUTTON_GUIDE, GAMEPAD_HOME},
            {SDL_GAMEPAD_BUTTON_TOUCHPAD, GAMEPAD_TOUCH},
        };

        GamepadState state = {};
        SDL_Gamepad* gamepad = app.gamepads[slot];
        if (gamepad == nullptr) {
            return state;
        }
        for (auto [button, mask] : buttons) {
            state.buttons |= SDL_GetGamepadButton(gamepad, button) ? mask : 0;
        }
        // the triggers from 0 to 32767, the sticks from -32768 to 32767
        auto axis = [gamepad](SDL_GamepadAxis axis) {
            return (s32)SDL_GetGamepadAxis(gamepad, axis);
        };
        u32 held = app.gamepad_states[slot].buttons;
        state.buttons |= gamepad_past(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >> 7, held, GAMEPAD_L2) |
            gamepad_past(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >> 7, held, GAMEPAD_R2);
        state.left_x = (s8)(axis(SDL_GAMEPAD_AXIS_LEFTX) >> 8);
        state.left_y = (s8)(axis(SDL_GAMEPAD_AXIS_LEFTY) >> 8);
        state.right_x = (s8)(axis(SDL_GAMEPAD_AXIS_RIGHTX) >> 8);
        state.right_y = (s8)(axis(SDL_GAMEPAD_AXIS_RIGHTY) >> 8);
        return state;
    };

    // Refreshes the state of the keyboard, the gamepads and the light gun.
    auto read_input = [&] {
        static constexpr SDL_Scancode KEY_MAP[] = {
            SDL_SCANCODE_KP_5, // A
            SDL_SCANCODE_KP_4, // B
            SDL_SCANCODE_Z, // Select
            SDL_SCANCODE_X, // Start
            SDL_SCANCODE_W, // Dpad Up
            SDL_SCANCODE_S, // Dpad Down
            SDL_SCANCODE_A, // Dpad Left
            SDL_SCANCODE_D, // Dpad Right
        };

        u8 state = 0;
        for (u8 i = 8; i--;) {
            state = (state << 1) | app.key_state[KEY_MAP[i]];
        }
        app.keyboard_state = state;
        for (u32 slot = 0; slot < std::size(app.gamepads); slot++) {
            app.gamepad_states[slot] = read_gamepad(slot);
        }
        // from the state, as a gamepad's d-pad may come as a stick
        if (gamepad_controller_buttons(app.gamepad_states[1], app.frame, app.stick_buttons[1]) != 0) {
            plug_light_gun(false);
        }

        float x, y;
        SDL_MouseButtonFlags mouse = SDL_GetMouseState(&x, &y);
        bool focused = SDL_GetMouseFocus() == app.window;
        app.light_gun_trigger = focused && (mouse & SDL_BUTTON_LMASK) != 0;
        if (!focused || !frame_pixel(x, y, app.light_gun_x, app.light_gun_y)) {
            app.light_gun_x = app.light_gun_y = -1;
        }
    };

    // controller 1's buttons, as the menus read them
    auto menu_buttons = [] {
        return (u8)(app.keyboard_state | gamepad_controller_buttons(app.gamepad_states[0], app.frame, app.stick_buttons[0]));
    };

    auto open_menu = [] {
        frontend.open_menu(app.speed < 1 ? 0 : (u8)app.speed, MAX_SPEED);
        update_texture();
    };

    // A quick load or one from the menu, a reset or a new disk: what the script can't replay
    auto quick_load = [] {
        frontend.quick_load();
        app.script = SCRIPT_OFF;
    };

    // A frame with the menu open
    auto run_menu = [&] {
        read_input();
        MenuAction action = frontend.run_menu(menu_buttons());
        if (action == MENU_SPEED_CHANGED) {
            app.speed = frontend.menu.speed() == 0 ? 0.5 : frontend.menu.speed();
        }
        if (action == MENU_LOAD_STATE || action == MENU_INSERT_DISK || action == MENU_RESET) {
            app.script = SCRIPT_OFF;
        }
        if (action == MENU_QUIT) {
            if (app.script == SCRIPT_RECORDING) {
                save_recording();
            }
            frontend.show_home();
        }
        update_texture();
    };

    // Handles pending events and refreshes key_state. Returns false when quitting.
    auto process_events = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                return false;
            }
            if (event.type == SDL_EVENT_JOYSTICK_ADDED && !SDL_IsGamepad(event.jdevice.which)) {
                // Joysticks SDL doesn't know as gamepads get the board's numbering (gamepad_hid.cpp):
                // SNES-style buttons, the d-pad from the hat, the sticks from the first four axes. SDL
                // then adds the joystick as a gamepad, under its own name ("*").
                char guid[33];
                SDL_GUIDToString(SDL_GetJoystickGUIDForID(event.jdevice.which), guid, sizeof(guid));
                std::string mapping = std::string(guid) +
                    ",*,y:b0,b:b1,a:b2,x:b3,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,"
                    "back:b8,start:b9,leftstick:b10,rightstick:b11,guide:b12,dpup:h0.1,dpright:h0.2,dpdown:h0.4,"
                    "dpleft:h0.8,leftx:a0,lefty:a1,rightx:a2,righty:a3";
                SDL_AddGamepadMapping(mapping.c_str());
                continue;
            }
            if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                update_gamepads(event);
                continue;
            }
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                int x, y;
                if (event.button.button == SDL_BUTTON_LEFT && frame_pixel(event.button.x, event.button.y, x, y)) {
                    plug_light_gun(true);
                } else if (event.button.button == SDL_BUTTON_RIGHT) {
                    plug_light_gun(false);
                }
                continue;
            }
            if (event.type == SDL_EVENT_DROP_FILE) {
                frontend.show_home(); // closes the game
                // kept as recently opened by its path from the Home root, as Home's ROMs are (with
                // "../" outside it), so that a ROM is listed once however it was opened
                std::error_code root_error;
                std::filesystem::path root = std::filesystem::absolute(ROM_ROOT, root_error);
                std::string recent_path = (ROM_ROOT / std::filesystem::path(event.drop.data).lexically_proximate(root)).generic_string();
                const char* error = start_file(event.drop.data, root_error ? nullptr : recent_path.c_str());
                if (error != nullptr) {
                    frontend.show_home();
                    frontend.home.show_error(error);
                }
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && (event.key.mod & SDL_KMOD_CTRL) && !event.key.repeat &&
                event.key.scancode >= SDL_SCANCODE_1 && event.key.scancode <= SDL_SCANCODE_9) {
                set_window_scale(event.key.scancode - SDL_SCANCODE_1 + 1);
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F11) {
                SDL_SetWindowFullscreen(app.window, !fullscreen());
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F12) {
                app.screenshot = true;
                continue;
            }
            if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat || frontend.in_home) {
                continue;
            }
            // the menu shows the paused game: the keys that would change it do nothing while it is open
            bool in_game = !frontend.menu.is_open();
            switch (event.key.scancode) {
            case SDL_SCANCODE_ESCAPE:
                if (frontend.menu.is_open()) {
                    frontend.menu.close();
                    read_input();
                    frontend.menu_closed(menu_buttons());
                } else {
                    open_menu();
                }
                break;
            case SDL_SCANCODE_TAB:
                app.uncapped = !app.uncapped;
                break;
            case SDL_SCANCODE_KP_PLUS:
                step_speed(true);
                break;
            case SDL_SCANCODE_KP_MINUS:
                step_speed(false);
                break;
            case SDL_SCANCODE_M:
                app.muted = !app.muted;
                break;
            case SDL_SCANCODE_F2:
                if (in_game) {
                    frontend.quick_save();
                }
                break;
            case SDL_SCANCODE_F4:
                if (in_game && !(event.key.mod & SDL_KMOD_ALT)) {
                    quick_load();
                }
                break;
            case SDL_SCANCODE_R:
                if (in_game && (event.key.mod & SDL_KMOD_SHIFT) && (event.key.mod & SDL_KMOD_CTRL)) {
                    start_recording();
                } else if (in_game && (event.key.mod & SDL_KMOD_SHIFT)) {
                    emu_hard_reset();
                    app.script = SCRIPT_OFF;
                } else if (in_game) {
                    emu_soft_reset();
                    app.script = SCRIPT_OFF;
                }
                break;
            case SDL_SCANCODE_P:
                if (in_game && (event.key.mod & SDL_KMOD_SHIFT) && (event.key.mod & SDL_KMOD_CTRL)) {
                    start_playback();
                }
                break;
            default:
                break;
            }
        }
        return true;
    };

    auto emulate_frame = [&] {
        read_input();
        do {
            // what the test can't replay
            if (app.script != SCRIPT_OFF && (frontend.settings.overclock_lines != 0 || app.light_gun)) {
                frontend.menu.toast(app.script == SCRIPT_RECORDING ? "RECORDING STOPPED" : "PLAYBACK STOPPED");
                app.script = SCRIPT_OFF;
            }
            if (app.script == SCRIPT_PLAYING) {
                play_frame();
            }
            // also read when the game doesn't, for the Start shortcuts
            u16 states = frontend_get_controller_states();
            u32 shortcut = frontend.shortcuts.take_triggered();
            if ((shortcut & GAMEPAD_SELECT) != 0) {
                open_menu();
                return;
            }
            if ((shortcut & GAMEPAD_DOWN) != 0) {
                frontend.quick_save();
            }
            if ((shortcut & GAMEPAD_UP) != 0) {
                quick_load();
            }
            if ((shortcut & (GAMEPAD_RIGHT | GAMEPAD_LEFT)) != 0) {
                step_speed((shortcut & GAMEPAD_RIGHT) != 0);
            }
            if (app.script == SCRIPT_RECORDING) {
                record_frame(states);
            }
            emu_run_frame();
            app.frame++;
        } while (!app.did_update);
        app.did_update = false;
    };

    // A frame of Home, unless it starts a game
    auto run_home = [&] {
        read_input();
        if (!frontend.run_home(menu_buttons())) {
            app.screen.draw_home(frontend.home, frontend.settings);
            update_texture();
        }
    };

    // The picture as shown, without its cropped borders, in screenshots/ as "<ROM name> (<n>).png"
    // (Home as "Home (<n>).png") at the first free n
    auto save_screenshot = [](const SDL_FRect& where) {
        std::error_code error;
        std::filesystem::create_directories("screenshots", error);
        const std::string stem = frontend.in_home ? "Home" : std::filesystem::path(app.rom_path).stem().string();
        const std::string name = "screenshots/" + stem + " (";
        std::string path;
        u32 n = 0;
        do {
            path = name + std::to_string(++n) + ").png";
        } while (std::filesystem::exists(path, error));
        const CropMode crop = frontend.in_home ? CROP_OFF : frontend.settings.crop_overscan;
        const int top = crop != CROP_OFF ? (int)std::lround(where.h * OVERSCAN / 240) : 0;
        const int side = crop == CROP_ALL_SIDES ? (int)std::lround(where.w * OVERSCAN / 256) : 0;
        const SDL_Rect rect = {(int)where.x + side, (int)where.y + top, (int)where.w - 2 * side, (int)where.h - 2 * top};
        SDL_Surface* surface = SDL_RenderReadPixels(app.renderer, &rect);
        if (surface != nullptr && SDL_SavePNG(surface, path.c_str())) {
            MITE_LOGI("Screenshot: %s", path.c_str());
        } else {
            MITE_LOGE("Couldn't save %s: %s", path.c_str(), SDL_GetError());
        }
        SDL_DestroySurface(surface);
    };

    auto present = [&] {
        // the window can't be resized, but follows the scale and the scaling mode
        if (!fullscreen()) {
            int width, height;
            SDL_GetWindowSize(app.window, &width, &height);
            if (width != window_width() || height != window_height()) {
                SDL_SetWindowSize(app.window, window_width(), window_height());
            }
        }
        // SDL's GPU renderer resizes what it draws on only when presenting, so a frame drawn now would be
        // stretched. This present is replaced at once by the frame that follows.
        int width, height;
        output_size(width, height);
        if (width != app.shown_width || height != app.shown_height) {
            app.shown_width = width;
            app.shown_height = height;
            SDL_RenderPresent(app.renderer);
        }
        const bool crt = crt_shown();
        if (crt && !app.crt_decoded) {
            return;
        }
        SDL_FRect where = picture_rect();
        SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 255);
        SDL_RenderClear(app.renderer);
        if (crt) {
            const u32* frames[] = {app.crt_points[0], app.crt_points[1], app.crt_points[2]};
            app.crt_tube.draw(frames, app.crt_phases, where);
            app.crt_decoded = false;
        } else {
            SDL_RenderTexture(app.renderer, app.texture, nullptr, &where);
        }
        // read before presenting, while the picture is still there
        if (app.screenshot) {
            app.screenshot = false;
            save_screenshot(where);
        }
        SDL_RenderPresent(app.renderer);
    };

    u64 deadline = 0;
    while (true) {
        // paused in a menu (or in Home), at 1x
        bool paused = frontend.menu.is_open() || frontend.in_home;
        if (!app.uncapped || paused) {
            auto frame_time = (u64)(FRAME_NS / (paused ? 1 : app.frame_speed));
            // After a stall, or when leaving uncapped mode, resync instead of catching up.
            deadline = SDL_max(deadline + frame_time, SDL_GetTicksNS());
            sleep_until(deadline - INPUT_LEAD_NS);
        }
        if (!process_events()) {
            // as if leaving Home's Settings tab
            if (frontend.in_home) {
                frontend.save_settings();
            }
            return;
        }
        crt_picture = crt_shown();
        if (!frontend.in_home) {
            frontend.menu.tick((u32)SDL_GetTicks(), frontend.settings);
        }
        if (frontend.in_home) {
            run_home();
        } else if (!frontend.menu.is_open()) {
            emulate_frame();
        } else {
            run_menu();
        }
        if (!app.uncapped || paused) {
            sleep_until(deadline);
        }
        present();
    }
}

} // namespace mite

int main(int argc, char** argv)
{
    using namespace mite;

    bool initialized = initialize(argc, argv);
    if (initialized) {
        run();
    }
    deinitialize();
    return initialized ? EXIT_SUCCESS : EXIT_FAILURE;
}
