// Compares the live CRT picture (src/platform/pc/sdl/crt_*) with the reference model, see
// scripts/test_crt.sh. Checks that the two line up come first, as metrics can't be trusted without.

#define SCAN_POINTS_PER_DOT 8
#include "nes_signal.hpp"
#include <base/log.hpp>
#include <platform/pc/sdl/crt_decoder.hpp>
#include <platform/pc/sdl/crt_tube.hpp>
#include <platform/pc/video/frame_buffer.hpp>
#include <chrono>
#include <memory>

static_assert(POINTS_PER_DOT == CrtDecoder::POINTS_PER_DOT);
static constexpr double MEAN_LIMIT = 0.5; // below what shows side by side
static constexpr size_t TV_COUNT = std::size(crt::TVS);

using Points = std::vector<u32>;

void mite::log_output(LogLevel, const char* line, size_t size)
{
    fwrite(line, 1, size, stdout);
}

static std::unique_ptr<FrameBuffer> frame_buffer = std::make_unique<FrameBuffer>();
static std::unique_ptr<CrtDecoder> decoder = std::make_unique<CrtDecoder>();
static SDL_Renderer* renderer; // off-screen, or null without a GPU
static CrtTube tube;

static void to_frame_buffer(const NesFrame& frame)
{
    for (u32 y = 0; y < V_ACTIVE; y++) {
        Scanline& line = frame_buffer->begin_scanline((u8)y);
        ScanlineColors colors = {};
        memcpy(colors.colors, frame[y].colors, 32);
        colors.emphasis = frame[y].emphasis;
        frame_buffer->set_colors(colors);
        memset(&line, 0, sizeof(line));
        for (u32 x = 0; x < H_ACTIVE; x++) {
            set_pixel(line, x, frame[y].pixels[x]);
        }
    }
}

// The cathodes' drive at each point, as the model's
static Picture live_picture(u32 phase)
{
    Points points(CrtDecoder::POINTS * CrtDecoder::LINES);
    decoder->decode(*frame_buffer, overlay, phase, CROP_OFF, points.data());
    Picture picture(CrtDecoder::POINTS, CrtDecoder::LINES);
    for (size_t i = 0; i < points.size(); i++) {
        for (u32 c = 0; c < 3; c++) {
            picture.rgb[i * 3 + c] = (float)((points[i] >> (10 * c)) & 1023) / 1023 * (float)crt::TUBE_WHITE;
        }
    }
    return picture;
}

// Both frames' scores, against the model, on one TV
static Scores score(const Decoded& d, const Tv& tv)
{
    Picture a0 = face_cells(crt::raster(live_picture(0), POINTS_PER_DOT, tv)), a1 = face_cells(crt::raster(live_picture(1), POINTS_PER_DOT, tv));
    Picture b0 = frame_cells(d, 0, tv), b1 = frame_cells(d, 1, tv);
    return {(cells_delta(a0, b0, tv) + cells_delta(a1, b1, tv)) / 2, cells_delta(pair_cells(a0, a1), pair_cells(b0, b1), tv)};
}

static double from_srgb(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

// A picture of the screen light, by point and row of the model's face, as sRGB as a screen shows it
static Picture model_screen(const Picture& face, const Tv& tv)
{
    Picture screen(face.width, face.height);
    for (size_t i = 0; i < face.rgb.size(); i += 3) {
        double srgb[3];
        crt::phosphors_to_srgb(&face.rgb[i], tv, srgb);
        for (u32 c = 0; c < 3; c++) {
            screen.rgb[i + c] = (float)std::clamp(srgb[c] * crt::SCREEN_LIGHT, 0.0, 1.0);
        }
    }
    return screen;
}

// What the tube draws of these frames, by default at few enough pixels per dot to leave the mask out
static Picture tube_draws(const u32* const* frames, u32 count, int width = H_ACTIVE * 4, int height = V_ACTIVE * crt::ROWS_PER_LINE)
{
    SDL_Texture* target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, width, height);
    SDL_SetRenderTarget(renderer, target);
    SDL_FRect where = {0, 0, (float)width, (float)height};
    tube.draw(frames, count, where);
    SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
    SDL_SetRenderTarget(renderer, nullptr);
    SDL_Surface* rgb = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGB24);
    Picture screen(width, height);
    for (int y = 0; y < height; y++) {
        const u8* row = (const u8*)rgb->pixels + (size_t)y * rgb->pitch;
        for (int x = 0; x < width * 3; x++) {
            screen.at(0, y)[x] = (float)from_srgb(row[x] / 255.0);
        }
    }
    SDL_DestroySurface(rgb);
    SDL_DestroySurface(surface);
    SDL_DestroyTexture(target);
    return screen;
}

