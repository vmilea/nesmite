#include <base/assert.hpp>
#include <base/mem.hpp>
#include <base/min_max.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/palette_decoder.hpp>
#include <emu/ppu_bus.hpp>
#include <emu/ppu_emu.hpp>
#include <emu/ppu_mapper.hpp>
#include <emu/ppu_pattern.inc>
#include <emu/ppu_registers.inc>
#include <emu/ppu_tile_cache.inc>
#include <emu/serializer.hpp>
#include <cstdlib>
#include <cstring>

namespace mite {

static constexpr u8 PPU_STATUS_SPRITE_OVERFLOW_BIT = 0x20;
static constexpr u8 PPU_STATUS_SPRITE0_HIT_BIT = 0x40;
static constexpr u8 PPU_STATUS_VBLANK_BIT = 0x80;

// A scanline has one set of colors: changes before this dot apply to all of it, later ones to the next.
static constexpr u8 PPU_SCANLINE_COLORS_DOT = 65;

static constexpr u8 MAX_SCANLINE_SPRITES = 32; // without the sprite limit

struct alignas(4) OamEntry
{
    u8 y;
    u8 tile_index;
    u8 attr;
    u8 x;
};

template <size_t N>
union OamArray
{
    u8 raw[N * 4];
    OamEntry entries[N];
};

struct ScanlineSprite final
{
    u8 x;
    u8 background_has_priority;
    u8 palette_offset;
    u8 pattern_lo;
    u8 pattern_hi;
    u8 mixed_pattern;
};

// Fields "loaded at dot 1" also take changes from the middle of the scanline (see draw_scanline_until()).
struct ScanlineDrawState final
{
    u8 background_fine_x; // loaded at dot 1
    u8 nametable_layout; // loaded at dot 1
    bool background_pattern_table_switched; // whether background_pattern_table_selection may vary (if not, only [0, 1] are set)
    u8 sprite_count; // loaded at dot 256 of previous scanline, with scanline_sprites
    bool has_sprite0; // loaded at dot 256 of previous scanline
    u8 color_mask; // PPUMASK for the colors (emphasis, grayscale), loaded at dot 65
    u16 start_v; // loaded at dot 328 of previous scanline, and where the stepped pipeline hands over
    u16 palette_v; // loaded at dot 65 (used when rendering is disabled)
    u16 background_clip; // loaded at dot 1
    u16 sprite_clip; // loaded at dot 1
    u16 drawn_x; // the pixels before it are drawn, in scanline_drawn (256: the whole scanline, output)
    u16 stepped_from; // the background pixels from it to stepped_to come from the stepped pipeline, in scanline_drawn
    u16 stepped_to;
    u8 background_pattern_table_selection[34]; // loaded at dots 1 [0, 1], 5 [2], 13 [3], 21 [4], ..., 237 [31], 245 [32], 253 [33]
};

// work on the secondary OAM, deferred until something reads it
enum SecondaryOamPending : u8
{
    SECONDARY_OAM_PENDING_NONE,
    SECONDARY_OAM_PENDING_CLEAR,
    SECONDARY_OAM_PENDING_EVALUATION, // clear, then evaluate secondary_oam_pending_y
};

// How the background's fetch pipeline is followed. The scanline drawing assumes regular fetches:
// two tiles at the end of the previous line, then one every 8 dots, along V. Where they aren't (V
// written while fetching, rendering resuming with what the fetches left when it stopped), the
// pipeline runs dot by dot as the hardware does, and those pixels come from it.
enum PipelineMode : u8
{
    PIPELINE_REGULAR, // the fetches are regular from regular_from on: the state is implicit
    PIPELINE_STOPPED, // rendering is disabled: the state is what the last fetches left
    PIPELINE_STEPPED, // runs dot by dot, up to (y, dot)
};

// saved as a whole
struct BackgroundPipeline final
{
    u32 regular_from; // see pipeline_position()
    u16 low_shift; // the pattern shift registers
    u16 high_shift;
    u16 tile_addr; // the tile being fetched
    u16 y; // stepped: the next dot to run
    u16 dot;
    u8 tile_low;
    u8 tile_high;
    u8 tile_palette;
    u8 tile_ext_attr; // MMC5
    u8 previous_palette; // of the two tiles in the shift registers
    u8 current_palette;
    PipelineMode mode;
    u8 clean_dots; // stepped: the fetch dots since anything irregular, up to 255
    u8 padding_[2];
};

// saved as a whole
struct Ppu final
{
    PpuCtrl ctrl; // PPU register
    PpuMask mask; // PPU register
    u8 status; // PPU register, with the low 5 bits of io_bus (open bus when read)
    bool prevent_v_blank; // $2002 was read on the dot before the flag is set
    // PPUMASK shows the background or sprites, from the dot after the write: the PPU fetches, and its
    // registers act as during rendering (see is_rendering())
    bool rendering_enabled;
    // rendering_enabled a dot later: what the background fetches and v's updates follow
    bool prev_rendering_enabled;
    bool needs_state_update; // see update_state()
    bool need_video_ram_increment; // v moves on the dot after a $2007 access
    u8 buf; // the $2007 read buffer
    u8 data_read_value; // value returned by the last $2007 read
    u8 w; // the write toggle of $2005 and $2006
    u8 background_fine_x; // the fine X scroll (x)
    u8 oam_addr;
    bool secondary_oam_has_sprite0;
    bool sprite0_hit_dot_is_viable;
    u8 io_bus; // the last value through the registers, what a read gets where nothing drives the bus
    u8 pending_v_delay; // the dots until V takes pending_v
    u8 padding_[3];

    u16 t; // the address $2005 and $2006 write, i.e. the scroll (the top-left tile), copied to v
    u16 v; // the VRAM address: of $2007, and of the background fetches while rendering
    u16 pending_v; // written by $2006, which takes effect 3 dots later
    u16 sprite0_hit_dot;
    u16 scanline_counter_dot;
    u16 prerender_counter_dot; // an extra call early on the pre-render scanline

    u32 data_read_time; // CPU time of the last $2007 read
    BackgroundPipeline pipeline;

