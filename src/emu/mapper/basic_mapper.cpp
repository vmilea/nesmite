#include <emu/mapper/basic_mapper.hpp>
#include <emu/emu_internal.hpp>

namespace mite {

MITE_COLD void BasicMapper::hard_reset()
{
    u8 last_slot = (1 << (15 - cart.prg_rom_bits)) - 1;
    if (last_slot != 0) {
        set_prg_bank_index(last_slot, cart.prg_rom_bank_count - 1);
    }

    last_slot = (1 << (13 - cart.chr_bits)) - 1;
    if (last_slot != 0) {
        set_chr_bank_index(last_slot, (u8)((cart.chr_rom_bank_count ? cart.chr_rom_bank_count : cart.chr_ram_bank_count) - 1));
    }
}

} // namespace mite