static Picture tube_screen(u32 phase, int width = H_ACTIVE * 4, int height = V_ACTIVE * crt::ROWS_PER_LINE)
{
    Points points(CrtDecoder::POINTS * CrtDecoder::LINES);
    decoder->decode(*frame_buffer, overlay, phase, CROP_OFF, points.data());
    const u32* frames[] = {points.data()};
    return tube_draws(frames, 1, width, height);
}

// Both phases, as the frontend shows them
static Picture tube_pair_screen()
{
    Points points[2] = {Points(CrtDecoder::POINTS * CrtDecoder::LINES), Points(CrtDecoder::POINTS * CrtDecoder::LINES)};
    decoder->decode(*frame_buffer, overlay, 0, CROP_OFF, points[0].data());
    decoder->decode(*frame_buffer, overlay, 1, CROP_OFF, points[1].data());
    const u32* frames[] = {points[0].data(), points[1].data()};
    return tube_draws(frames, 2);
}

// Delta E between two screens' light per dot and line
static double screens_delta(const Picture& a, const Picture& b)
{
    Picture a_cells = face_cells(a), b_cells = face_cells(b);
    double sum = 0;
    for (int y = 0; y < a_cells.height; y++) {
        for (int x = 0; x < a_cells.width; x++) {
            const float* p = a_cells.at(x, y);
            const float* q = b_cells.at(x, y);
            sum += delta_e(linear_to_lab(p[0], p[1], p[2]), linear_to_lab(q[0], q[1], q[2]));
        }
    }
    return sum / a_cells.width / a_cells.height;
}

// In the frames compared, each line must sit at the phase the decoder gives it
static void check_line_phases()
{
    send_frame(make_frame());
    Decoded d = tv_decode(ppu_signal(), crt::TV_PLAIN);
    bool ok = true;
    for (u32 frame = 0; frame < 2; frame++) {
        for (u32 y = 0; y < V_ACTIVE; y++) {
            size_t start = d.lines[d.frames[FIRST_FRAME + frame] + y].start + (size_t)SCAN_OFFSET;
            ok = ok && (start * 12 / crt::SAMPLES_PER_CYCLE) % 12 == 4 * (y + frame) % 12;
        }
    }
    expect(ok, "lines sit at the phases the decoder gives them");
}

static void check_edges()
{
    NesFrame frame = make_frame();
    for (auto& line : frame) {
        line.colors[1] = 0x30;
        for (u32 x = 128; x < H_ACTIVE; x++) {
            line.pixels[x] = 1;
        }
    }
    send_frame(frame);
    to_frame_buffer(frame);
    Decoded d = tv_decode(ppu_signal(), crt::TV_PLAIN);
    decoder->set_tv(crt::TV_PLAIN);
    double live = edge_position(live_picture(0), 128, 1), model = edge_position(scan_frame(d, 0), 128, 1);
    printf("a black to white edge at dot 128: live %+.3f dots, model %+.3f\n", live, model);
    expect(std::abs(live - model) < 0.05, "edges fall in the same place");
}