    alignas(4) u8 palette_ram[32]; // Palette RAM
    OamArray<8> secondary_oam; // PPU internal Object Attribute Memory
    OamArray<64> oam; // Object Attribute Memory (sprite RAM)
};

static MITE_HOT_BSS_ALONE Ppu ppu;

// not saved: dead between frames, or caches
static MITE_HOT_BSS_ALONE ScanlineDrawState scanline;
static MITE_HOT_BSS_ALONE ScanlineSprite scanline_sprites[MAX_SCANLINE_SPRITES];
alignas(4) static MITE_HOT_BSS_ALONE u8 scanline_sprite_pixel_lock[256];
// background tiles are drawn whole by words, the first and last overflowing into the margins
static MITE_HOT_BSS_ALONE struct alignas(4)
{
    u8 left_margin[8];
    u8 pixels[256];
    u8 right_margin[8];
} scanline_buffer_with_margins;
static constexpr auto& scanline_buffer = scanline_buffer_with_margins.pixels;
alignas(4) static MITE_HOT_BSS_ALONE u8 scanline_drawn[256]; // see drawn_x and stepped_from
static MITE_HOT_BSS bool frame_hidden; // the current frame isn't drawn

static MITE_HOT_BSS SecondaryOamPending secondary_oam_pending; // flushed before saving
static MITE_HOT_BSS u8 secondary_oam_pending_y;

static MITE_HOT_BSS_ALONE OamArray<64> oam_cache;
static MITE_HOT_BSS u16 oam_cache_top_y;
static MITE_HOT_BSS u8 oam_cache_count;
static MITE_HOT_BSS_ALONE u8 crowded_scanlines[240 / 8]; // bit mask of the scanlines with at least 8 sprites
static MITE_HOT_BSS bool crowded_scanlines_valid;
static MITE_HOT_BSS u16 sprite_overflow_y; // the scanline sprite_overflow_dot is for (UINT16_MAX: none)
static MITE_HOT_BSS u16 sprite_overflow_dot; // when its evaluation sets the overflow flag (UINT16_MAX: never)
static MITE_HOT_BSS_ALONE TileCache tile_cache;
static MITE_HOT_BSS u32 tile_cache_generation; // a multiple of TILE_CACHE_GENERATION_STEP
static MITE_HOT_BSS bool palette_decoder_has_stale_map;
static MITE_HOT_BSS bool chr_latch; // the mapper switches CHR banks on reads from the patterns of tiles $FD and $FE
// rendering was on where the last pre-render line skips a dot on odd frames: not saved, as the next
// frame's sets it before it's read
static MITE_HOT_BSS bool odd_frames_skip_dot;
static MITE_HOT_DATA bool limit_sprites = true; // a setting

static void ppu_tick_default();
static void ppu_tick_deferred();

MITE_HOT_BSS PpuTick ppu_tick_handler;
// With ppu_tick_deferred(), coarse X increments are deferred from this dot on: up to 256 on the
// visible dots, from 328 in h-blank.
static MITE_HOT_BSS u16 coarse_x_catch_up_dot;

static void update_sprite0_hit_dot_viability();

static void reset_tile_cache()
{
    memset(&tile_cache, 0, sizeof(tile_cache));
    tile_cache_generation = 0;
}

static u32 invalidate_tile_cache()
{
    tile_cache_generation += TILE_CACHE_GENERATION_STEP;
    if (tile_cache_generation == 0) [[unlikely]] {
        // wrapped: stale tags could match again
        reset_tile_cache();
        tile_cache_generation = TILE_CACHE_GENERATION_STEP;
    }
    return tile_cache_generation;
}

// whether the PPU fetches tiles and sprites, which drive its address
MITE_ALWAYS_INLINE static bool is_rendering()
{
    return ppu.rendering_enabled && (emu.scan_y < 240 || emu.scan_y == 261);
}

// Outside rendering, the address is V: the mapper may count the rises of its A12 (MMC3).
static void set_v(u16 v)
{
    if (~ppu.v & v & 0x1000) [[unlikely]] {
        if (!is_rendering()) {
            mapper->on_ppu_a12_rise();
        }
    }
    ppu.v = v;
}

// the nametable RAM page that addr's nametable maps to
MITE_ALWAYS_INLINE static u8 nametable_page_index(u16 addr, NametableLayout layout)
{
    return (layout >> ((addr >> 9) & 0x06)) & 0x03;
}

MITE_ALWAYS_INLINE static u8* nametable_page(u16 addr, NametableLayout layout)
{
    return vram_data + (nametable_page_index(addr, layout) << 10);
}

MITE_ALWAYS_INLINE static u8 get_nametable_byte(u16 addr, NametableLayout layout)
{
    return nametable_page(addr, layout)[addr & 0x03FF];
}

// a write to a nametable on a read-only page
MITE_COLD static void set_read_only_nametable_byte(u16 addr, u8 val)
{
    u8 page = nametable_page_index(addr, vram_write_layout);
    if (!((vram_read_only_pages >> page) & 0x01)) {
        vram_data[(page << 10) | (addr & 0x03FF)] = val;
    }
}

MITE_ALWAYS_INLINE static void set_nametable_byte(u16 addr, NametableLayout layout, u8 val)
{
    u8 page = nametable_page_index(addr, layout);
    if ((vram_read_only_pages >> page) & 0x01) [[unlikely]] {
        set_read_only_nametable_byte(addr, val);
        return;
    }
    vram_data[(page << 10) | (addr & 0x03FF)] = val;
}

MITE_ALWAYS_INLINE static u16 tile_attribute_offset(u16 v)
{
    return 0x03C0 | ((v >> 4) & 0x38) | ((v >> 2) & 0x07);
}

static u8 palette_get(u16 addr)
{
    return ppu.palette_ram[addr & 0x1F];
}

MITE_ALWAYS_INLINE static void palette_set(u16 addr, u8 val)
{
    val &= 0x3F;

    if (addr & 0x03) {
        addr &= 0x1F;
        if (ppu.palette_ram[addr] != val) {
            ppu.palette_ram[addr] = val;

            if (!palette_decoder_has_stale_map) {
                if (emu.dot < PPU_SCANLINE_COLORS_DOT) {
                    palette_decoder_update_map((u8)addr, val);
                } else {
                    palette_decoder_has_stale_map = true;
                }
            }
        }
    } else {
        addr &= 0x0C;
        if (ppu.palette_ram[addr] != val) {
            ppu.palette_ram[addr] = val;
            ppu.palette_ram[addr | 0x10] = val;

            if (!palette_decoder_has_stale_map) {
                if (emu.dot < PPU_SCANLINE_COLORS_DOT) {
                    palette_decoder_update_map((u8)addr, val);
                    palette_decoder_update_map((u8)(addr | 0x10), val);
                } else {
                    palette_decoder_has_stale_map = true;
                }
            }
        }
    }
}

MITE_ALWAYS_INLINE static u8 get_chr_byte(u16 addr)
{
    auto bank_data = chr_data[addr >> 10];
    return bank_data[addr & 0x03FF];
}

MITE_ALWAYS_INLINE static void get_chr_bytes(const u8* const* data, u16 addr, u8& out_lo, u8& out_hi)
{
    auto src = &data[addr >> 10][addr & 0x03FF];
    out_lo = *src;
    out_hi = *(src + 8);
}

MITE_ALWAYS_INLINE static void get_chr_bytes(u16 addr, u8& out_lo, u8& out_hi)
{
    get_chr_bytes(chr_data, addr, out_lo, out_hi);
}

MITE_ALWAYS_INLINE static void get_bg_chr_bytes(u16 addr, u8& out_lo, u8& out_hi)
{
    get_chr_bytes(chr_bg_data, addr, out_lo, out_hi);
}

// MMC5 extended attributes: ext_attr picks addr's 4 KiB pattern table
MITE_ALWAYS_INLINE static void get_ext_chr_bytes(u8 ext_attr, u16 addr, u8& out_lo, u8& out_hi)
{
    auto src = ext_attributes.chr_data + ((ext_attr & ext_attributes.chr_bank_mask) << 12) + (addr & 0x0FFF);
    out_lo = *src;
    out_hi = *(src + 8);
}

// invalidates the cache even if the bank stays, so that a hit can't skip a latch change
MITE_NEVER_INLINE static void latch_chr_banks_not_inlined(u16 addr)
{
    if (mapper->latch_chr_banks(addr)) {
        invalidate_tile_cache();
    }
}

// call after reading from a pattern (MMC2, MMC4)
MITE_ALWAYS_INLINE static void latch_chr_banks(u16 addr)
{
    if ((u8)((addr >> 4) - 0xFD) < 2 && chr_latch) [[unlikely]] {
        latch_chr_banks_not_inlined(addr);
    }
}

MITE_ALWAYS_INLINE static void set_chr_byte(u16 addr, u8 value)
{
    auto bank_data = chr_data_writable[addr >> 10];
    if (bank_data == nullptr) [[unlikely]] {
        mapper->on_ignored_chr_write(addr);
        return;
    }
    bank_data[addr & 0x03FF] = value;
}

static void invalidate_oam_caches()
{
    oam_cache_top_y = UINT16_MAX;
    crowded_scanlines_valid = false;
    sprite_overflow_y = UINT16_MAX;
}

MITE_ALWAYS_INLINE static void update_oam_cache(u16 y)
{
    // OAM cache is updated every 8 scanlines
    u16 section_top_y = y & ~0x07;
    if (oam_cache_top_y != section_top_y) {
        oam_cache_top_y = section_top_y;
        // look for sprites intersecting the current section
        u16 section_bottom_y = section_top_y + 7;
        u16 sprite_height = ppu.ctrl.sprite_height;
        u8 i = 0;
        for (auto entry : ppu.oam.entries) {
            if ((u16)(section_bottom_y - entry.y) < (sprite_height + 7)) {
                oam_cache.entries[i++] = entry;
            }
        }
        oam_cache_count = i;
    }
}

// returns how many sprites it selected
MITE_ALWAYS_INLINE static u8 select_sprites(u16 y)
{
    MITE_ASSERT(oam_cache_top_y == (y & ~0x07));

    u16 sprite_height = ppu.ctrl.sprite_height;
    u8 i = 0;
    for (auto entry : Span(oam_cache.entries, oam_cache_count)) {
        if ((u16)(y - entry.y) < sprite_height) {
            ppu.secondary_oam.entries[i++] = entry;
            if (i == 8) {
                return i;
            }
        }
    }

    // the end, as the secondary OAM may not have been cleared (rendering enabled after dot 1)
    ppu.secondary_oam.entries[i].y = 0xFF;
    return i;
}

// The evaluation of a line's sprites (dots 65-256) sets the overflow flag when it finds a 9th: finds
// the dot for the current line.
MITE_NEVER_INLINE static void find_sprite_overflow_dot()
{
    u16 y = emu.scan_y;
    u16 sprite_height = ppu.ctrl.sprite_height;
    auto is_on_scanline = [&](u8 sprite_y) {
        return (u16)(y - sprite_y) < sprite_height;
    };

    sprite_overflow_y = y;
    sprite_overflow_dot = UINT16_MAX;
    // most lines have fewer than 8 sprites, which the OAM cache tells quicker
    update_oam_cache(y);
    u8 count = 0;
    for (auto entry : Span(oam_cache.entries, oam_cache_count)) {
        count += is_on_scanline(entry.y);
    }
    if (count < 8) {
        return;
    }

    // It reads a sprite's Y in 2 dots, and copies a sprite on the line in 8.
    u16 dot = 65;
    u8 n = 0;
    for (u8 found = 0; found < 8; n++) {
        if (n == 64) {
            return;
        }
        bool found_one = is_on_scanline(ppu.oam.entries[n].y);
        found += found_one;
        dot += found_one ? 8 : 2;
    }
    // Past 8, after a sprite off the line, the hardware reads the next sprite's next byte as its Y:
    // it may miss a 9th sprite or find one that isn't there.
    for (u8 m = 0; n < 64; n++, m = (m + 1) & 0x03, dot += 2) {
        if (is_on_scanline(ppu.oam.raw[n * 4 + m])) {
            sprite_overflow_dot = dot;
            return;
        }
    }
}

MITE_ALWAYS_INLINE static void update_sprite_overflow()
{
    if (sprite_overflow_y != emu.scan_y) [[unlikely]] {
        find_sprite_overflow_dot();
    }
    if (sprite_overflow_dot <= emu.dot) {
        ppu.status |= PPU_STATUS_SPRITE_OVERFLOW_BIT;
    }
}

// on reads, and before rendering stops: scanline_evaluate_sprites() sets the flag at dot 256 otherwise
MITE_ALWAYS_INLINE static void flush_sprite_overflow()
{
    if (emu.scan_y < 240 && emu.dot < 256 && ppu.rendering_enabled && !(ppu.status & PPU_STATUS_SPRITE_OVERFLOW_BIT)) [[unlikely]] {
        update_sprite_overflow();
    }
}

MITE_NEVER_INLINE static void flush_secondary_oam_not_inlined()
{
    mem_fill_aligned4(ppu.secondary_oam, 0xFF);
    if (secondary_oam_pending == SECONDARY_OAM_PENDING_EVALUATION) {
        update_oam_cache(secondary_oam_pending_y);
        select_sprites(secondary_oam_pending_y);
    }
    secondary_oam_pending = SECONDARY_OAM_PENDING_NONE;
}

MITE_ALWAYS_INLINE static void flush_secondary_oam()
{
    if (secondary_oam_pending != SECONDARY_OAM_PENDING_NONE) [[unlikely]] {
        flush_secondary_oam_not_inlined();
    }
}

static u8 read_oam_data()
{
    if (is_rendering()) {
        if (257 <= emu.dot) {
            flush_secondary_oam();
            if (emu.dot <= 320) {
                // sprite fetch phase
                u8 step = (u8)min((emu.dot - 257) & 0x07, 3);
                u8 index = (u8)(((emu.dot - 257) >> 3) << 2) + step;
                MITE_ASSERT(index < 8 * sizeof(OamEntry));
                u8 val = ppu.secondary_oam.raw[index];
                if (step == 2) {
                    // bits 4, 3, 2 of each sprite's byte 2 do not exist in the PPU and always read back as 0
                    val &= 0xE3;
                }
                return val;
            } else {
                return ppu.secondary_oam.raw[0];
            }
        } else if (1 <= emu.dot && emu.dot <= 64 && emu.scan_y != 261) {
            // secondary OAM initialization phase
            return 0xFF;
        } else {
            // not simulated, return 0 for now
            return 0;
        }
    } else {
        u8 val = ppu.oam.raw[ppu.oam_addr];
        if ((ppu.oam_addr & 0x03) == 2) {
            // bits 4, 3, 2 of each sprite's byte 2 do not exist in the PPU and always read back as 0
            val &= 0xE3;
        }
        return val;
    }
}

MITE_ALWAYS_INLINE static void write_oam_data(u8 value)
{
    if (ppu.rendering_enabled) [[unlikely]] {
        if (emu.scan_y < 240 || emu.scan_y == 261) {
            // don't modify OAM, instead perform a glitchy increment of OAMADDR, bumping only the high 6 bits
            ppu.oam_addr += 4;
            return;
        }
    }
    MITE_ASSERT(secondary_oam_pending != SECONDARY_OAM_PENDING_EVALUATION);
    ppu.oam.raw[ppu.oam_addr++] = value;
    invalidate_oam_caches();
}

static void reset_secondary_oam()
{
    secondary_oam_pending = SECONDARY_OAM_PENDING_CLEAR;
    ppu.secondary_oam_has_sprite0 = false;
}

MITE_ALWAYS_INLINE static void scanline_evaluate_sprites()
{
    MITE_ASSERT(emu.scan_y < 240);
    MITE_ASSERT(secondary_oam_pending != SECONDARY_OAM_PENDING_EVALUATION);

    auto may_overflow = [] {
        if (ppu.status & PPU_STATUS_SPRITE_OVERFLOW_BIT) {
            return false;
        }
        if (!crowded_scanlines_valid) [[unlikely]] {
            crowded_scanlines_valid = true;
            // count the sprites of each scanline as differences from the previous one, in the
            // drawing buffer (unused on hidden frames)
            u8* counts = scanline_buffer;
            memset(scanline_buffer, 0, sizeof(scanline_buffer));
            u8 sprite_height = (u8)ppu.ctrl.sprite_height;
            for (auto entry : ppu.oam.entries) {
                if (entry.y < 240) {
                    counts[entry.y]++;
                    counts[(u8)(entry.y + sprite_height)]--;
                }
            }
            u8 count = 0;
            for (u8 i = 0; i < 240 / 8; i++) {
                u8 bits = 0;
                for (u8 j = 0; j < 8; j++) {
                    count += counts[i * 8 + j];
                    bits |= (8 <= count) << j;
                }
                crowded_scanlines[i] = bits;
            }
        }
        return (bool)((crowded_scanlines[emu.scan_y >> 3] >> (emu.scan_y & 0x07)) & 1);
    };

    ppu.secondary_oam_has_sprite0 = ((u16)(emu.scan_y - ppu.oam.entries[0].y) < ppu.ctrl.sprite_height);

    if (secondary_oam_pending == SECONDARY_OAM_PENDING_CLEAR) {
        // On hidden frames, sprites are only seen through the sprite 0 hit, the overflow flag and
        // $2004 reads, so defer the evaluation unless the first two need it. Not on the last
        // scanline, as OAM may be written in the vertical blank before the next reset.
        if (frame_hidden && !ppu.secondary_oam_has_sprite0 && emu.scan_y != 239 && !may_overflow()) {
            secondary_oam_pending = SECONDARY_OAM_PENDING_EVALUATION;
            secondary_oam_pending_y = (u8)emu.scan_y;
            return;
        }
        mem_fill_aligned4(ppu.secondary_oam, 0xFF);
        secondary_oam_pending = SECONDARY_OAM_PENDING_NONE;
    }
    update_oam_cache(emu.scan_y);
    if (select_sprites(emu.scan_y) == 8 && !(ppu.status & PPU_STATUS_SPRITE_OVERFLOW_BIT)) [[unlikely]] {
        update_sprite_overflow();
    }
}

template <bool ChrLatch>
MITE_ALWAYS_INLINE static void load_sprite(OamEntry entry, ScanlineSprite& sprite)
{
    sprite.x = entry.x;
    sprite.background_has_priority = entry.attr & 0x20;

    u8 sy = (u8)emu.scan_y - entry.y;
    u16 sprite_addr;
    if (ppu.ctrl.sprite_height == 16) { // 8x16 sprites
        if (entry.attr & 0x80) { // vertical mirroring
            sy ^= 15;
        }
        sprite_addr = ((entry.tile_index << 4) & ~0x1F) | ((entry.tile_index & 0x01) << 12) | ((sy << 1) & 0x10) | (sy & 0x07);
    } else { // 8x8 sprites
        if (entry.attr & 0x80) { // vertical mirroring
            sy ^= 7;
        }
        sprite_addr = (ppu.ctrl.sprite8x8_pattern_table_selection << 12) | (entry.tile_index << 4) | (sy & 0x07);
    }

    sprite.palette_offset = 0x10 | ((entry.attr & 0x03) << 2);
    get_chr_bytes(sprite_addr, sprite.pattern_lo, sprite.pattern_hi);
    if constexpr (ChrLatch) {
        latch_chr_banks(sprite_addr | 0x08);
    }
    if (entry.attr & 0x40) { // horizontal mirroring
        u32 reversed = reverse_patterns(sprite.pattern_lo | (sprite.pattern_hi << 8));
        sprite.pattern_lo = (u8)reversed;
        sprite.pattern_hi = (u8)(reversed >> 8);
    }
    sprite.mixed_pattern = sprite.pattern_lo | sprite.pattern_hi;
}

// Without the sprite limit, the sprites past the 8 of the secondary OAM are drawn too, behind them.
// Keeps the limit where a game stacks 8 sprites at one position to hide the others.
// Real hardware doesn't fetch them, so they don't latch CHR banks.
MITE_NEVER_INLINE static u8 scanline_load_extra_sprites()
{
    update_oam_cache(emu.scan_y);
    auto sprites = Span(oam_cache.entries, oam_cache_count);
    u16 sprite_height = ppu.ctrl.sprite_height;
    auto is_on_scanline = [&](OamEntry entry) {
        return (u16)(emu.scan_y - entry.y) < sprite_height;
    };

    u32 prev_position = UINT32_MAX;
    u8 stacked = 0;
    for (auto entry : sprites) {
        if (is_on_scanline(entry)) {
            u32 position = (entry.y << 8) | entry.x;
            stacked = (position == prev_position) ? stacked + 1 : 1;
            if (stacked == 8) {
                return 8;
            }
            prev_position = position;
        }
    }

    u8 count = 0; // the first 8 are those of the secondary OAM
    for (auto entry : sprites) {
        if (is_on_scanline(entry) && 8 < ++count) {
            load_sprite<false>(entry, scanline_sprites[count - 1]);
            if (count == MAX_SCANLINE_SPRITES) {
                break;
            }
        }
    }
    return count;
}

template <bool ChrLatch>
MITE_NEVER_INLINE static void scanline_load_sprites_not_inlined()
{
    u8 count = 0;
    if (frame_hidden) {
        // only the sprite 0 hit needs a sprite
        if (ppu.secondary_oam_has_sprite0) {
            MITE_ASSERT(secondary_oam_pending == SECONDARY_OAM_PENDING_NONE && ppu.secondary_oam.entries[0].y != 0xFF);
            load_sprite<ChrLatch>(ppu.secondary_oam.entries[0], scanline_sprites[count++]);
        }
    } else {
        flush_secondary_oam();
        for (auto entry : ppu.secondary_oam.entries) {
            if (entry.y == 0xFF) {
                break;
            }
            load_sprite<ChrLatch>(entry, scanline_sprites[count++]);
        }
        if (count == 8 && !limit_sprites) [[unlikely]] {
            count = scanline_load_extra_sprites();
        }
    }

    scanline.sprite_count = count;
    scanline.has_sprite0 = ppu.secondary_oam_has_sprite0;
}

// the frequent case inline, so that it doesn't save the registers the rest needs (on ARM)
MITE_ALWAYS_INLINE static void scanline_load_sprites()
{
    if (frame_hidden && !ppu.secondary_oam_has_sprite0) {
        scanline.sprite_count = 0;
        scanline.has_sprite0 = false;
        return;
    }
    if (chr_latch) [[unlikely]] {
        scanline_load_sprites_not_inlined<true>();
    } else {
        scanline_load_sprites_not_inlined<false>();
    }
}

// The scroll's steps along the VRAM address v (and t): yyy NN YYYYY XXXXX, fine Y, nametable, coarse
// Y and coarse X.

// the next column, past the last one into the next nametable
MITE_ALWAYS_INLINE static u16 increment_coarse_x(u16 v)
{
    if ((v & 0x001F) != 0x1F) [[likely]] {
        return v + 1;
    }
    return (v & ~0x001F) ^ 0x0400;
}

// v moved by n columns (or back, if negative), as coarse X increments move it
MITE_ALWAYS_INLINE static u16 move_columns(u16 v, s32 n)
{
    // the nametable bit and coarse X, as one column of the two nametables side by side
    u32 column = (((v >> 5) & 0x20) | (v & 0x1F)) + n;
    return (u16)((v & ~0x041F) | ((column & 0x20) << 5) | (column & 0x1F));
}

// the next pixel row: after row 29 into the next nametable, while rows 30 and 31 (attributes, reached
// by scrolling there) wrap within it
MITE_ALWAYS_INLINE static u16 increment_y(u16 v)
{
    if ((v & 0x7000) != 0x7000) [[likely]] {
        return v + 0x1000; // fine Y
    }
    u16 row_start = v & ~0x73E0;
    u16 coarse_y = v & 0x03E0;
    if (coarse_y == (29 << 5)) {
        return row_start ^ 0x0800;
    }
    if (coarse_y == (31 << 5)) [[unlikely]] {
        return row_start;
    }
    return row_start | (coarse_y + 0x20);
}

// at dot 257 of a rendered line: coarse X and the horizontal nametable
MITE_ALWAYS_INLINE static u16 copy_horizontal_bits(u16 v, u16 t)
{
    return (v & ~0x041F) | (t & 0x041F);
}

// at dots 280-304 of the pre-render line: fine Y, coarse Y and the vertical nametable
MITE_ALWAYS_INLINE static u16 copy_vertical_bits(u16 v, u16 t)
{
    return (v & 0x841F) | (t & 0x7BE0);
}

// With ppu_tick_deferred(), runs the coarse X increments it deferred, up to the current dot.
static void catch_up_coarse_x()
{
    if (ppu_tick_handler != ppu_tick_deferred) {
        return;
    }
    if (coarse_x_catch_up_dot <= 256) {
        MITE_ASSERT(emu.dot <= 256);
        MITE_ASSERT(coarse_x_catch_up_dot % 8 == 0);

        // up to dot 255: ppu_tick_default() runs dot 256's increment, with the Y one
        if (emu.dot == 256 && coarse_x_catch_up_dot == 8) [[likely]] {
            ppu.v = move_columns(ppu.v, 31);
            coarse_x_catch_up_dot = 256;
        } else if (u16 last_dot = min(emu.dot, (u16)255); coarse_x_catch_up_dot <= last_dot) {
            u16 increments = (u16)((last_dot - coarse_x_catch_up_dot) / 8 + 1);
            ppu.v = move_columns(ppu.v, increments);
            coarse_x_catch_up_dot += increments * 8;
        }
    } else {
        MITE_ASSERT(256 < emu.dot);
        MITE_ASSERT(coarse_x_catch_up_dot == 328 || coarse_x_catch_up_dot == 336 || coarse_x_catch_up_dot == 344);

        if (emu.dot == 341 && coarse_x_catch_up_dot == 328) [[likely]] {
            // optimize the common case
            scanline.start_v = ppu.v;
            ppu.v = increment_coarse_x(ppu.v);
            ppu.v = increment_coarse_x(ppu.v);
            coarse_x_catch_up_dot = 344;
        } else {
            for (u16 last_dot = emu.dot; coarse_x_catch_up_dot <= last_dot; coarse_x_catch_up_dot += 8) {
                if (coarse_x_catch_up_dot == 328) {
                    scanline.start_v = ppu.v;
                }
                ppu.v = increment_coarse_x(ppu.v);
            }
        }
    }
}

// the next dot runs ppu_tick_default()
MITE_ALWAYS_INLINE static void restore_default_tick()
{
    catch_up_coarse_x();
    ppu_tick_handler = ppu_tick_default;
    first_relevant_dot_for_tick = 0;
}

static void set_needs_state_update()
{
    ppu.needs_state_update = true;
    restore_default_tick();
}

static void update_scanline_palette_v();

static void pipeline_step_until_now();
static void pipeline_stop();
static void pipeline_v_will_change();

// Before a change to what the stepped pipeline reads, it runs up to now.
MITE_ALWAYS_INLINE static void pipeline_catch_up()
{
    if (ppu.pipeline.mode == PIPELINE_STEPPED) [[unlikely]] {
        pipeline_step_until_now();
    }
}

// Before a register access reads or changes what the PPU works with, runs the work deferred up to
// the current dot.
MITE_ALWAYS_INLINE static void catch_up()
{
    pipeline_catch_up();
    if (ppu_tick_handler == ppu_tick_deferred) { // inline, for the writes of the vertical blank
        catch_up_coarse_x();
    }
}

static void update_state()
{
    MITE_ASSERT(ppu_tick_handler == ppu_tick_default);

    pipeline_catch_up();
    ppu.needs_state_update = false;

    // rendering takes a $2001 write in two steps (see rendering_enabled)
    if (ppu.prev_rendering_enabled && !ppu.rendering_enabled) {
        pipeline_stop();
    }
    ppu.prev_rendering_enabled = ppu.rendering_enabled;

    bool rendering_enabled = ppu.mask.render_background || ppu.mask.render_sprites;
    if (ppu.rendering_enabled != rendering_enabled) {
        if (!rendering_enabled) {
            flush_secondary_oam(); // before OAM becomes writable
            flush_sprite_overflow();
        }
        ppu.rendering_enabled = rendering_enabled;
        set_needs_state_update(); // for prev_rendering_enabled
    }
    update_sprite0_hit_dot_viability();

    if (ppu.pending_v_delay != 0) {
        if (--ppu.pending_v_delay == 0) {
            pipeline_v_will_change();
            set_v(ppu.pending_v);
            update_scanline_palette_v();
        } else {
            set_needs_state_update();
        }
    }

    if (ppu.need_video_ram_increment) {
        ppu.need_video_ram_increment = false;
        if (is_rendering()) {
            // the access moves v as the fetches do, with both increments at once
            pipeline_v_will_change();
            ppu.v = increment_coarse_x(ppu.v);
            ppu.v = increment_y(ppu.v);
        } else {
            set_v((ppu.v + ppu.ctrl.vram_address_increment) & 0x7FFF);
        }
        update_scanline_palette_v();
    }
}

static void update_scanline_palette_v()
{
    if (emu.dot < PPU_SCANLINE_COLORS_DOT) {
        scanline.palette_v = ppu.v;
    }
}

MITE_ALWAYS_INLINE static void update_scanline_background_pattern_table_selection()
{
    // if the next tile-loading dot is 5, start from index 2
    // if the next tile-loading dot is 13, start from index 3
    auto& selection = scanline.background_pattern_table_selection;
    if (!scanline.background_pattern_table_switched) {
        memset(selection + 2, selection[0], sizeof(selection) - 2);
        scanline.background_pattern_table_switched = true;
    }
    for (size_t i = (emu.dot + 19) / 8; i < sizeof(selection); i++) {
        selection[i] = ppu.ctrl.background_pattern_table_selection;
    }
}

// Follows the pattern table selection per tile and latches CHR banks (MMC2, MMC4), or with MMC5's
// extended attributes, does neither. It latches unconditionally: without a latching mapper, latch()
// returns at its tile check, while checking chr_latch here would slow the latching ones.
template <bool ExtAttributes>
class ScanlineBackgroundLoader final
{
public:
#if PRE_SHIFTED_TILE_CACHE
    MITE_ALWAYS_INLINE const u32* tile_words() const
    {
        return cached_tile_->words;
    }
#else
    MITE_ALWAYS_INLINE const u8* tile_colors() const
    {
        return cached_tile_->color;
    }
#endif

