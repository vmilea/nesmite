#include <emu/emu.hpp>
#include <base/hash.hpp>
#include <base/version.hpp>
#include <emu/apu_emu.hpp>
#include <emu/bus_emu.hpp>
#include <emu/cpu.hpp>
#include <emu/dma.hpp>
#include <emu/emu_cpu.hpp>
#include <emu/emu_internal.hpp>
#include <emu/frontend_emu.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/palette_decoder.hpp>
#include <emu/ppu_emu.hpp>
#include <emu/ppu_mapper.hpp>
#include <emu/serializer.hpp>
#include <cstdio>

namespace mite {

MITE_HOT_BSS Mapper* mapper;

static const byte* ines_header; // the ROM's, which save states carry

// A Dendy's frame has this many more lines than an NTSC one's between the picture and the NMI, and
// its games can need them. The devices stand still as when overclocking: running through the lines at
// 60 Hz, they would play the sound too high.
static constexpr u16 DENDY_POSTRENDER_LINES = 50;

// overclocking
static MITE_HOT_BSS u16 extra_postrender_lines;
static MITE_HOT_BSS u16 extra_vblank_lines;
static MITE_HOT_BSS u16 extra_lines_left;
MITE_HOT_BSS bool devices_paused;
MITE_HOT_BSS u32 devices_resume_time;
MITE_HOT_BSS u16 pcm_writes;
MITE_COLD_BSS bool vblank_nmi;

MITE_NEVER_INLINE void handle_dma(bool cpu_is_reading, u16 addr)
{
    MITE_ASSERT(dma.pending & DMA_PENDING_CPU_HALT);

    if (dma.pending & DMA_PENDING_DMC_ABORT) {
        dma.pending &= ~DMA_PENDING_DMC_ABORT;
        dma.dmc_running = false;
        dma.need_dummy_cycle = false;

        if (!is_oam_dma_running()) {
            dma.pending = 0;
            return;
        }
    }

    if (!cpu_is_reading) {
        return; // CPU can only be halted on read cycles
    }

    dma.pending = 0;

    // The halted read repeats on every idle DMA cycle, but the NES gamepad sees consecutive reads as one.
    emu_detail::dma_cycle_first_phase<emu_detail::TICK_SKIP_NOTHING>(); // starts with a halt cycle
    mem_read(addr);
    dma_execute(addr == 0x4016 || addr == 0x4017 ? emu_detail::SIDE_EFFECT_FREE_ADDR : addr);
    emu_detail::dma_cycle_second_phase<emu_detail::TICK_SKIP_NOTHING>();
#ifndef MITE_MCU
    dma_open_bus.time = emu.cpu_time + 1;
#endif
}

MITE_NEVER_INLINE void handle_events()
{
    MITE_ASSERT(emu.cpu_time == next_event_time); // otherwise a batch skipped past the deadline

    auto due = [](u32 time) {
        return (s32)(emu.cpu_time - time) >= 0;
    };
    if (emu.has_mapper_deadline && due(emu.mapper_deadline)) {
        emu.has_mapper_deadline = false;
        mapper->on_deadline();
    }
    if (due(apu_deadline)) {
        apu_handle_deadline();
    }
    emu_update_next_event_time();
}

//
// public interface
//

MITE_COLD Result<void> emu_initialize()
{
    MITE_ASSERT(mapper == nullptr);

    palette_decoder_initialize();

    auto nes_file_data = frontend_get_rom_data();
    auto loaded = cart.load(nes_file_data);
    if (!loaded) {
        return loaded;
    }
    if (cart.disk_side_count != 0) {
        auto bios = frontend_get_fds_bios();
        if (bios.size() != FDS_BIOS_SIZE) {
            return err("FDS BIOS NOT FOUND");
        }
        cart.prg_rom = reinterpret_cast<const u8*>(bios.begin());
    }
    ines_header = nes_file_data.begin();
    emu_set_light_gun_connected(light_gun_connected); // for the cart's keyboard
    MITE_LOGI("Mapper %u, submapper %u", (uint)cart.mapper_id, (uint)cart.submapper);
    mapper = find_mapper_type(cart.mapper_id)->create();
    emu_blank_battery_ram(); // the pool held something else
    return {};
}

MITE_COLD void emu_deinitialize()
{
    MITE_ASSERT(mapper != nullptr);

    mapper = nullptr;
}

MITE_COLD void emu_hard_reset()
{
    emu.cpu_time = 7; // first: mappers may schedule from it
    mem_hard_reset();
    mapper->hard_reset();
    mem_enable_notifications();

    emu.frame = 1;
    emu.mapper_deadline = 0;
    emu.scan_y = 261;
    emu.dot = 340;
    emu.nametable_layout = cart.default_nametable_layout;
    emu.controller_latches[0] = 0;
    emu.controller_latches[1] = 0;
    emu.controller_outputs = 0;
    emu.interrupt_flags = 0;
    emu.nmi = false;
    emu.irq_sources = 0;
    emu.has_mapper_deadline = false;
    devices_paused = false;

    dma_reset();
    ppu_hard_reset();
    apu_hard_reset();
    cpu_hard_reset();

    // 26 ticks before the CPU starts executing ROM code.
    for (u8 i = 0; i < 26; i++) {
        ppu_tick();
    }
}

MITE_COLD Span<byte> emu_battery_ram()
{
    return mem_battery_ram();
}

MITE_COLD void emu_blank_battery_ram()
{
    // new RAM rarely holds zeroes, on which Famicom Jump II crashes
    auto battery_ram = mem_battery_ram();
    memset(battery_ram.begin(), cart.mapper_id == 153 ? 0xFF : 0x00, battery_ram.size());
}

MITE_COLD void emu_soft_reset()
{
    // the cartridge doesn't see reset (some multicarts detect it), so memory and the mapper IRQ are unaffected
    cpu_sync();
    mapper->soft_reset();
    dma_reset();
    ppu_soft_reset();
    apu_soft_reset();
    cpu_soft_reset();
}

MITE_COLD u8 emu_disk_side_count()
{
    return cart.disk_side_count;
}

MITE_COLD u8 emu_disk_side()
{
    return mapper->disk_side();
}

MITE_COLD void emu_insert_disk(u8 side)
{
    MITE_ASSERT(side < cart.disk_side_count);
    cpu_sync();
    mapper->insert_disk(side);
}

void emu_run_frame()
{
    // counted from here, so never in a save state (taken where the CPU stopped)
    pcm_writes = 0;
    cpu_steps();
    emu_update_next_event_time(); // without the stop
}

u32 emu_frame_count()
{
    return emu.frame;
}

bool light_gun_connected; // a setting
MITE_HOT_BSS bool port2_device;

void emu_set_light_gun_connected(bool connected)
{
    light_gun_connected = connected;
    port2_device = connected || cart.family_keyboard;
}

u16 emu_scanline()
{
    return emu.scan_y;
}

bool emu_odd_frames_skip_dot()
{
    return ppu_odd_frames_skip_dot();
}

void emu_set_extra_postrender_lines(u16 count)
{
    extra_postrender_lines = count;
}

void emu_set_extra_vblank_lines(u16 count)
{
    extra_vblank_lines = count;
}

u32 emu_extra_lines()
{
    return (u32)extra_postrender_lines + extra_vblank_lines + (cart.dendy ? DENDY_POSTRENDER_LINES : 0);
}

void emu_set_limit_sprites(bool limit)
{
    ppu_set_limit_sprites(limit);
}

void emu_set_audio_rate(u32 cycles_per_sample_q16)
{
    apu_set_audio_rate(cycles_per_sample_q16);
}

Span<const s16> emu_audio_samples()
{
    return apu_audio_samples();
}

Span<const s16> emu_mixed_audio_samples()
{
    return apu_mixed_audio_samples();
}

void emu_set_nametable_layout(NametableLayout value)
{
    if (cart.default_nametable_layout == NAMETABLE_LAYOUT_FOUR_SCREEN) {
        return; // hard-wired 4-screen layout
    }
    if (emu.nametable_layout == value) {
        return;
    }

    ppu_vram_bank_will_change(); // what was drawn so far saw the old layout
    emu.nametable_layout = value;
    ppu_update_nametable_layout();
}

void emu_set_nmi_flag()
{
    if (emu.nmi) {
        return;
    }

    emu.nmi = true;
    emu.interrupt_flags |= CPU_FLAG_NMI_RAISED;
}

void emu_clear_nmi_flag()
{
    if (!emu.nmi) {
        return;
    }

    emu.nmi = false;
    emu.interrupt_flags &= ~CPU_FLAG_NMI_RAISED;
}

void emu_add_irq_source(u8 irq_source)
{
    MITE_ASSERT(irq_source == IRQ_SOURCE_EXTERNAL || irq_source == IRQ_SOURCE_APU_FRAME_COUNTER || irq_source == IRQ_SOURCE_DMC);

    emu.irq_sources |= irq_source;
    emu.interrupt_flags |= CPU_FLAG_IRQ_ACTIVE;
}

void emu_remove_irq_source(u8 irq_source)
{
    MITE_ASSERT(irq_source == IRQ_SOURCE_EXTERNAL || irq_source == IRQ_SOURCE_APU_FRAME_COUNTER || irq_source == IRQ_SOURCE_DMC);

    emu.irq_sources &= ~irq_source;
    if (!emu.irq_sources) {
        emu.interrupt_flags &= ~CPU_FLAG_IRQ_ACTIVE;
    }
}

void emu_set_mapper_deadline(std::optional<u32> deadline)
{
    MITE_ASSERT(!deadline || (s32)(*deadline - emu.cpu_time) > 0);

    emu.mapper_deadline = deadline.value_or(0);
    emu.has_mapper_deadline = deadline.has_value();
    emu_update_next_event_time();
}

void emu_update_next_event_time()
{
    next_event_time = apu_deadline; // always set
    if (emu.has_mapper_deadline && (s32)(emu.mapper_deadline - next_event_time) < 0) {
        next_event_time = emu.mapper_deadline;
    }
    if (cpu.stop_requested && (s32)(emu.cpu_time + 1 - next_event_time) < 0) [[unlikely]] {
        // ends the CPU's budget, so that it stops right after the current instruction (rather than
        // where the budget would run out, which depends on when it was last refreshed)
        next_event_time = emu.cpu_time + 1;
    }
}

Scanline* emu_get_scanline()
{
    MITE_ASSERT(emu.scan_y < 240);

    return frontend_get_scanline((u8)emu.scan_y);
}

void emu_end_frame()
{
    cpu_stop();
    emu_update_next_event_time();
    frontend_end_frame();
}

static bool begin_extra_lines(u16 count, u16 max_pcm_writes)
{
    bool skip = count == 0 || pcm_writes >= max_pcm_writes;
    pcm_writes = 0;
    if (skip) {
        return false;
    }
    // The devices that keep time stand still, so that only the CPU gains time: for an even number
    // of cycles (keeping the APU's cycle parity) that ends within the extra lines.
    u32 cycles = ((u32)count * 341 / 3) & ~1u;
    devices_paused = true;
    devices_resume_time = emu.cpu_time + cycles;
    if (emu.has_mapper_deadline) {
        emu.mapper_deadline += cycles;
    }
    mapper->pause(cycles);
    apu_pause(cycles); // updates the next event time
    extra_lines_left = count;
    return true;
}

bool emu_begin_extra_postrender_lines()
{
    // games playing samples write $4011 dozens of times per picture, others a few times at most
    return begin_extra_lines(extra_postrender_lines + (cart.dendy ? DENDY_POSTRENDER_LINES : 0), 8);
}

bool emu_begin_extra_vblank_lines()
{
    // samples still playing at the end of vblank were written at least twice during it
    return begin_extra_lines(vblank_nmi ? extra_vblank_lines : 0, 2);
}

MITE_NEVER_INLINE bool emu_next_extra_line()
{
    MITE_ASSERT(devices_paused);

    if (--extra_lines_left != 0) {
        return true;
    }
    MITE_ASSERT((s32)(emu.cpu_time - devices_resume_time) >= 0);
    devices_paused = false;
    return false;
}

//
// serialization
//

// Bump whenever the serialized state or its compression changes, except for what only a mapper's
// games save (Mapper::STATE_VERSION).
static constexpr u32 SAVE_STATE_VERSION = 1;

// Followed by the compressed state (StateEncoder), then the FNV-1a hash of everything before it. The
// fields up to app_version keep their places in every version, so that any build can say which
// version saved a state.
struct SaveStateHeader final
{
    u32 magic;
    u32 version;
    u8 mapper_version; // Mapper::STATE_VERSION
    u8 app_version[3]; // of the build that saved it: major, minor, patch
    byte ines_header[INES_HEADER_SIZE]; // the ROM's: states load into ROMs whose header gives the same CartConfig
};

static_assert(sizeof(SaveStateHeader) == 28);

static constexpr u32 SAVE_STATE_OVERHEAD = sizeof(SaveStateHeader) + sizeof(u32);

static constexpr u32 SAVE_STATE_MAGIC = 0x53534D4E; // "NMSS"

template <typename Serializer>
MITE_COLD static void serialize_state(Serializer& s)
{
    constexpr bool LOADING = std::is_same_v<Serializer, Deserializer>;

    if constexpr (!LOADING) {
        cpu_sync();
        MITE_ASSERT(cpu.budget == cpu.budget_granted);
        mapper->catch_up_audio(emu.cpu_time - 1); // canonical saves (the APU resyncs from there)
    }

    mem_serialize(s);
    auto mapper_state = mapper->state();
    s(mapper_state.begin(), mapper_state.size());

    s(emu);

    dma_serialize(s);
    ppu_serialize(s);
    apu_serialize(s);
    cpu_serialize(s);

    // state derived from several subsystems is rebuilt once everything is loaded
    if constexpr (LOADING) {
        devices_paused = false;
        emu_update_next_event_time();
        mapper->on_state_loaded();
    }
}

MITE_COLD Result<void> emu_save_state(Writer& writer)
{
    // in-flight rendering state isn't saved, so states are only taken between frames (which end
    // after the extra post-render lines, before the extra vblank lines)
    if (emu.scan_y < 240 || 260 < emu.scan_y || devices_paused) {
        return err("NOT AT A FRAME BOUNDARY");
    }

    struct HashingWriter final : Writer
    {
        Writer& writer;
        u32 hash = FNV1A_BASIS;

        explicit HashingWriter(Writer& writer)
            : writer(writer)
        {
        }

        void write(Span<const byte> data) override
        {
            writer.write(data);
            hash = fnv1a(data, hash);
        }
    } hashing(writer);

    SaveStateHeader header = {SAVE_STATE_MAGIC, SAVE_STATE_VERSION, mapper_state_version(), {VERSION_MAJOR, VERSION_MINOR, VERSION_PATCH}, {}};
    memcpy(header.ines_header, ines_header, INES_HEADER_SIZE);
    hashing.write(byte_span(header));
    StateEncoder encoder(hashing);
    Serializer s(encoder);
    serialize_state(s);
    encoder.finish();
    writer.write(byte_span(hashing.hash));
    return {};
}

MITE_COLD Result<void> emu_save_state(DataBuffer& buffer)
{
    buffer.clear();
    BufferWriter writer(buffer);
    if (auto saved = emu_save_state(writer); !saved) {
        return saved;
    }

#ifndef NDEBUG
    // loading must restore exactly what was saved
    auto loaded = emu_load_state(buffer.span());
    MITE_ASSERT(loaded);
    DataBuffer resaved;
    BufferWriter rewriter(resaved);
    auto resaved_ok = emu_save_state(rewriter);
    MITE_ASSERT(resaved_ok);
    MITE_ASSERT(resaved == buffer);
#endif
    return {};
}

MITE_COLD static Result<void> check_header(const SaveStateHeader& header)
{
    if (header.magic != SAVE_STATE_MAGIC) {
        MITE_LOGE("Not a save state");
        return err(BAD_SAVE_FILE);
    }
    // the mapper's version only counts for this cart
    if (CartConfig config; header.version == SAVE_STATE_VERSION && !(config.parse(header.ines_header) && config == cart)) {
        MITE_LOGE("The save state is for a different cart");
        return err(BAD_SAVE_FILE);
    }
    if (header.version != SAVE_STATE_VERSION || header.mapper_version != mapper_state_version()) {
        bool older = header.version != SAVE_STATE_VERSION ? header.version < SAVE_STATE_VERSION : header.mapper_version < mapper_state_version();
        MITE_LOGE("Save state version %u, mapper's %u (this build's: %u, %u)", (uint)header.version, (uint)header.mapper_version, (uint)SAVE_STATE_VERSION, (uint)mapper_state_version());
        static char error[32];
        snprintf(error, sizeof(error), "%s SAVE (V%u.%u.%u)", older ? "OLD" : "NEWER", (uint)header.app_version[0], (uint)header.app_version[1], (uint)header.app_version[2]);
        return err(error);
    }
    return {};
}

MITE_COLD Result<void> emu_load_state(Reader& reader)
{
    SaveStateHeader header;
    if (reader.size() < SAVE_STATE_OVERHEAD) {
        MITE_LOGE("Truncated save state");
        return err(BAD_SAVE_FILE);
    }
    reader.read(byte_span(header));
    if (auto checked = check_header(header); !checked) {
        return checked;
    }

    struct HashingReader final : Reader
    {
        Reader& reader;
        u32 hash;

        HashingReader(Reader& reader, u32 hash)
            : reader(reader)
            , hash(hash)
        {
        }

        u32 size() const override
        {
            return reader.size();
        }

        void read(Span<byte> out) override
        {
            reader.read(out);
            hash = fnv1a(out, hash);
        }
    } hashing(reader, fnv1a(byte_span(header)));
    StateDecoder decoder(hashing, reader.size() - SAVE_STATE_OVERHEAD);
    Deserializer s(decoder);
    serialize_state(s);
    u32 hash;
    reader.read(byte_span(hash));
    bool intact = hash == hashing.hash;
    if (!intact || !decoder.succeeded()) [[unlikely]] {
        // intact but unreadable: the version should have been bumped. Don't run on garbage.
        MITE_ASSERT(!intact);
        emu_hard_reset();
        MITE_LOGE("Corrupt save state");
        return err(BAD_SAVE_FILE);
    }
    return {};
}

MITE_COLD Result<void> emu_load_state(Span<const byte> data)
{
    // checked before anything changes
    if (data.size() >= SAVE_STATE_OVERHEAD) {
        SaveStateHeader header;
        memcpy(&header, data.begin(), sizeof(header));
        if (auto checked = check_header(header); !checked) {
            return checked;
        }
        u32 hash;
        memcpy(&hash, data.end() - sizeof(hash), sizeof(hash));
        if (fnv1a(data.sub(0, data.size() - sizeof(hash))) != hash) {
            MITE_LOGE("Corrupt save state");
            return err(BAD_SAVE_FILE);
        }
    }
    SpanReader reader(data);
    return emu_load_state(reader);
}

} // namespace mite