// One-pixel gray stripes, by the datasheets' gains: what's left of them in the live picture's brightness
static void check_stripes()
{
    NesFrame frame = make_frame();
    for (auto& line : frame) {
        line.colors[0] = 0x00;
        line.colors[1] = 0x10;
        for (u32 x = 0; x < H_ACTIVE; x++) {
            line.pixels[x] = x & 1;
        }
    }
    send_frame(frame);
    to_frame_buffer(frame);
    decoder->set_tv(crt::TV_PLAIN);
    auto strength = [](const Picture& picture) {
        auto brightness = [&](int i) {
            const float* p = picture.at(64 * POINTS_PER_DOT + i, 100);
            return 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
        };
        return tone(brightness, 60, 2.0 * POINTS_PER_DOT);
    };
    // of a square wave's first harmonic between the two colors
    const double in = (ppu_volts(0x10, 0, 0) - ppu_volts(0x00, 0, 0)) * 2 / PI;
    double live = strength(live_picture(0)) * crt::WHITE_VOLTS / in;
    double model = strength(scan_frame(tv_decode(ppu_signal(), crt::TV_PLAIN), 0)) * crt::WHITE_VOLTS / in;
    printf("gray stripes of 1 NES pixel (2.68 MHz): live %.3f of their strength kept, model %.3f (datasheets: 0.72-0.89)\n", live, model);
    expect(0.7 < live && live < 0.9 && std::abs(live - model) < 0.03, "stripes keep the datasheets' and the model's strength");
}

// A white line on black stays one line on every TV, where a comb that sums lines would make it two
static void check_single_line()
{
    static constexpr u32 LINE = 120;
    NesFrame frame = make_frame();
    frame[LINE].colors[1] = 0x30;
    for (u32 x = 0; x < H_ACTIVE; x++) {
        frame[LINE].pixels[x] = 1;
    }
    send_frame(frame);
    to_frame_buffer(frame);
    std::vector<float> signal = ppu_signal();
    for (const Tv& tv : crt::TVS) {
        decoder->set_tv(tv);
        auto share_kept = [&](const Picture& picture) {
            Picture cells = face_cells(crt::raster(picture, POINTS_PER_DOT, tv));
            float own = cells.at(H_ACTIVE / 2, LINE)[1];
            return own / (own + cells.at(H_ACTIVE / 2, LINE + 1)[1]);
        };
        double live = share_kept(live_picture(0)), model = share_kept(scan_frame(tv_decode(signal, tv), 0));
        printf("a white line, against it and the next, %s: live %.2f, model %.2f\n", tv.name, live, model);
        expect(live > 0.75 && model > 0.75, "a line's light stays on its line");
    }
}