    // byte_offset: of the line's tiles within a word (pre-shifted cache)
    MITE_ALWAYS_INLINE void load_first_tile(u32 byte_offset)
    {
        v_ = scanline.start_v;
        attr_y_shift_ = (v_ >> 4) & 0x04;
        generation_ = tile_cache_generation;
        shift_ = byte_offset * 8;

        p_pattern_table_selection_ = scanline.background_pattern_table_selection;
        if (scanline.background_clip) {
            MITE_ASSERT(scanline.background_clip == 8);
#if !PRE_SHIFTED_TILE_CACHE
            memset(scanline_buffer, 0, 8);
#endif
            if constexpr (!ExtAttributes) {
                latch((*p_pattern_table_selection_ << 12) | (get_nametable_byte(v_, scanline.nametable_layout) << 4) | (v_ >> 12) | 0x08);
            }
            v_ = increment_coarse_x(v_);
            p_pattern_table_selection_++;
        }

        pattern_base_addr_ = (*p_pattern_table_selection_ << 12) | (v_ >> 12);

        load_nametable_pointers();
        cached_tile_ = &tile_cache[*p_tile_index_ % TILE_CACHE_SIZE];
        load_cached_tile();
        if constexpr (!ExtAttributes) {
            latch(pattern_base_addr_ | (*p_tile_index_ << 4) | 0x08);
        }
    }

    MITE_ALWAYS_INLINE void load_next_tile()
    {
        // incremental update is possible if the pattern table and nametable haven't changed
        bool can_update = true;
        if constexpr (!ExtAttributes) {
            u8 prev_pattern_table_selection = *p_pattern_table_selection_;
            if (prev_pattern_table_selection != *++p_pattern_table_selection_) [[unlikely]] {
                pattern_base_addr_ = (*p_pattern_table_selection_ << 12) | (v_ >> 12);
                generation_ = invalidate_tile_cache();
                can_update = false;
            }
        }
        // increment coarse X, switching table if necessary
        v_++;
        if (!(v_ & 0x1F)) [[unlikely]] {
            v_ = ((v_ - 1) & ~0x001F) ^ 0x0400;
            can_update = false;
        }

        if (can_update) [[likely]] {
            p_tile_index_++;
            if constexpr (!ExtAttributes) {
                if (!(v_ & 0x03)) [[unlikely]] {
                    // every four consecutive tiles share the attribute byte
                    attr_ = (*++p_attr_ >> attr_y_shift_) << TILE_ATTR_SHIFT;
                }
            }
        } else {
            load_nametable_pointers();
        }

        cached_tile_ = &tile_cache[*p_tile_index_ % TILE_CACHE_SIZE];
        u32 tag = this->tag();
        u32 tag_diff = cached_tile_->tag ^ tag;
        if (tag_diff != 0) [[unlikely]] {
            if (!(tag_diff & ~TILE_TAG_PALETTE_MASK)) {
                set_palette(*cached_tile_, tag, shift_);
            } else {
                load_cached_tile();
                if constexpr (!ExtAttributes) {
                    // only a miss can change a latch: changing invalidates the cache, and a hit was latched when loaded
                    latch(pattern_base_addr_ | (*p_tile_index_ << 4) | 0x08);
                }
            }
        }
    }

private:
    // a latch change invalidates the cache
    MITE_ALWAYS_INLINE void latch(u16 addr)
    {
        latch_chr_banks(addr);
        generation_ = tile_cache_generation;
    }

