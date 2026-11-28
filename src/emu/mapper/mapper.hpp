#pragma once

#include <base/span.hpp>
#include <emu/common.hpp>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace mite {

// Mappers whose code is loaded together where it runs from a RAM slot (see frontend_load_mapper_code())
enum MapperFamily : u8
{
    MAPPER_FAMILY_OTHER,
    MAPPER_FAMILY_MMC3, // boards without outer banks
    MAPPER_FAMILY_MMC5,
    MAPPER_FAMILY_VRC,
    MAPPER_FAMILY_BANK_SELECT, // one register selects a bank, another sets it
    MAPPER_FAMILY_JY,
    MAPPER_FAMILY_LATCH, // one register holds everything
    MAPPER_FAMILY_BANK_REGS, // a register per bank
    MAPPER_FAMILY_RAMBO,
    MAPPER_FAMILY_NAMCO,
    MAPPER_FAMILY_CYCLE_IRQ, // a register per bank, and CycleIrq
    MAPPER_FAMILY_SACHEN, // Sachen's and TXC's registers at $4100
    MAPPER_FAMILY_VRC7,
    MAPPER_FAMILY_FK23,
    MAPPER_FAMILY_FDS,
    MAPPER_FAMILY_MMC3_OUTER, // MMC3 boards with outer banks
    MAPPER_FAMILY_MMC1,
    MAPPER_FAMILY_COUNT
};

class Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_OTHER;
    // Of state() and of what else only this mapper's games save (e.g. their chip RAM's layout): bumped
    // when it changes, so that only their save states stop loading. Code shared by several mappers
    // bumps each one's.
    static constexpr u8 STATE_VERSION = 1;

    virtual void hard_reset() = 0;

    // called when the console resets: carts don't see it, but some multicarts detect it to return to their menu
    virtual void soft_reset();

    // $4020-$5FFF (PRG RAM reads don't reach the mapper)
    virtual u8 mem_read_low_range(u16 addr);

    // $4020-$7FFF
    virtual void mem_write_low_range(u16 addr, u8 val);

    virtual void mem_write(u16 addr, u8 val);

    virtual void update_scanline_counter();

    // called when A12 of the PPU address rises outside rendering, where the address is V (MMC3)
    virtual void on_ppu_a12_rise();

    // called when the deadline set with emu_set_mapper_deadline() is reached
    virtual void on_deadline();

    // whether the PPU calls latch_chr_banks() (MMC2, MMC4), read on reset, after loading a state and by
    // ppu_update_chr_latch()
    virtual bool has_chr_latch() const;

    // called when the PPU reads from the pattern of tile $FD or $FE at addr, returns whether a latch changed
    virtual bool latch_chr_banks(u16 addr);

    // called when the PPU writes to CHR that ignores writes (ROM) at addr (Waixing FS303)
    virtual void on_ignored_chr_write(u16 addr);

    // called when PPUCTRL's pattern tables or sprite height change (MMC3, MMC5)
    virtual void on_ppu_ctrl_change(u8 ctrl);

    // whether the APU mixes in the cart's sound (MMC5), see apu_mapper.hpp
    virtual bool has_expansion_audio() const;

    // steps the cart's sound up to and including time, recording its level changes
    virtual void catch_up_audio(u32 time);

    // restarts the cart's sound synthesis at time (after a reset or load), returns its output level
    virtual s32 resync_audio(u32 time);

    // overclocking: stands still for cycles, delaying the times it keeps (the caller delays the
    // deadline)
    virtual void pause(u32 cycles);

    // FDS: the side in the drive or going in, and emu_insert_disk()
    virtual u8 disk_side();
    virtual void insert_disk(u8 side);

    // the saved state, as one block (see state_bytes)
    virtual Span<byte> state();

    // called after loading a saved state, to rebuild what isn't saved
    virtual void on_state_loaded();

protected:
    Mapper() = default;

    template <typename State>
    static Span<byte> state_bytes(State& state)
    {
        static_assert(std::has_unique_object_representations_v<State>); // see serializer.hpp
        return byte_span(state);
    }
};

// A supported mapper, with its bank sizes
struct MapperType final
{
    u16 id; // iNES mapper number
    u8 prg_bank_kib;
    u8 chr_bank_kib;
    Mapper* (*create)(); // replaces the previous mapper
};

// The mapper with that number, or nullptr if this build doesn't support it
const MapperType* find_mapper_type(u16 id);

// The STATE_VERSION of the mapper created last
u8 mapper_state_version();

} // namespace mite