// The menus and Home have no NES wave: their colors must read back as themselves, and the overlay's glyphs
// and dimming must land where they're asked to
static void check_ui()
{
    static constexpr u32 COLORS[] = {0xF4F4F8, 0xF2B040, 0xE63C20, 0x242634, 0x5A5E72};
    static constexpr u32 BAND_LINES = V_ACTIVE / std::size(COLORS);
    NesFrame ui_frame(V_ACTIVE);
    for (u32 y = 0; y < V_ACTIVE; y++) {
        ui_frame[y].colors[0] = (u8)(NES_COLORS + y / BAND_LINES);
    }
    ui_palette = COLORS;
    to_frame_buffer(ui_frame);
    for (const Tv& tv : {crt::TVS[0], crt::TVS[2], crt::TVS[4]}) { // each with standard colors
        decoder->set_tv(tv);
        Picture picture = live_picture(0);
        double worst = 0;
        for (u32 i = 0; i < std::size(COLORS); i++) {
            for (u32 c = 0; c < 3; c++) {
                // over cycles of the subcarrier, which the filters don't wholly remove
                double mean = 0;
                for (u32 x = 0; x < PPU_HALF_CLOCKS * 4; x++) {
                    mean += picture.at(CrtDecoder::POINTS / 2 + x, i * BAND_LINES + BAND_LINES / 2)[c] / crt::TUBE_WHITE / (PPU_HALF_CLOCKS * 4);
                }
                worst = std::max(worst, std::abs(mean - ((COLORS[i] >> (16 - 8 * c)) & 0xFF) / 255.0));
            }
        }
        printf("the UI's colors, %s: at most %.3f off\n", tv.name, worst);
        expect(worst < 0.01, "the UI's colors read back as themselves");
    }

    // A block glyph at full brightness, over a game's white dimmed everywhere else
    static constexpr u32 COLUMN = 20, ROW = 12, LINE = ROW * CELL_HEIGHT + 4, X = OVERLAY_LEFT + COLUMN * CELL_WIDTH + 2;
    NesFrame white = make_frame();
    for (NesLine& line : white) {
        line.colors[0] = 0x30;
    }
    to_frame_buffer(white);
    decoder->set_tv(crt::TVS[4]);
    auto green_at = [](const Picture& picture, u32 x, u32 y) {
        return picture.at(x * POINTS_PER_DOT + POINTS_PER_DOT / 2, y)[1];
    };
    const float full = green_at(live_picture(0), 128, LINE);
    overlay_clear();
    overlay_text(COLUMN, ROW, "\x7F", RAMP_TEXT);
    for (u8& brightness : overlay.brightness) {
        brightness = BRIGHTNESS_BAND;
    }
    overlay.shown = true;
    Picture menu = live_picture(0);
    overlay.shown = false;
    const double kept = green_at(menu, X + 4 * CELL_WIDTH, LINE) / full, glyph = green_at(menu, X, LINE) / crt::TUBE_WHITE;
    printf("the overlay: %.3f of a game's white left, the glyph at %.3f\n", kept, glyph);
    expect(std::abs(kept - (double)BRIGHTNESS_BAND / BRIGHTNESS_FULL) < 0.01, "the overlay dims the game by its brightness");
    expect(std::abs(glyph - ((overlay_color(RAMP_TEXT, LEVEL_TEXT, LINE % CELL_HEIGHT) >> 8) & 0xFF) / 255.0) < 0.1, "the overlay's glyph shows in its color, where it belongs");
}

// As the NESdev wiki generates it for a 2C02G (2C02G_U_wiki.pal), the one reference not among the emulator's palettes
static constexpr u32 NESDEV_2C02G[NES_COLORS] = {
    0x575757,
    0x000C8E,
    0x0800A6,
    0x340096,
    0x550061,
    0x630015,
    0x5A0000,
    0x3C0E00,
    0x112800,
    0x003B00,
    0x004200,
    0x003A05,
    0x002652,
    0x000000,
    0x000000,
    0x000000,
    0xA5A5A5,
    0x0041D9,
    0x2F1EFF,
    0x6704F2,
    0x9400B4,
    0xAA0057,
    0xA31800,
    0x803900,
    0x4B5B00,
    0x137600,
    0x008100,
    0x007923,
    0x006288,
    0x000000,
    0x000000,
    0x000000,
    0xFFFFFF,
    0x4A9FFF,
    0x797EFF,
    0xAF63FF,
    0xDD55FF,
    0xF757C2,
    0xF76A63,
    0xDC8810,
    0xAEA900,
    0x78C400,
    0x4AD211,
    0x2FCF64,
    0x2FBDC4,
    0x414141,
    0x000000,
    0x000000,
    0xFFFFFF,
    0xB9DDFF,
    0xCAD1FF,
    0xDEC6FF,
    0xF0C0FF,
    0xFCC0EE,
    0xFDC6CA,
    0xF5D0AA,
    0xE4DD95,
    0xD0E892,
    0xBDEEA2,
    0xB2EEC0,
    0xB0E8E3,
    0xB3B3B3,
    0x000000,
    0x000000,
};

using ColorLight = std::array<std::array<double, 3>, NES_COLORS>;