    MITE_ALWAYS_INLINE void load_nametable_pointers()
    {
        const u8* page = nametable_page(v_, scanline.nametable_layout);
        p_tile_index_ = page + (v_ & 0x03FF);
        if constexpr (ExtAttributes) {
            ext_attr_offset_ = reinterpret_cast<uintptr_t>(ext_attributes.data) - reinterpret_cast<uintptr_t>(page);
        } else {
            p_attr_ = page + tile_attribute_offset(v_);
            attr_ = (*p_attr_ >> attr_y_shift_) << TILE_ATTR_SHIFT;
        }
    }

    // the tile's byte of ExRAM
    MITE_ALWAYS_INLINE u8 ext_attr() const
    {
        return *reinterpret_cast<const u8*>(reinterpret_cast<uintptr_t>(p_tile_index_) + ext_attr_offset_);
    }

    MITE_ALWAYS_INLINE u32 tag() const
    {
        u32 tag = generation_ | *p_tile_index_;
        if constexpr (ExtAttributes) {
            return tag | (ext_attr() << 8);
        } else {
            return tag | ((attr_ >> (v_ & 0x02)) & TILE_TAG_PALETTE_MASK);
        }
    }

    MITE_ALWAYS_INLINE void load_cached_tile()
    {
        u16 pattern_addr = pattern_base_addr_ | (*p_tile_index_ << 4);
        u8 pattern_lo, pattern_hi;
        if constexpr (ExtAttributes) {
            get_ext_chr_bytes(ext_attr(), pattern_addr, pattern_lo, pattern_hi);
        } else {
            get_bg_chr_bytes(pattern_addr, pattern_lo, pattern_hi);
        }
        set(*cached_tile_, pattern_lo, pattern_hi, tag(), shift_);
    }

