#include <emu/cart.hpp>
#include <emu/common.hpp>
#include <emu/cpu.hpp>
#include <emu/dma.hpp>
#include <emu/emu_cpu.hpp>
#include <emu/emu_internal.hpp>
#include <emu/memory.hpp>
#include <emu/ppu_emu.hpp>

namespace mite {

// What the CPU loop, its catch-up and the memory map use. The M0+ reaches 128 bytes from a base
// register: what the CPU loop uses comes first, and fills them.
MITE_HOT_BSS Cpu cpu;
MITE_HOT_BSS Emu emu;
MITE_HOT_BSS u32 next_event_time;
MITE_HOT_BSS u8* ram_data; // always writable
MITE_HOT_BSS const u8* prg_r_data;
MITE_HOT_BSS const u8* prg_data[8];
MITE_HOT_BSS u8* prg_data_writable[4];

MITE_HOT_BSS Dma dma;
MITE_HOT_BSS u16 first_relevant_dot_for_tick;
MITE_HOT_BSS u8* vram_data;
MITE_HOT_BSS const u8* chr_data[8];
MITE_HOT_BSS const u8* chr_bg_data[8];
MITE_HOT_BSS u8* prg_r_data_writable;
MITE_HOT_BSS u8* chr_data_writable[8];
MITE_HOT_BSS MemBanks mem_banks;
MITE_HOT_BSS Cart cart;

} // namespace mite