// The light of each NES color's patch from flat_colors_frame(), over both frames, on a screen of this
// size. Over a whole number of triads, as near as pixels allow, so that the mask's stripes average out.
// `shrink` draws a screen as many times narrower, over the same dots, for one too narrow for a mask.
static ColorLight patches_light(int width, int height, int shrink = 1)
{
    to_frame_buffer(flat_colors_frame());
    ColorLight light = {};
    for (u32 phase = 0; phase < 2; phase++) {
        Picture screen = tube_screen(phase, width / shrink, height);
        for (u32 color = 0; color < NES_COLORS; color++) {
            const int columns = 8 * width / (int)H_ACTIVE / 12 * 12;
            const int middle = (color % COLORS_PER_ROW * PATCH_WIDTH + PATCH_WIDTH / 2) * width / H_ACTIVE;
            const int x0 = (middle - columns / 2) / 12 * 12;
            const int y0 = (color / COLORS_PER_ROW * PATCH_HEIGHT + 2) * height / V_ACTIVE;
            const int rows = 3 * height / V_ACTIVE;
            for (int y = y0; y < y0 + rows; y++) {
                for (int x = x0 / shrink; x < (x0 + columns) / shrink; x++) {
                    for (u32 c = 0; c < 3; c++) {
                        light[color][c] += screen.at(x, y)[c] * shrink / (2.0 * rows * columns);
                    }
                }
            }
        }
    }
    return light;
}

// Not one of the grays of the first column, or the blacks and dark grays of the last three
static bool has_hue(u32 color)
{
    return color % COLORS_PER_ROW >= 1 && color % COLORS_PER_ROW <= 12;
}

// A mask must leave colors alone, on a screen where stripes fall about 4 pixels apart, where they beat
// with the pixels if anything but light's own sum happens to them. Its stripes must fit: white is as
// bright with them as without.
static void check_mask(const Tv& tv)
{
    decoder->set_tv(tv);
    tube.set_tv(tv);
    static constexpr int SHRINK = 3;
    const int width = (int)std::lround(H_ACTIVE * tv.triads_per_dot * 4.03 / SHRINK) * SHRINK, height = 1440;
    ColorLight plain = patches_light(width, height, SHRINK), masked = patches_light(width, height);
    double mean = 0, worst = 0;
    u32 count = 0;
    for (u32 color = 0; color < NES_COLORS; color++) {
        if (has_hue(color) || color % COLORS_PER_ROW == 0) {
            const auto& p = plain[color];
            const auto& m = masked[color];
            double delta = delta_e(linear_to_lab(p[0], p[1], p[2]), linear_to_lab(m[0], m[1], m[2]));
            mean += delta;
            worst = std::max(worst, delta);
            count++;
        }
    }
    mean /= count;

    NesFrame white = make_frame();
    for (auto& line : white) {
        line.colors[1] = 0x30;
        memset(line.pixels, 1, sizeof(line.pixels));
    }
    to_frame_buffer(white);
    Picture screen = tube_screen(0, width, height);
    // the bands, as the eye blends a few triads' pixels, and the stripes on a line's middle
    static constexpr int SPAN = 24;
    std::vector<Lab> across;
    for (int x0 = width / 4; x0 + SPAN < 3 * width / 4; x0 += 2) {
        double sum[3] = {}, total = 0;
        for (int x = x0; x < x0 + SPAN; x++) {
            double weight = std::pow(std::sin(PI * (x - x0 + 0.5) / SPAN), 2);
            total += weight * (height / 3);
            for (int y = height / 3; y < 2 * height / 3; y++) {
                for (u32 c = 0; c < 3; c++) {
                    sum[c] += weight * screen.at(x, y)[c];
                }
            }
        }
        across.push_back(linear_to_lab(sum[0] / total, sum[1] / total, sum[2] / total));
    }
    double bands = 0;
    for (const Lab& a : across) {
        for (const Lab& b : across) {
            bands = std::max(bands, delta_e(a, b));
        }
    }
    int row = (int)std::lround((100.5 / V_ACTIVE) * height);
    float bright = 0, dark = 1;
    for (int x = width / 2; x < width / 2 + 200; x++) {
        bright = std::max(bright, screen.at(x, row)[1]);
        dark = std::min(dark, screen.at(x, row)[1]);
    }
    printf("the mask, %s: white's light %.3f, %.3f without, colors move by delta E %.2f (worst %.2f), bands on white %.2f, its stripes %.2f times as bright as their gaps\n", tv.name, masked[0x30][1], plain[0x30][1], mean, worst, bands, bright / dark);
    expect(mean < MEAN_LIMIT && bands < MEAN_LIMIT, "the mask leaves colors alone");
    expect(std::abs(masked[0x30][1] / crt::SCREEN_LIGHT - 1) < 0.015 && std::abs(plain[0x30][1] / crt::SCREEN_LIGHT - 1) < 0.015, "every picture's white is equally bright");
    expect(bright / dark > 1.3, "white keeps its stripes");
}