    u8* p_pattern_table_selection_;
    const u8* p_tile_index_;
    const u8* p_attr_;
    uintptr_t ext_attr_offset_; // from the nametable page to ExRAM
    u32 v_;
    u32 pattern_base_addr_;
    u32 attr_y_shift_;
    u32 attr_; // the palette offsets of the attribute's left and right tiles, << TILE_ATTR_SHIFT
    u32 generation_; // tile_cache_generation, which byte stores would otherwise reload
    u32 shift_; // 8 times the line's byte offset within a word (pre-shifted cache)
    CachedTileSliver* cached_tile_;
};

template <bool ExtAttributes>
MITE_NEVER_INLINE void draw_scanline_background_t()
{
    // the first tile, partly hidden by the fine X scroll or the clip, starts at x
    s32 x = scanline.background_clip - scanline.background_fine_x;
    ScanlineBackgroundLoader<ExtAttributes> loader;
    loader.load_first_tile(x & 3);

#if PRE_SHIFTED_TILE_CACHE
    // from the whole buffer, as the first tile may start in the left margin
    u8* pixels = reinterpret_cast<u8*>(&scanline_buffer_with_margins) + sizeof(scanline_buffer_with_margins.left_margin);
    u8* dst = pixels + (x & ~3);
    u32 spill = 0; // the previous tile's last word
    while (true) {
        u32 w0, w1, w2;
        mem_load3_words(loader.tile_words(), w0, w1, w2);
        u32 word = w0 | spill;
        memcpy(std::assume_aligned<4>(dst), &word, 4);
        memcpy(std::assume_aligned<4>(dst + 4), &w1, 4);
        spill = w2;
        dst += 8;
        if (pixels + 256 <= dst) {
            break;
        }
        loader.load_next_tile();
    }

    if (scanline.background_clip) {
        u32 zero = 0;
        memcpy(scanline_buffer, &zero, 4);
        memcpy(scanline_buffer + 4, &zero, 4);
    }
#else
    while (true) {
        memcpy(scanline_buffer + x, loader.tile_colors(), 8);
        x += 8;
        if (248 < x) {
            break;
        }
        loader.load_next_tile();
    }

    if (x != 256) {
        // draw partial tile on the right side
        loader.load_next_tile();
        auto tile_colors = loader.tile_colors();
        u8 i = 0;
        do {
            scanline_buffer[x++] = tile_colors[i++];
        } while (x != 256);
    }
#endif

    if constexpr (!ExtAttributes) {
        // the hardware reads up to the 34th tile (for the latches)
        for (u8 i = (scanline.background_fine_x == 0) ? 2 : 1; i != 0; i--) {
            loader.load_next_tile();
        }
    }
}

// The lines of a tile row read the same nametable and attribute bytes, so they draw the same few
// distinct tiles at the same positions, each at its own fine Y. The plan, made when a line's bytes
// differ from the previous plan's, lists them for the common background (one pattern table, no CHR
// latch or extended attributes).
static MITE_HOT_BSS_ALONE struct
{
    u32 key; // start_v's coarse X, coarse Y and nametable, plus 1: 0 is no plan yet
    // the tile rows of start_v's nametable and the next one, then their attribute rows
    alignas(4) u8 nametable_bytes[80];
    u32 slot_palettes[33]; // the palette offset in each byte
    u16 tile_slots[33]; // byte offsets into background_slots, from coarse X
    u8 slot_tiles[33];
    u8 slot_count;
} background_row_plan;
// tile index to the palette in bits 6-7 and slot + 1 below while planning, else 0
static MITE_HOT_BSS_ALONE u8 background_slot_map[256];

// a tile of the plan, decoded for the current line as in the tile cache
struct BackgroundSlot final
{
#if PRE_SHIFTED_TILE_CACHE
    u32 words[3];
#else
    alignas(4) u8 color[8];
#endif
};
static MITE_HOT_BSS_ALONE BackgroundSlot background_slots[33];

MITE_NEVER_INLINE static void plan_background_row(u32 v, const u8* const (&rows)[4])
{
    auto& plan = background_row_plan;
    plan.key = (v & 0x0FFF) + 1;
    // by words: memcpy would copy a byte at a time on RISC-V and the M0+
    auto copy_words = [](u8* dst, const u8* src, u32 size) MITE_LAMBDA_ALWAYS_INLINE {
        for (u32 i = 0; i < size; i += 4) {
            memcpy(std::assume_aligned<4>(dst + i), std::assume_aligned<4>(src + i), 4);
        }
    };
    copy_words(plan.nametable_bytes, rows[0], 32);
    copy_words(plan.nametable_bytes + 32, rows[1], 32);
    copy_words(plan.nametable_bytes + 64, rows[2], 8);
    copy_words(plan.nametable_bytes + 72, rows[3], 8);

    // columns 0-31 are in the first nametable, 32-63 in the next one
    const u8* tiles = plan.nametable_bytes;
    const u8* attrs = plan.nametable_bytes + 64;
    u32 attr_y_shift = (v >> 4) & 0x04;
    auto palette = [&](u32 column) MITE_LAMBDA_ALWAYS_INLINE {
        return ((attrs[column >> 2] >> ((column & 0x02) | attr_y_shift)) & 0x03) << 6;
    };
    u32 slot_count = 0;
    u16* p_tile_slot = plan.tile_slots;
    auto add_tile = [&](u32 column, u32 palette) MITE_LAMBDA_ALWAYS_INLINE {
        u8 tile = tiles[column];
        u32 entry = background_slot_map[tile] ^ palette;
        if (entry - 1 >= 0x3F) [[unlikely]] { // not mapped, or with another palette
            plan.slot_tiles[slot_count] = tile;
            plan.slot_palettes[slot_count] = (palette >> 4) * 0x01010101u;
            entry = ++slot_count;
            background_slot_map[tile] = (u8)(palette | entry);
        }
        *p_tile_slot++ = (u16)((entry - 1) * sizeof(BackgroundSlot));
    };

    // the 33 columns are a single one and 16 pairs sharing an attribute quadrant
    u32 column = v & 0x1F;
    bool odd = column & 0x01;
    if (odd) {
        add_tile(column, palette(column));
        column++;
    }
    for (u32 end = column + 32; column != end; column += 2) {
        u32 pair_palette = palette(column);
        add_tile(column, pair_palette);
        add_tile(column + 1, pair_palette);
    }
    if (!odd) {
        add_tile(column, palette(column));
    }
    plan.slot_count = (u8)slot_count;
    for (u32 i = 0; i < slot_count; i++) {
        background_slot_map[plan.slot_tiles[i]] = 0;
    }
}

MITE_NEVER_INLINE static void draw_scanline_background_from_row_plan()
{
    auto& plan = background_row_plan;
    u32 v = scanline.start_v;
    const u8* page = nametable_page(v, scanline.nametable_layout);
    const u8* next_page = nametable_page(v ^ 0x0400, scanline.nametable_layout);
    u32 tile_row = v & 0x03E0;
    u32 attr_row = 0x03C0 | ((v >> 4) & 0x38);
    const u8* const rows[4] = {page + tile_row, next_page + tile_row, page + attr_row, next_page + attr_row};

    auto load = [](const u8* p) MITE_LAMBDA_ALWAYS_INLINE {
        u32 word;
        memcpy(&word, std::assume_aligned<4>(p), 4);
        return word;
    };
    u32 diff = ((v & 0x0FFF) + 1) ^ plan.key;
    for (u32 i = 0; i < 32; i += 4) {
        diff |= (load(rows[0] + i) ^ load(plan.nametable_bytes + i)) | (load(rows[1] + i) ^ load(plan.nametable_bytes + 32 + i));
    }
    for (u32 i = 0; i < 8; i += 4) {
        diff |= (load(rows[2] + i) ^ load(plan.nametable_bytes + 64 + i)) | (load(rows[3] + i) ^ load(plan.nametable_bytes + 72 + i));
    }
    if (diff != 0) [[unlikely]] {
        plan_background_row(v, rows);
    }

    // the first tile, partly hidden by the fine X scroll, starts at x
    s32 x = -(s32)scanline.background_fine_x;
    u32 pattern_base_addr = (scanline.background_pattern_table_selection[0] << 12) | (v >> 12);
    for (u32 i = 0; i < plan.slot_count; i++) {
        u8 pattern_lo, pattern_hi;
        get_bg_chr_bytes(pattern_base_addr | (plan.slot_tiles[i] << 4), pattern_lo, pattern_hi);
        u32 left, right;
        pattern_pixel_words(pattern_lo, pattern_hi, plan.slot_palettes[i], left, right);
#if PRE_SHIFTED_TILE_CACHE
        shift_tile_words(background_slots[i].words, left, right, (x & 3) * 8);
#else
        memcpy(background_slots[i].color, &left, 4);
        memcpy(background_slots[i].color + 4, &right, 4);
#endif
    }

    // from the whole buffer, as the first tile may start in the left margin
    u8* pixels = reinterpret_cast<u8*>(&scanline_buffer_with_margins) + sizeof(scanline_buffer_with_margins.left_margin);
    const u16* p_tile_slot = plan.tile_slots;
    auto next_slot = [&]() MITE_LAMBDA_ALWAYS_INLINE -> const BackgroundSlot& {
        return *reinterpret_cast<const BackgroundSlot*>(reinterpret_cast<const u8*>(background_slots) + *p_tile_slot++);
    };
#if PRE_SHIFTED_TILE_CACHE
    u8* dst = pixels + (x & ~3);
    u32 spill = 0; // the previous tile's last word
    while (true) {
        u32 w0, w1, w2;
        mem_load3_words(next_slot().words, w0, w1, w2);
        u32 word = w0 | spill;
        memcpy(std::assume_aligned<4>(dst), &word, 4);
        memcpy(std::assume_aligned<4>(dst + 4), &w1, 4);
        spill = w2;
        dst += 8;
        if (pixels + 256 <= dst) {
            break;
        }
    }
#else
    // the last tile may overflow into the right margin
    for (u8* dst = pixels + x; dst < pixels + 256; dst += 8) {
        memcpy(dst, next_slot().color, 8);
    }
#endif

    if (scanline.background_clip) {
        u32 zero = 0;
        memcpy(scanline_buffer, &zero, 4);
        memcpy(scanline_buffer + 4, &zero, 4);
    }
}

// MMC2 and MMC4 take the per-tile path on every line, which reads the whole selection
static void draw_scanline_background_with_chr_latch()
{
    if (!scanline.background_pattern_table_switched) {
        auto& selection = scanline.background_pattern_table_selection;
        memset(selection + 2, selection[0], sizeof(selection) - 2);
    }
    draw_scanline_background_t<false>();
}

MITE_NEVER_INLINE static void draw_scanline_sprites()
{
    MITE_ASSERT(scanline.sprite_clip == 0 || scanline.sprite_clip == 8);

    if (scanline.sprite_clip == 8) {
        u32 locked = 0x01010101;
        memcpy(scanline_sprite_pixel_lock, &locked, 4);
        memcpy(scanline_sprite_pixel_lock + 4, &locked, 4);
    }

    // a copy, not auto&: the u8 stores to the pixel lock and buffer may alias a reference, forcing reloads
    for (auto sprite : Span<const ScanlineSprite>(scanline_sprites, scanline.sprite_count)) {
        if (!sprite.mixed_pattern) [[unlikely]] {
            continue;
        }
        u32 x = sprite.x;
        if (248 < x) [[unlikely]] {
            sprite.mixed_pattern &= 0xFF << (x - 248); // clip at the right edge
        }
        auto draw_pixel = [&](u32 i) MITE_LAMBDA_ALWAYS_INLINE {
            u8 shift = 7 - i;
            u32 dot = x + i;
            if ((sprite.mixed_pattern & (1 << shift)) && !scanline_sprite_pixel_lock[dot]) [[likely]] {
                scanline_sprite_pixel_lock[dot] = true;
                if (!(sprite.background_has_priority && (scanline_buffer[dot] & 0x03))) [[likely]] {
                    scanline_buffer[dot] = sprite.palette_offset | pixel_pattern(sprite.pattern_lo, sprite.pattern_hi, shift);
                }
            }
        };
        draw_pixel(0);
        draw_pixel(1);
        draw_pixel(2);
        draw_pixel(3);
        draw_pixel(4);
        draw_pixel(5);
        draw_pixel(6);
        draw_pixel(7);
    }

    mem_zero_aligned4(scanline_sprite_pixel_lock);
}

MITE_ALWAYS_INLINE static void draw_scanline_background()
{
    if (chr_latch) [[unlikely]] {
        draw_scanline_background_with_chr_latch();
    } else if (ext_attributes.data) [[unlikely]] {
        draw_scanline_background_t<true>(); // ignores the pattern table selection
    } else if (scanline.background_pattern_table_switched) [[unlikely]] {
        draw_scanline_background_t<false>();
    } else {
        draw_scanline_background_from_row_plan();
    }
}

// MMC5's vertical split: the MMC5 counts a line's tile fetches, so the split's columns stay at the
// same place on the screen, moved only by the fine X scroll. Returns the ExRAM offset of the tile
// at a column (0-33, by fetch) of visible line y, or -1 outside the split.
static s32 vertical_split_tile(u16 y, u32 column)
{
    const auto& split = vertical_split;
    u32 threshold = split.mode & 0x1F;
    bool in_split = (split.mode & 0x40) ? threshold <= column : column < threshold;
    // the 34th fetch never shows; the MMC5 sees the frame start after the first line's first three fetches
    if (!in_split || 32 < column || (y == 0 && column < 3)) {
        return -1;
    }
    // its own vertical scroll, which wraps like the PPU's: values 240-255 show the attributes as tiles
    u32 split_y = split.scroll + y;
    if (split.scroll < 240) {
        split_y = (split_y < 240) ? split_y : split_y - 240;
    } else {
        split_y &= 0xFF;
    }
    return (s32)(((split_y >> 3) << 5) | column);
}

// the palette offset of a split tile
static u8 vertical_split_palette(u32 tile)
{
    u8 attr = vertical_split.exram[0x03C0 | ((tile >> 4) & 0x38) | ((tile & 0x1F) >> 2)];
    return (u8)(((attr >> (((tile >> 4) & 0x04) | (tile & 0x02))) & 0x03) << 2);
}

// a split tile's pattern bytes, for the low 12 bits of addr: the fine Y is the PPU's (CL boards, as in all known games)
static const u8* vertical_split_pattern(u16 addr)
{
    return vertical_split.chr_data + (addr & 0x0FFF);
}

// the split over the background
MITE_NEVER_INLINE static void draw_scanline_vertical_split()
{
    // from the whole buffer, as the first and last columns may overflow into the margins
    u8* pixels = reinterpret_cast<u8*>(&scanline_buffer_with_margins) + sizeof(scanline_buffer_with_margins.left_margin);
    for (u32 column = 0; column <= 32; column++) {
        s32 tile = vertical_split_tile(emu.scan_y, column);
        if (tile < 0) {
            continue;
        }
        const u8* pattern = vertical_split_pattern((vertical_split.exram[tile] << 4) | (scanline.start_v >> 12));
        u32 left, right;
        pattern_pixel_words(pattern[0], pattern[8], vertical_split_palette(tile) * 0x01010101u, left, right);
        u8* dst = pixels + column * 8 - scanline.background_fine_x;
        memcpy(dst, &left, 4);
        memcpy(dst + 4, &right, 4);
    }

    if (scanline.background_clip) {
        u32 zero = 0;
        memcpy(scanline_buffer, &zero, 4);
        memcpy(scanline_buffer + 4, &zero, 4);
    }
}

// draws into scanline_buffer, returns whether it may hold sprite pixels
static bool compose_scanline()
{
    if (scanline.background_clip != 256) {
        draw_scanline_background();
        if (vertical_split.exram) [[unlikely]] {
            draw_scanline_vertical_split();
        }
    } else {
        mem_zero_aligned4(scanline_buffer);
    }
    if (scanline.stepped_from != scanline.stepped_to) [[unlikely]] {
        memcpy(scanline_buffer + scanline.stepped_from, scanline_drawn + scanline.stepped_from, scanline.stepped_to - scanline.stepped_from);
    }
    if (scanline.sprite_clip != 256 && scanline.sprite_count != 0) {
        draw_scanline_sprites();
        return true;
    }
    return false;
}

// kept_x: the pixels before it are drawn, in scanline_drawn
static void draw_scanline(u16 kept_x)
{
    Scanline* dst = emu_get_scanline();
    // with a CHR latch, hidden frames still make the pattern reads: sprites load as usual, and the background is drawn
    frame_hidden = dst == nullptr && !chr_latch;
    if (dst == nullptr) {
        if (chr_latch && scanline.background_clip != 256) {
            draw_scanline_background();
        }
        return;
    }

    if (scanline.background_clip == 256 && scanline.sprite_clip == 256 && kept_x == 0 && scanline.stepped_from == scanline.stepped_to && (scanline.palette_v & 0x3F00) == 0x3F00) {
        // While not rendering, if the low 14 bits of V point into palette RAM ($3F00-$3FFF), then
        // the PPU will continuously draw the color at that address, overriding the backdrop color.
        palette_decoder_fill(scanline.palette_v & 0x1F, dst, scanline.color_mask);
        return;
    }

    bool sprites = compose_scanline();
    if (kept_x != 0) [[unlikely]] {
        memcpy(scanline_buffer, scanline_drawn, kept_x);
        sprites = true; // the kept pixels may have some
    }
    palette_decoder_transform(scanline_buffer, dst, scanline.color_mask, sprites);
}

// between the snapshot at dot 1 and the drawing
MITE_ALWAYS_INLINE static bool scanline_is_being_drawn()
{
    return emu.scan_y < 240 && (u16)(emu.dot - 1) < 255 && scanline.drawn_x != 256;
}

// Before a change to what the scanline is drawn with, from pixel x on, draws the pixels before x
// as they were (from 256, the whole scanline). Returns whether the change applies to the rest of
// the scanline: drawing ahead with a CHR latch would latch early, so its changes wait for the next.
MITE_NEVER_INLINE static bool draw_scanline_until(u16 x)
{
    if (!scanline_is_being_drawn()) {
        return false;
    }
    if (256 <= x) {
        u16 kept_x = scanline.drawn_x;
        scanline.drawn_x = 256; // first, as drawing may switch banks (CHR latch)
        draw_scanline(kept_x);
        return false;
    }
    if (chr_latch) {
        return false;
    }
    u16 drawn_x = scanline.drawn_x;
    if (drawn_x < x && (!frame_hidden || emu.scan_y == 0)) {
        compose_scanline();
        memcpy(scanline_drawn + drawn_x, scanline_buffer + drawn_x, x - drawn_x);
        scanline.drawn_x = x;
        invalidate_tile_cache(); // for a new fine X or fine Y
    }
    return true;
}

//
// background pipeline (see PipelineMode)
//

static constexpr u32 PIPELINE_NEXT_FRAME = UINT32_MAX; // regular_from: the pre-render line's dot 1

// a dot's place among the frame's fetches, which start on the pre-render line
MITE_ALWAYS_INLINE static u32 pipeline_position(u16 y, u16 dot)
{
    return (y == 261 ? 0u : y + 1u) * 341 + dot;
}

MITE_ALWAYS_INLINE static u16 previous_line(u16 y)
{
    return (y == 0) ? 261 : y - 1;
}

// whether the fetches from this dot show: those of the visible lines up to their last pixel, and
// the prefetches for them
MITE_ALWAYS_INLINE static bool pipeline_shows(u16 y, u16 dot)
{
    return (y < 240 && (dot < 256 || 321 <= dot)) || (y == 261 && 321 <= dot);
}

// the background pixel of dot (1-256), from the shift registers
MITE_ALWAYS_INLINE static u8 pipeline_pixel(u16 dot, u16 v)
{
    const auto& p = ppu.pipeline;
    if (!ppu.rendering_enabled && (v & 0x3F00) == 0x3F00) {
        return v & 0x1F; // as when rendering is disabled
    }
    u32 fine_x = ppu.background_fine_x;
    u32 color = 0;
    if (ppu.mask.background_clip < dot) {
        color = (((u32)p.low_shift << fine_x >> 15) & 0x01) | (((u32)p.high_shift << fine_x >> 14) & 0x02);
    }
    // the shift registers hold two tiles
    u8 palette = (fine_x + ((dot - 1) & 0x07) < 8) ? p.previous_palette : p.current_palette;
    return (u8)(palette | color);
}

// split_tile: see vertical_split_tile()
MITE_ALWAYS_INLINE static u8 pipeline_pattern_byte(u16 addr, s32 split_tile)
{
    if (split_tile >= 0) [[unlikely]] {
        return *vertical_split_pattern(addr);
    }
    if (ext_attributes.data) [[unlikely]] {
        return ext_attributes.chr_data[((ppu.pipeline.tile_ext_attr & ext_attributes.chr_bank_mask) << 12) | (addr & 0x0FFF)];
    }
    return chr_bg_data[(addr >> 10) & 0x07][addr & 0x03FF];
}

// The fetches are regular from after this dot (a tile's last): the drawing takes over.
MITE_NEVER_INLINE static void pipeline_hand_over(u16 y, u16 dot, u16 v)
{
    auto& p = ppu.pipeline;
    p.mode = PIPELINE_REGULAR;
    p.regular_from = pipeline_position(y, dot + 1);
    if (dot <= 256) {
        scanline.stepped_to = dot;
        if (dot < 256) {
            // the pixels from dot on show the tiles from two before v, as the line's first two are prefetched
            scanline.start_v = move_columns(v, -(2 + dot / 8));
            invalidate_tile_cache(); // for a new fine Y
        }
    }
}

// The ExRAM tile that MMC5's vertical split fetches instead of the one fetched at dot of line y
// (within 1-336), or -1
MITE_NEVER_INLINE static s32 pipeline_split_tile(u16 y, u16 dot)
{
    u16 line = (dot <= 256) ? y : ((y == 261) ? 0 : y + 1); // the prefetch is for the next line
    if (240 <= line) {
        return -1;
    }
    return vertical_split_tile(line, (dot <= 256) ? (dot - 1) / 8 + 2 : (dot - 321) / 8);
}

// Runs the dots from-to of line y, within 1-256 or 321-340, with V at v. Stepped, it draws their
// pixels, and returns false once it hands over to the drawing.
MITE_NEVER_INLINE static bool pipeline_run(u16 y, u16 from, u16 to, u16& v, bool stepped)
{
    auto& p = ppu.pipeline;
    bool draws = stepped && y < 240 && to <= 256;
    for (u16 dot = from; dot <= to; dot++) {
        if (draws) {
            scanline_drawn[dot - 1] = pipeline_pixel(dot, v);
        }
        if (336 < dot) {
            // unused fetches, which leave the tile index as the pattern address
            if ((dot & 0x01) && ppu.rendering_enabled) {
                p.tile_addr = get_nametable_byte(v, emu.nametable_layout);
            }
            continue;
        }
        if (!ppu.prev_rendering_enabled) {
            p.clean_dots = 0;
            continue;
        }
        p.low_shift <<= 1;
        p.high_shift = (u16)((p.high_shift << 1) | 0x01);
        if (p.clean_dots != 255) {
            p.clean_dots++;
        }
        s32 split_tile = -1;
        if (vertical_split.exram && (dot & 0x01)) [[unlikely]] {
            split_tile = pipeline_split_tile(y, dot);
        }
        switch (dot & 0x07) {
        case 0:
            v = increment_coarse_x(v);
            p.low_shift = (u16)((p.low_shift & 0xFF00) | p.tile_low);
            p.high_shift = (u16)((p.high_shift & 0xFF00) | p.tile_high);
            p.previous_palette = p.current_palette;
            p.current_palette = p.tile_palette;
            // two clean tiles in the shift registers
            if (stepped && 16 <= p.clean_dots && (dot <= 256 || dot == 336)) {
                pipeline_hand_over(y, dot, v);
                return false;
            }
            break;
        case 1: {
            u8 tile_index = get_nametable_byte(v, emu.nametable_layout);
            if (split_tile >= 0) [[unlikely]] {
                tile_index = vertical_split.exram[split_tile];
            }
            p.tile_addr = (u16)((ppu.ctrl.background_pattern_table_selection << 12) | (tile_index << 4) | (v >> 12));
            if (ext_attributes.data) [[unlikely]] {
                p.tile_ext_attr = ext_attributes.data[v & 0x03FF];
            }
            break;
        }
        case 3:
            if (split_tile >= 0) [[unlikely]] {
                p.tile_palette = vertical_split_palette(split_tile);
            } else if (ext_attributes.data) [[unlikely]] {
                p.tile_palette = (u8)((p.tile_ext_attr >> 6) << 2);
            } else {
                u8 attr = get_nametable_byte((v & 0x0C00) | tile_attribute_offset(v), emu.nametable_layout);
                p.tile_palette = (u8)(((attr >> (((v >> 4) & 0x04) | (v & 0x02))) & 0x03) << 2);
            }
            break;
        case 5:
            p.tile_low = pipeline_pattern_byte(p.tile_addr, split_tile);
            break;
        case 7:
            p.tile_high = pipeline_pattern_byte(p.tile_addr + 8, split_tile);
            break;
        }
    }
    if (draws) {
        scanline.stepped_to = to;
    }
    return true;
}

// Stepped, runs the dots up to and with the current one. They run before anything they read
// changes (V other than by fetching, the registers, the banks), so V only moved by their increments.
MITE_NEVER_INLINE static void pipeline_step_until_now()
{
    catch_up_coarse_x();
    auto& p = ppu.pipeline;
    u16 y = emu.scan_y;
    u16 dot = emu.dot;
    if (dot == 0) {
        y = previous_line(y);
        dot = 340;
    }
    u16 from_y = p.y;
    u16 from = p.dot;
    if (340 < from) {
        from_y = (from_y == 261) ? 0 : from_y + 1;
        from = 1;
    }
    p.y = y;
    p.dot = dot + 1;
    if (pipeline_position(y, dot) < pipeline_position(from_y, from)) {
        return;
    }
    // Lines meet at the prefetch, and dot 256 runs before drawing (and before its increments). So
    // the dots to run are the prefetch, then dots up to 256, either of them, or both in that order.
    bool prefetch = from_y != y || 256 < from;
    if (prefetch) {
        from = max(from, (u16)321);
    }
    MITE_ASSERT(from_y == y || (from_y == previous_line(y) && dot <= 256));
    MITE_ASSERT(prefetch || dot <= 256);
    u32 increments = 0;
    if (ppu.prev_rendering_enabled) {
        if (prefetch) {
            u16 last = (from_y == y) ? dot : 340;
            increments = (from <= 328 && 328 <= last) + (from <= 336 && 336 <= last);
        }
        if (dot <= 256) {
            increments += min(dot, (u16)255) / 8 - (prefetch ? 0 : (from - 1) / 8);
        }
    }
    u16 v = move_columns(ppu.v, -(s32)increments);
    if (prefetch) {
        if (!pipeline_run(from_y, from, (from_y == y) ? dot : 340, v, true)) {
            return;
        }
        from = 1;
    }
    if (from_y != y || dot <= 256) {
        pipeline_run(y, from, dot, v, true);
    }
}

// Regular, makes the state explicit at the current dot: it comes from the fetches of the current
// tile and the two before, since regular_from.
MITE_NEVER_INLINE static void pipeline_reconstruct()
{
    catch_up_coarse_x();
    auto& p = ppu.pipeline;
    // the last dot with fetches
    u16 y = emu.scan_y;
    u16 dot = emu.dot;
    if (240 <= y && y <= 260) {
        y = 239;
        dot = 340;
    } else if (dot == 0) {
        y = previous_line(y);
        dot = 340;
    } else if (256 < dot && dot < 321) {
        dot = 256;
    }
    if (y == 261 && dot <= 256) {
        return; // fetches along an address that isn't followed, before the prefetch replaces them
    }
    // where the fetches start, and V at the first prefetched tile: the line's start_v (set at dot 328)
    u16 from_y = y;
    u16 from;
    u16 first_v = scanline.start_v;
    if (dot <= 256) {
        u16 tile = (dot - 1) / 8; // the one fetched two before dot's
        if (tile < 2) {
            from_y = previous_line(y);
            from = 321 + tile * 8;
        } else {
            from = (tile - 2) * 8 + 1;
        }
    } else {
        from = 321;
        if (emu.scan_y == y && emu.dot < 328) {
            first_v = ppu.v;
        }
    }
    u32 position = pipeline_position(y, dot);
    if (pipeline_position(from_y, from) < p.regular_from) {
        if (position < p.regular_from) {
            return;
        }
        u32 line = p.regular_from / 341;
        from_y = (line == 0) ? 261 : (u16)(line - 1);
        from = (u16)(p.regular_from % 341);
        if (256 < from && from < 321) {
            from = 321;
        }
    }
    bool prefetch = 321 <= from;
    u16 v = move_columns(first_v, prefetch ? (from - 321) / 8 : 2 + (from - 1) / 8);
    if (prefetch) {
        pipeline_run(from_y, from, (from_y == y) ? dot : 340, v, false);
        from = 1;
    }
    if (from_y != y || !prefetch) {
        pipeline_run(y, from, dot, v, false);
    }
}

// From the current dot on, the pipeline runs dot by dot.
MITE_NEVER_INLINE static void pipeline_step_from_now()
{
    auto& p = ppu.pipeline;
    if (chr_latch) {
        // drawing ahead would latch early: the drawing assumes regular fetches
        p.mode = PIPELINE_REGULAR;
        p.regular_from = pipeline_position(emu.scan_y, emu.dot + 1);
        return;
    }
    if (p.mode == PIPELINE_REGULAR) {
        pipeline_reconstruct();
    }
    p.mode = PIPELINE_STEPPED;
    p.clean_dots = 0;
    p.y = emu.scan_y;
    p.dot = emu.dot + 1;
    if (emu.scan_y < 240 && emu.dot < 256) {
        draw_scanline_until(emu.dot);
        scanline.stepped_from = emu.dot;
        scanline.stepped_to = emu.dot;
    }
}

// before V changes other than by fetching
MITE_NEVER_INLINE static void pipeline_v_will_change()
{
    auto& p = ppu.pipeline;
    if (p.mode == PIPELINE_STEPPED) {
        p.clean_dots = 0;
    } else if (p.mode == PIPELINE_REGULAR && ppu.prev_rendering_enabled && pipeline_shows(emu.scan_y, emu.dot)) {
        pipeline_step_from_now();
    }
}

// before rendering stops: the state stays as the fetches leave it
MITE_NEVER_INLINE static void pipeline_stop()
{
    auto& p = ppu.pipeline;
    if (p.mode == PIPELINE_REGULAR) {
        pipeline_reconstruct();
    }
    p.mode = PIPELINE_STOPPED;
}

// Rendering resumes, with the fetches from 3 dots on: from the state they left, unless a
// prefetch replaces it before it shows.
MITE_NEVER_INLINE static void pipeline_resume()
{
    auto& p = ppu.pipeline;
    u16 y = emu.scan_y;
    u16 first = emu.dot + 3;
    if (pipeline_shows(y, emu.dot) || pipeline_shows(y, first)) {
        pipeline_step_from_now();
        return;
    }
    p.mode = PIPELINE_REGULAR;
    p.regular_from = (240 <= y && y <= 260) ? PIPELINE_NEXT_FRAME : pipeline_position(y, (first <= 256) ? first : 321);
}

// After the visible lines, the state is made explicit, as positions start over with the next frame.
MITE_NEVER_INLINE static void pipeline_end_frame()
{
    auto& p = ppu.pipeline;
    pipeline_catch_up(); // may hand over
    if (p.mode == PIPELINE_REGULAR) {
        pipeline_reconstruct();
    }
    if (p.mode != PIPELINE_STOPPED) {
        p.mode = PIPELINE_REGULAR;
        p.regular_from = PIPELINE_NEXT_FRAME;
    }
}

// Before a change to what the background's fetches read, from the dot first_read of a tile's 8 (1: the
// nametable byte, 5: the pattern).
static void draw_scanline_early(u8 first_read, const u8* const* new_bg_data = nullptr)
{
    auto& p = ppu.pipeline;
    pipeline_catch_up();
    if (p.mode == PIPELINE_STEPPED) {
        p.clean_dots = 0; // its fetches read the banks as they change: the drawing takes over two tiles later
        return;
    }
    auto background_banks_change = [new_bg_data](u8 first, u8 count) {
        return new_bg_data == nullptr || memcmp(chr_bg_data + first, new_bg_data + first, count * sizeof(*new_bg_data)) != 0;
    };
    // Tiles fetched before the change show after it, from the shift registers: the fetches run dot by
    // dot, so that each reads what it saw (redrawing those tiles would read what comes after).
    bool steps = ppu.prev_rendering_enabled && !chr_latch;
    if (320 < emu.dot || emu.dot == 0) {
        // the next line's first two tiles
        if (steps && pipeline_shows(emu.scan_y, emu.dot) && background_banks_change(ppu.ctrl.background_pattern_table_selection * 4, 4)) {
            pipeline_step_from_now();
        }
        return;
    }
    // The first tile fetched after the change is drawn from x (tiles 0 and 1 were fetched on the
    // previous scanline, see background_pattern_table_selection). Without fine X scrolling, the 33rd
    // fetch goes unused.
    u16 x = (emu.dot + 15) / 8 * 8 - scanline.background_fine_x;
    if (first_read <= ((emu.dot - 1) & 0x07) + 1) {
        x += 8; // the tile being fetched has read the old
    }
    if (x < 256) {
        u8 first = scanline.background_pattern_table_switched ? 0 : scanline.background_pattern_table_selection[0] * 4;
        if (scanline.background_clip == 256 || !background_banks_change(first, scanline.background_pattern_table_switched ? 8 : 4)) {
            return;
        }
        if (steps && scanline_is_being_drawn()) {
            pipeline_step_from_now();
            return;
        }
    }
    draw_scanline_until(x);
}

// For sprite 0 hits: the pattern bits of the split tile at pixel x of the current line, ORed, or -1
// outside the split. Out of line, to keep its registers out of the PPU's tick.
MITE_NEVER_INLINE static s32 vertical_split_mixed_pattern(u16 v, u32 x)
{
    s32 tile = vertical_split_tile(emu.scan_y, (ppu.background_fine_x + x) >> 3);
    if (tile < 0) {
        return -1;
    }
    const u8* pattern = vertical_split_pattern((vertical_split.exram[tile] << 4) | (v >> 12));
    return pattern[0] | pattern[8];
}

MITE_ALWAYS_INLINE static void detect_sprite0_hit()
{
    ppu.sprite0_hit_dot = UINT16_MAX;
    ppu.sprite0_hit_dot_is_viable = false;

    if (ppu.status & PPU_STATUS_SPRITE0_HIT_BIT) {
        return; // sprite0 hit flag remains active until the end of the frame
    }
    if (!scanline.has_sprite0) {
        return;
    }

    // x: the tile's pixel on the screen
    auto get_background_tile_mixed_pattern = [](u16 v, u32 x) {
        if (vertical_split.exram) [[unlikely]] {
            if (s32 mixed_pattern = vertical_split_mixed_pattern(v, x); mixed_pattern >= 0) {
                return (u8)mixed_pattern;
            }
        }
        u16 tile_index = get_nametable_byte(v, emu.nametable_layout);
        u16 pattern_addr = (ppu.ctrl.background_pattern_table_selection << 12) | (tile_index << 4) | (v >> 12);
        u8 pattern_lo, pattern_hi;
        if (ext_attributes.data) [[unlikely]] {
            get_ext_chr_bytes(ext_attributes.data[v & 0x03FF], pattern_addr, pattern_lo, pattern_hi);
        } else {
            get_bg_chr_bytes(pattern_addr, pattern_lo, pattern_hi);
        }
        return (u8)(pattern_lo | pattern_hi);
    };

    // From the line's start: changes before the hit (fine X, nametable layout, CHR banks, pattern
    // table, V) aren't seen, which no tested game needs.
    const auto& sprite = scanline_sprites[0];
    u16 bg_offset = ppu.background_fine_x + sprite.x;
    u8 bg_shift = 7 - (bg_offset & 0x07);
    u16 v = move_columns(scanline.start_v, bg_offset >> 3);
    u8 bg_mixed_pattern = get_background_tile_mixed_pattern(v, sprite.x);

    // sprite0 hit can't occur at dot 256
    u8 shift = 7;
    for (u8 x = sprite.x, end = (u8)min(sprite.x + 8, 255); x != end; x++) {
        if (sprite.mixed_pattern & (1 << shift)) [[likely]] {
            if (bg_mixed_pattern & (1 << bg_shift)) {
                // can't have sprite0 hit in left-side clipping region
                if (8 <= x || (ppu.mask.raw & 0x06) == 0x06) [[likely]] {
                    ppu.sprite0_hit_dot = x + 1;
                    // viable if both background and sprites are being rendered, and the hit dot isn't clipped
                    ppu.sprite0_hit_dot_is_viable = (ppu.mask.background_clip < ppu.sprite0_hit_dot && ppu.mask.sprite_clip < ppu.sprite0_hit_dot);
                    break;
                }
            }
        }
        shift--;

        if (bg_shift == 0) [[unlikely]] {
            bg_shift = 7;
            v = increment_coarse_x(v);
            bg_mixed_pattern = get_background_tile_mixed_pattern(v, x + 1u);
        } else {
            bg_shift--;
        }
    }
}

static void update_sprite0_hit_dot_viability()
{
    if (ppu.sprite0_hit_dot == UINT16_MAX) {
        return; // no hit on this scanline
    }
    if (ppu.sprite0_hit_dot <= emu.dot) {
        return; // past the point where changes are relevant
    }

    // viable if both background and sprites are being rendered, and the hit dot isn't clipped
    ppu.sprite0_hit_dot_is_viable = (ppu.mask.background_clip < ppu.sprite0_hit_dot && ppu.mask.sprite_clip < ppu.sprite0_hit_dot);
}

MITE_ALWAYS_INLINE static void flush_sprite0_hit()
{
    // a pixel at x hits at dot x + 1, as the sprite 0 hit tests show (not x + 2, as the wiki says)
    if (ppu.sprite0_hit_dot <= emu.dot && ppu.sprite0_hit_dot_is_viable) [[unlikely]] {
        ppu.status |= PPU_STATUS_SPRITE0_HIT_BIT;
        ppu.sprite0_hit_dot = UINT16_MAX;
        ppu.sprite0_hit_dot_is_viable = false;
    }
}

MITE_NEVER_INLINE static void ppu_tick_dot0()
{
    auto end_frame = [] {
        emu_end_frame();
        emu.frame++;
    };

    // Increment to next scanline. 341 dots per scanline, 262 scanlines per frame, plus the extra
    // lines when overclocking (repeating line 240 or 260).
    emu.dot = 0;
    if (emu.scan_y == 260 || (emu.scan_y == 240 && devices_paused)) [[unlikely]] {
        bool extra_line;
        if (devices_paused) {
            extra_line = emu_next_extra_line();
        } else {
            extra_line = emu_begin_extra_vblank_lines();
            if (extra_line) {
                // On a console, code running from here on would run after vblank: its flag clears
                // (an NMI handler turning the NMI on again would get another one).
                ppu.status &= ~PPU_STATUS_VBLANK_BIT;
                emu_clear_nmi_flag();
            }
        }
        if (!extra_line) {
            if (emu.scan_y == 240) {
                end_frame();
            } else {
                emu.scan_y = 261;
                if (ppu.pipeline.mode == PIPELINE_REGULAR) {
                    ppu.pipeline.regular_from = pipeline_position(261, 1);
                }
            }
        }
    } else {
        emu.scan_y = (emu.scan_y == 261) ? 0 : (emu.scan_y + 1);

        if (emu.scan_y == 240) [[unlikely]] {
            pipeline_end_frame();
            // The address goes back to V from the background's pattern fetches.
            if (ppu.rendering_enabled && !ppu.ctrl.background_pattern_table_selection && (ppu.v & 0x1000)) {
                mapper->on_ppu_a12_rise();
            }
            if (!emu_begin_extra_postrender_lines()) {
                end_frame();
            }
        }
    }

    if (ppu.needs_state_update) [[unlikely]] {
        update_state();
    }
}

MITE_ALWAYS_INLINE static void ppu_tick_dot257_impl()
{
    MITE_ASSERT(emu.scan_y < 240 || emu.scan_y == 261);
    MITE_ASSERT(emu.dot == 257);
    MITE_ASSERT(ppu_tick_handler == ppu_tick_default);

    if (ppu.prev_rendering_enabled) [[likely]] {
        ppu.v = copy_horizontal_bits(ppu.v, ppu.t);
    }

    scanline.sprite_count = 0;
    scanline.has_sprite0 = false;

    if (ppu.rendering_enabled) [[likely]] {
        ppu.oam_addr = 0;

        if (emu.scan_y != 261) [[likely]] {
            scanline_load_sprites();
        }
    }
}

// Dots 257-340 of a rendered line (a visible one, or the pre-render one): runs the dot, and sets the
// next one to run.
template <bool PreRender>
MITE_NEVER_INLINE static void ppu_tick_h_blank_impl()
{
    MITE_ASSERT((PreRender ? emu.scan_y == 261 : emu.scan_y < 240) && 257 <= emu.dot && emu.dot <= 340);
    MITE_ASSERT(ppu.scanline_counter_dot == UINT16_MAX || ppu.scanline_counter_dot < 328);
    MITE_ASSERT(ppu_tick_handler == ppu_tick_default);

    if (emu.dot < 328) {
        if (emu.dot == 257) {
            ppu_tick_dot257_impl();
        }
        first_relevant_dot_for_tick = 328;
        if constexpr (PreRender) {
            // v takes t's vertical bits on each of dots 280-304: the first and the last suffice
            if (emu.dot < 280) {
                first_relevant_dot_for_tick = 280;
            } else if (emu.dot < 304) {
                if (emu.dot == 280 && ppu.prev_rendering_enabled) {
                    ppu.v = copy_vertical_bits(ppu.v, ppu.t);
                }
                first_relevant_dot_for_tick = 304;
            } else if (emu.dot == 304 && ppu.prev_rendering_enabled) {
                ppu.v = copy_vertical_bits(ppu.v, ppu.t);
            }
        }

        if (ppu.scanline_counter_dot < first_relevant_dot_for_tick && emu.dot < ppu.scanline_counter_dot) {
            first_relevant_dot_for_tick = ppu.scanline_counter_dot;
        } else if (emu.dot == ppu.scanline_counter_dot) {
            if (ppu.rendering_enabled) {
                mapper->update_scanline_counter();
            }
        }
    } else if (emu.dot < 336) {
        if (emu.dot == 328) {
            scanline.start_v = ppu.v;
            if (ppu.prev_rendering_enabled) {
                ppu.v = increment_coarse_x(ppu.v);
            }
        }
        first_relevant_dot_for_tick = 336;
    } else {
        if (emu.dot == 336) {
            if (ppu.prev_rendering_enabled) {
                ppu.v = increment_coarse_x(ppu.v);
            }
        }
        first_relevant_dot_for_tick = 341;
        if constexpr (PreRender) {
            // with rendering, odd frames skip the line's last dot, except on a Dendy (as on PAL)
            if (emu.dot < 339) {
                first_relevant_dot_for_tick = 339;
            } else if (emu.dot == 339) {
                odd_frames_skip_dot = ppu.rendering_enabled && !cart.dendy;
                if (odd_frames_skip_dot && (emu.frame & 0x01)) {
                    emu.dot = 340;
                }
            }
        }
    }
}

MITE_NEVER_INLINE static void ppu_tick_default()
{
    MITE_ASSERT(ppu_tick_handler == ppu_tick_default);

    if (emu.dot == 341) [[unlikely]] {
        first_relevant_dot_for_tick = 0;
        ppu_tick_dot0();
        return;
    }

    if (emu.dot == 1) [[unlikely]] {
        if (emu.scan_y < 240) {
            scanline.background_fine_x = ppu.background_fine_x;
            scanline.drawn_x = 0;
            scanline.stepped_from = 0;
            scanline.stepped_to = 0;
            // only drawing uses the rest (on scanline 0, frame_hidden is still the previous frame's)
            if (!frame_hidden || emu.scan_y == 0) {
                scanline.palette_v = ppu.v;
                scanline.color_mask = ppu.mask.raw;
                scanline.nametable_layout = emu.nametable_layout;
                scanline.background_clip = ppu.mask.background_clip;
                scanline.sprite_clip = ppu.mask.sprite_clip;
                scanline.background_pattern_table_selection[0] = ppu.ctrl.background_pattern_table_selection;
                scanline.background_pattern_table_selection[1] = ppu.ctrl.background_pattern_table_selection;
                scanline.background_pattern_table_switched = false;
                if (palette_decoder_has_stale_map) {
                    palette_decoder_has_stale_map = false;
                    palette_decoder_update_map(ppu.palette_ram);
                }

                invalidate_tile_cache();
            }
            detect_sprite0_hit();
            if (ppu.rendering_enabled) {
                reset_secondary_oam();
            }
        } else if (emu.scan_y == 241) {
            vblank_nmi = false;
            if (ppu.prevent_v_blank) {
                ppu.prevent_v_blank = false;
            } else {
                // Set vblank flag.
                ppu.status |= PPU_STATUS_VBLANK_BIT;
                // If NMI is enabled, trigger NMI.
                if (ppu.ctrl.nmi_on_v_blank) {
                    emu_set_nmi_flag();
                    vblank_nmi = true;
                }
            }
        } else if (emu.scan_y == 261) {
            if (ppu.rendering_enabled) {
                reset_secondary_oam();
            }
            ppu.status &= 0x1F;
            emu_clear_nmi_flag();
        }
    }

    if (emu.scan_y < 240 || emu.scan_y == 261) [[likely]] {
        if (emu.dot <= 256) [[likely]] {
            if (emu.dot == 256) {
                pipeline_catch_up();
                if (emu.scan_y != 261) {
                    flush_sprite0_hit();
                    if (scanline.drawn_x != 256) {
                        draw_scanline(scanline.drawn_x);
                    }

                    if (ppu.rendering_enabled) {
                        scanline_evaluate_sprites();
                    }
                }

                if (ppu.prev_rendering_enabled) {
                    ppu.v = increment_coarse_x(ppu.v);
                    ppu.v = increment_y(ppu.v);
                }
            } else if ((emu.dot & 0x07) == 0) {
                if (ppu.prev_rendering_enabled) [[likely]] {
                    ppu.v = increment_coarse_x(ppu.v);
                }
            }

            first_relevant_dot_for_tick = 256;
            if (emu.scan_y == 261 && ppu.prerender_counter_dot < 256) [[unlikely]] {
                if (emu.dot < ppu.prerender_counter_dot) {
                    first_relevant_dot_for_tick = ppu.prerender_counter_dot;
                } else if (emu.dot == ppu.prerender_counter_dot && ppu.rendering_enabled && !(ppu.v & 0x1000)) {
                    mapper->update_scanline_counter(); // unless A12 stayed high through vblank (V)
                }
            }
            if (emu.dot < 255 && first_relevant_dot_for_tick == 256) [[likely]] {
                if (ppu.rendering_enabled && !ppu.needs_state_update) {
                    u16 next_dot = emu.dot + 1;
                    if (next_dot & 0x07) [[likely]] {
                        coarse_x_catch_up_dot = (next_dot & ~0x07) + 8;
                    } else {
                        coarse_x_catch_up_dot = next_dot;
                    }
                    ppu_tick_handler = ppu_tick_deferred;
                }
            }
        } else {
            if (emu.scan_y != 261) [[likely]] {
                ppu_tick_h_blank_impl<false>();
                if (ppu.rendering_enabled && !ppu.needs_state_update) {
                    coarse_x_catch_up_dot = (emu.dot < 328) ? 328 : ((emu.dot < 336) ? 336 : 344);
                    ppu_tick_handler = ppu_tick_deferred;
                    first_relevant_dot_for_tick = (emu.dot < (s16)ppu.scanline_counter_dot) ? ppu.scanline_counter_dot : 341;
                }
            } else {
                ppu_tick_h_blank_impl<true>();
            }
        }
    } else {
        first_relevant_dot_for_tick = 341;
    }

    if (ppu.needs_state_update) [[unlikely]] {
        update_state();
        first_relevant_dot_for_tick = 0; // the next dot decides again with the new state (e.g. deferring coarse X)
    }
}

static void ppu_tick_deferred()
{
    MITE_ASSERT(ppu.rendering_enabled && ppu.prev_rendering_enabled && !ppu.needs_state_update);
    MITE_ASSERT(emu.scan_y < 240 || (emu.scan_y == 261 && emu.dot == 256)); // scanline 261's h-blank is handled by ppu_tick_default()
    MITE_ASSERT(coarse_x_catch_up_dot <= 256 ? emu.dot == 256 : (emu.dot == ppu.scanline_counter_dot || emu.dot == 341));

    if (emu.dot == ppu.scanline_counter_dot) [[unlikely]] {
        mapper->update_scanline_counter();
        if (ppu_tick_handler == ppu_tick_deferred) { // unless moving the counter's dot restored the default tick
            first_relevant_dot_for_tick = 341;
        }
        return;
    }
    restore_default_tick();
    if (emu.dot == 341) {
        ppu_tick_dot0();
    } else {
        ppu_tick_default();
    }
}

//
// reg interface
//

u8 ppu_ctrl_reg()
{
    return ppu.ctrl.raw;
}

bool ppu_rendering_enabled()
{
    return ppu.rendering_enabled;
}

//
// mapper interface
//

void ppu_set_scanline_counter_dot(u16 value, u16 prerender_value)
{
    // after visible dots, before V horizontal increment, at phase 1 or 5
    MITE_ASSERT(value == UINT16_MAX || (256 < value && value < 328 && ((value & 7) == 1 || (value & 7) == 5)));
    MITE_ASSERT(prerender_value == UINT16_MAX || (1 < prerender_value && prerender_value < 255)); // between dot 1 and the visible fast path

    if (ppu.scanline_counter_dot != value || ppu.prerender_counter_dot != prerender_value) {
        ppu.scanline_counter_dot = value;
        ppu.prerender_counter_dot = prerender_value;
        restore_default_tick(); // the next relevant dot may have moved
    }
}

void ppu_vram_bank_will_change()
{
    draw_scanline_early(1); // catches up the pipeline
}

void ppu_chr_banks_will_change(const u8* const* new_bg_data)
{
    draw_scanline_early(5, new_bg_data);
}

//
// bus interface
//

MITE_ALWAYS_INLINE static void set_io_bus(u8 val)
{
    ppu.io_bus = val;
    ppu.status = (ppu.status & 0xE0) | (val & 0x1F);
}

u8 ppu_mem_peek(u16 addr)
{
    switch (addr & 7) {
    case 2:
        // $2002 ppu_status
        return ppu.status;

    case 4:
        // $2004 oamdata
        return read_oam_data();

    case 7:
        // $2007 ppudata
        return ppu.buf;

    default:
        return ppu.io_bus;
    }
}

u8 ppu_nametable_peek(u16 addr)
{
    return get_nametable_byte(addr, emu.nametable_layout);
}

u8 ppu_mem_read(u16 addr)
{
    switch (addr & 7) {
    case 2: {
        // $2002 ppu_status
        flush_sprite0_hit();
        flush_sprite_overflow();
        u8 tmp = ppu.status;
        ppu.io_bus = tmp;
        ppu.status &= ~PPU_STATUS_VBLANK_BIT;
        ppu.w = 0;
        emu_clear_nmi_flag(); // VBlank acknowledged

        if (emu.scan_y == 241 && emu.dot == 0) [[unlikely]] {
            // Reading the VBlank flag on the dot before it is set causes it to read as 0 and be cleared.
            // Not with the Dendy's lines: its frame is a whole number of cycles, so a wait loop whose
            // length divides that would land here every frame and never leave (Da Hanghai VII).
            ppu.prevent_v_blank = !cart.dendy;
        }
        return tmp;
    }

    case 4: {
        // $2004 oamdata
        u8 tmp = read_oam_data();
        set_io_bus(tmp);
        return tmp;
    }

    case 7: {
        // $2007 ppudata
        catch_up();
        u8 tmp = ppu.buf;
        u16 v = ppu.v & 0x3FFF;
        if (v < 0x2000) {
            // CHR ROM or CHR RAM
            ppu.buf = get_chr_byte(v);
            latch_chr_banks(v);
        } else if (v < 0x3F00) {
            // nametable RAM
            ppu.buf = get_nametable_byte(v, emu.nametable_layout);
        } else {
            // palette memory is internal to the PPU and can be read immediately
            tmp = (palette_get(v) & (ppu.mask.grayscale ? 0x30 : 0x3F)) | (ppu.io_bus & 0xC0);
            // also performs a buffered read from VRAM "underneath" the palette data
            ppu.buf = get_nametable_byte(v, emu.nametable_layout);
        }
        if (emu.cpu_time - ppu.data_read_time == 1) {
            // a read right after another (dummy read, DMA) returns the same value
            tmp = ppu.data_read_value;
        }
        ppu.data_read_time = emu.cpu_time;
        ppu.data_read_value = tmp;
        set_io_bus(tmp);
        ppu.need_video_ram_increment = true;
        set_needs_state_update();
        return tmp;
    }

    default:
        return ppu.io_bus;
    }
}

void ppu_mem_write(u16 addr, u8 val)
{
    set_io_bus(val);
    switch (addr & 7) {
    case 0: {
        // $2000 ppu_ctrl
        catch_up();
        u8 changed_bits = ppu.ctrl.raw ^ val;
        if (changed_bits & 0x20) [[unlikely]] {
            // the sprite height selects the pending and the cached sprites
            flush_secondary_oam();
            invalidate_oam_caches();
        }
        u8 prev_background_pattern_table_selection = ppu.ctrl.background_pattern_table_selection;
        ppu.ctrl.set(val);
        if (changed_bits & 0x38) [[unlikely]] { // pattern tables or sprite height
            mapper->on_ppu_ctrl_change(val);
        }
        if (emu.scan_y < 240 && ppu.ctrl.background_pattern_table_selection != prev_background_pattern_table_selection) {
            update_scanline_background_pattern_table_selection();
        }
        // NMI follows the enable and the flag: enabling it again in vertical blank raises another one
        if (!ppu.ctrl.nmi_on_v_blank) {
            emu_clear_nmi_flag();
        } else if (ppu.status & PPU_STATUS_VBLANK_BIT) {
            emu_set_nmi_flag();
        }
        ppu.t = (ppu.t & ~0x0C00) | ((val & 0x03) << 10);
        break;
    }

    case 1: // $2001 ppu_mask
        if (ppu.mask.raw != val) {
            catch_up();
            bool resumes = !(ppu.mask.raw & 0x18) && (val & 0x18);
            ppu.mask.set(val);
            if (emu.dot < PPU_SCANLINE_COLORS_DOT) {
                scanline.color_mask = val;
            }
            set_needs_state_update(); // catches up V
            if (scanline.background_clip != ppu.mask.background_clip || scanline.sprite_clip != ppu.mask.sprite_clip) {
                if (draw_scanline_until(emu.dot)) {
                    scanline.background_clip = ppu.mask.background_clip;
                    scanline.sprite_clip = ppu.mask.sprite_clip;
                }
            }
            if (resumes && ppu.pipeline.mode == PIPELINE_STOPPED) {
                pipeline_resume();
            }
        }
        break;

    case 2: // $2002 ppu_status
        break;

    case 3: // $2003 oamaddr
        ppu.oam_addr = val;
        break;

    case 4: // $2004 oamdata
        write_oam_data(val);
        break;

    case 5: // $2005 ppuscroll
        if (ppu.w) {
            ppu.w = 0;
            ppu.t = (ppu.t & ~0x73E0) | ((val & 0x07) << 12) | ((val & 0xF8) << 2);
        } else {
            ppu.w = 1;
            ppu.t = (ppu.t & ~0x001F) | (val >> 3);
            catch_up();
            ppu.background_fine_x = val & 0x07;
            if (scanline.background_fine_x != ppu.background_fine_x && draw_scanline_until(emu.dot)) {
                scanline.background_fine_x = ppu.background_fine_x;
            }
        }
        break;

    case 6: // $2006 ppuaddr
        if (ppu.w) {
            ppu.w = 0;
            ppu.t = (ppu.t & 0xFF00) | val;
            if (is_rendering()) {
                // V takes it 3 dots later, which the fetches show
                ppu.pending_v = ppu.t;
                ppu.pending_v_delay = 3;
                set_needs_state_update();
            } else {
                catch_up();
                pipeline_v_will_change();
                set_v(ppu.t);
                update_scanline_palette_v();
            }
        } else {
            ppu.w = 1;
            ppu.t = (ppu.t & 0x00FF) | ((val & 0x3F) << 8);
        }
        break;

    case 7: {
        // $2007 ppudata
        catch_up();
        if (!ppu.rendering_enabled) [[likely]] {
            u16 v = ppu.v & 0x3FFF;
            // optimize the common case
            if (v < 0x2000) [[likely]] {
                // CHR ROM or CHR RAM
                set_chr_byte(v, val);
                set_v((ppu.v + ppu.ctrl.vram_address_increment) & 0x7FFF);
                break;
            }
            if (v < 0x3F00) [[likely]] {
                // nametable RAM
                set_nametable_byte(v, emu.nametable_layout, val);
                set_v((ppu.v + ppu.ctrl.vram_address_increment) & 0x7FFF);
                update_scanline_palette_v();
                break;
            }
        }

        u16 v = ppu.v & 0x3FFF;
        if (v < 0x2000) {
            // CHR ROM or CHR RAM
            set_chr_byte(v, val);
        } else if (v < 0x3F00) {
            // nametable RAM
            set_nametable_byte(v, emu.nametable_layout, val);
        } else {
            // palette RAM
            palette_set(v, val);
        }
        ppu.need_video_ram_increment = true;
        set_needs_state_update();
        break;
    }

    default:
        MITE_DEFAULT_UNREACHABLE;
    }
}

void ppu_oam_write(u8 val)
{
    set_io_bus(val); // the transfer's writes go through $2004
    write_oam_data(val);
}

bool ppu_oam_write_run(const u8* data, u32 count)
{
    if (is_rendering()) {
        return false;
    }
    MITE_ASSERT(secondary_oam_pending != SECONDARY_OAM_PENDING_EVALUATION);
    u8 addr = ppu.oam_addr;
    for (u32 i = 0; i < count; i++) {
        ppu.oam.raw[addr++] = data[i];
    }
    ppu.oam_addr = addr;
    invalidate_oam_caches();
    return true;
}

//
// emu interface
//

MITE_COLD void ppu_hard_reset()
{
    // as blargg's palette test expects
    // clang-format off
    static const u8 PALETTE_RAM_BOOT_VALUES[32] = {
        0x09, 0x01, 0x00, 0x01, 0x00, 0x02, 0x02, 0x0D, 0x08, 0x10, 0x08, 0x24, 0x00, 0x00, 0x04, 0x2C,
        0x09, 0x01, 0x34, 0x03, 0x00, 0x04, 0x00, 0x14, 0x08, 0x3A, 0x00, 0x02, 0x00, 0x20, 0x2C, 0x08,
    };
    // clang-format on

    memcpy(ppu.palette_ram, PALETTE_RAM_BOOT_VALUES, sizeof(ppu.palette_ram));
    memset(&ppu.oam, 0x00, sizeof(ppu.oam));
    mem_fill_aligned4(ppu.secondary_oam, 0xFF);
    secondary_oam_pending = SECONDARY_OAM_PENDING_NONE;

    ppu.ctrl.set(0);
    ppu.mask.set(0);
    ppu.status = 0;
    ppu.prevent_v_blank = false;
    ppu.rendering_enabled = false;
    ppu.prev_rendering_enabled = false;
    ppu.needs_state_update = false;
    ppu.need_video_ram_increment = false;

    ppu.io_bus = 0;
    ppu.buf = 0;
    ppu.data_read_time = 0;
    ppu.data_read_value = 0;

    ppu.t = 0;
    ppu.v = 0;
    ppu.pending_v = 0;
    ppu.pending_v_delay = 0;
    memset(ppu.padding_, 0, sizeof(ppu.padding_));
    ppu.w = 0;
    ppu.background_fine_x = 0;

    ppu.oam_addr = 0;
    ppu.secondary_oam_has_sprite0 = false;

    ppu.sprite0_hit_dot = UINT16_MAX;
    ppu.sprite0_hit_dot_is_viable = false;

    memset(&ppu.pipeline, 0, sizeof(ppu.pipeline));
    ppu.pipeline.mode = PIPELINE_STOPPED;

    ppu.scanline_counter_dot = UINT16_MAX;
    ppu.prerender_counter_dot = UINT16_MAX;

    memset(&scanline, 0, sizeof(scanline));
    memset(&scanline_buffer, 0, sizeof(scanline_buffer));
    frame_hidden = false;
    odd_frames_skip_dot = false; // power-on starts just past where it's set, without rendering

    invalidate_oam_caches();
    oam_cache_count = 0;
    reset_tile_cache();
    palette_decoder_has_stale_map = true;
    chr_latch = mapper->has_chr_latch();

    ppu_tick_handler = ppu_tick_default;
    first_relevant_dot_for_tick = 0;
}

MITE_COLD void ppu_soft_reset()
{
    // NES-001 (the Famicom PPU has no reset line): VRAM, OAM, palette, V, and timing are unaffected
    ppu_mem_write(0x2000, 0);
    ppu_mem_write(0x2001, 0);
    ppu.w = 0;
    ppu_mem_write(0x2005, 0);
    ppu_mem_write(0x2005, 0);
    ppu.buf = 0;
}

bool ppu_odd_frames_skip_dot()
{
    return odd_frames_skip_dot;
}

void ppu_set_limit_sprites(bool limit)
{
    limit_sprites = limit;
}

void ppu_update_nametable_layout()
{
    // after ppu_vram_bank_will_change()
    if (scanline_is_being_drawn() && !chr_latch) {
        scanline.nametable_layout = emu.nametable_layout;
    }
}

void ppu_update_chr_latch()
{
    bool latch = mapper->has_chr_latch();
    if (chr_latch != latch) {
        chr_latch = latch;
        invalidate_tile_cache(); // a hit doesn't latch
    }
}

//
// serialization
//

template <typename Serializer>
MITE_COLD void ppu_serialize(Serializer& s)
{
    if constexpr (!std::is_same_v<Serializer, Deserializer>) {
        restore_default_tick();
        flush_secondary_oam();
    }

    s(ppu);

    if constexpr (std::is_same_v<Serializer, Deserializer>) {
        memset(&scanline, 0, sizeof(scanline));
        memset(&scanline_buffer, 0, sizeof(scanline_buffer));
        frame_hidden = false;
        secondary_oam_pending = SECONDARY_OAM_PENDING_NONE;
        invalidate_oam_caches();
        reset_tile_cache();
        palette_decoder_has_stale_map = true;
        chr_latch = mapper->has_chr_latch(); // the mapper's state is loaded first
        ppu_tick_handler = ppu_tick_default;
        first_relevant_dot_for_tick = 0;
    }
}

template void ppu_serialize<Serializer>(Serializer& s);
template void ppu_serialize<Deserializer>(Deserializer& s);

} // namespace mite