// How the flat colors, with the screen's brightness undone, stand against what others made of a NES: not
// a limit, as these disagree among themselves and no calibrated capture of a NES on a CRT was found
static void report_palettes()
{
    static constexpr struct
    {
        const char* name;
        NesPaletteId id;
    } PALETTES[] = {
        {"FBX Composite Direct", PALETTE_FBX_COMPOSITE_DIRECT},
        {"FBX Smooth", PALETTE_FBX_SMOOTH},
        {"FBX PVM Style D93", PALETTE_FBX_PVM_STYLE_D93},
        {"FBX NES Classic", PALETTE_FBX_NES_CLASSIC},
        {"Mesen", PALETTE_MESEN},
        {"Sony CXA", PALETTE_SONY_CXA},
    };
    ColorLight lights[TV_COUNT];
    for (size_t t = 0; t < TV_COUNT; t++) {
        decoder->set_tv(crt::TVS[t]);
        tube.set_tv(crt::TVS[t]);
        lights[t] = patches_light(H_ACTIVE * 4, 1440);
    }
    auto row = [&](const char* name, const u32* palette) {
        const double undo = 1 / crt::SCREEN_LIGHT;
        printf("%-22s", name);
        for (size_t t = 0; t < TV_COUNT; t++) {
            double lightness = 0, colorfulness = 0;
            u32 count = 0;
            for (u32 color = 0; color < NES_COLORS; color++) {
                if (has_hue(color)) {
                    const auto& l = lights[t][color];
                    const double rgb[3] = {((palette[color] >> 16) & 255) / 255.0, ((palette[color] >> 8) & 255) / 255.0, (palette[color] & 255) / 255.0};
                    Lab ours = linear_to_lab(l[0] * undo, l[1] * undo, l[2] * undo), theirs = to_lab(rgb);
                    lightness += ours.l - theirs.l;
                    colorfulness += std::hypot(ours.a, ours.b) - std::hypot(theirs.a, theirs.b);
                    count++;
                }
            }
            printf(" %+5.1f/%+5.1f", lightness / count, colorfulness / count);
        }
        printf("\n");
    };
    printf("Ours against others' colors, lightness / colorfulness (L*, C*), means of the colors with a hue\n%-22s", "");
    for (const Tv& tv : crt::TVS) {
        printf(" %-11s", tv.name);
    }
    printf("\n");
    for (const auto& palette : PALETTES) {
        select_nes_palette(palette.id);
        row(palette.name, nes_palette.data());
    }
    row("NESdev 2C02G", NESDEV_2C02G);
}

// Scores a frame on every TV
static void add_scores(const NesFrame& frame, const char* name, double (&totals)[TV_COUNT][2], size_t count, double (&tube_totals)[TV_COUNT])
{
    send_frame(frame);
    to_frame_buffer(frame);
    std::vector<float> signal = ppu_signal();
    for (size_t t = 0; t < TV_COUNT; t++) {
        decoder->set_tv(crt::TVS[t]);
        Decoded d = tv_decode(signal, crt::TVS[t]);
        Scores scores = score(d, crt::TVS[t]);
        printf("%-12s %-8s %6.2f %6.2f\n", name, crt::TVS[t].name, scores.frame, scores.pair);
        totals[t][0] += scores.frame / (double)count;
        totals[t][1] += scores.pair / (double)count;
        if (renderer != nullptr) {
            tube.set_tv(crt::TVS[t]);
            Picture model = crt::raster(scan_frame(d, 0), POINTS_PER_DOT, crt::TVS[t]);
            Picture other = crt::raster(scan_frame(d, 1), POINTS_PER_DOT, crt::TVS[t]);
            for (size_t i = 0; i < model.rgb.size(); i++) {
                model.rgb[i] = (model.rgb[i] + other.rgb[i]) / 2;
            }
            tube_totals[t] += screens_delta(tube_pair_screen(), model_screen(model, crt::TVS[t])) / (double)count;
        }
    }
}

static void check_scores(const double (&totals)[TV_COUNT][2], const char* what)
{
    for (size_t t = 0; t < TV_COUNT; t++) {
        printf("%s, %s: delta E %.2f on a frame, %.2f on a pair\n", what, crt::TVS[t].name, totals[t][0], totals[t][1]);
        expect(totals[t][0] < MEAN_LIMIT, "the live picture matches the model");
    }
}

static void time_decoder(const NesFrame& frame)
{
    to_frame_buffer(frame);
    Points points(CrtDecoder::POINTS * CrtDecoder::LINES);
    for (const Tv& tv : crt::TVS) {
        static constexpr u32 FRAMES = 300;
        decoder->set_tv(tv);
        auto start = std::chrono::steady_clock::now();
        for (u32 i = 0; i < FRAMES; i++) {
            decoder->decode(*frame_buffer, overlay, i & 1, CROP_OFF, points.data());
        }
        double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        printf("decoder, %s: %.2f ms a frame\n", tv.name, seconds * 1e3 / FRAMES);
    }
}

int main(int argc, char** argv)
{
    check_line_phases();
    check_edges();
    check_stripes();
    check_single_line();
    check_ui();

    if (SDL_Init(SDL_INIT_VIDEO)) {
        SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
        renderer = device != nullptr ? SDL_CreateGPURenderer(device, nullptr) : nullptr;
        if (renderer == nullptr || !tube.create(renderer)) {
            renderer = nullptr;
        }
    }
    printf(renderer != nullptr ? "The tube runs on %s\n" : "SKIPPED: no GPU for the tube\n", renderer != nullptr ? SDL_GetGPUDeviceDriver(SDL_GetGPURendererDevice(renderer)) : "");

    if (renderer != nullptr) {
        for (const Tv& tv : crt::TVS) {
            check_mask(tv);
        }
        report_palettes();
    }

    double flat[TV_COUNT][2] = {}, flat_tube[TV_COUNT] = {};
    printf("%-12s %-8s %6s %6s\n", "scene", "tv", "frame", "pair");
    add_scores(flat_colors_frame(), "flat colors", flat, 1, flat_tube);
    double scenes[TV_COUNT][2] = {}, scenes_tube[TV_COUNT] = {};
    for (int i = 1; i < argc; i++) {
        add_scores(read_frame(argv[i]), scene_name(argv[i]).c_str(), scenes, (size_t)argc - 1, scenes_tube);
    }
    check_scores(flat, "flat colors");
    check_scores(scenes, "scenes");
    for (size_t t = 0; renderer != nullptr && t < TV_COUNT; t++) {
        printf("the tube on the GPU, %s: delta E %.2f on flat colors, %.2f on scenes\n", crt::TVS[t].name, flat_tube[t], scenes_tube[t]);
        expect(flat_tube[t] < MEAN_LIMIT && scenes_tube[t] < MEAN_LIMIT, "the screen's picture matches the model's");
    }
    if (argc > 1) {
        time_decoder(read_frame(argv[1]));
    }
    printf(failures == 0 ? "All passed\n" : "%d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
