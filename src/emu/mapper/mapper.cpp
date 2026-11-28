#include <emu/bus.hpp>
#include <emu/frontend_emu.hpp>
#include <emu/mapper/mapper000.hpp>
#include <emu/mapper/mapper001.hpp>
#include <emu/mapper/mapper002.hpp>
#include <emu/mapper/mapper003.hpp>
#include <emu/mapper/mapper004.hpp>
#include <emu/mapper/mapper005.hpp>
#include <emu/mapper/mapper007.hpp>
#include <emu/mapper/mapper009.hpp>
#include <emu/mapper/mapper010.hpp>
#include <emu/mapper/mapper011.hpp>
#include <emu/mapper/mapper013.hpp>
#include <emu/mapper/mapper015.hpp>
#include <emu/mapper/mapper016.hpp>
#include <emu/mapper/mapper018.hpp>
#include <emu/mapper/mapper019.hpp>
#include <emu/mapper/mapper020.hpp>
#include <emu/mapper/mapper021.hpp>
#include <emu/mapper/mapper024.hpp>
#include <emu/mapper/mapper028.hpp>
#include <emu/mapper/mapper030.hpp>
#include <emu/mapper/mapper032.hpp>
#include <emu/mapper/mapper033.hpp>
#include <emu/mapper/mapper034.hpp>
#include <emu/mapper/mapper041.hpp>
#include <emu/mapper/mapper046.hpp>
#include <emu/mapper/mapper047.hpp>
#include <emu/mapper/mapper048.hpp>
#include <emu/mapper/mapper064.hpp>
#include <emu/mapper/mapper065.hpp>
#include <emu/mapper/mapper066.hpp>
#include <emu/mapper/mapper067.hpp>
#include <emu/mapper/mapper068.hpp>
#include <emu/mapper/mapper069.hpp>
#include <emu/mapper/mapper070.hpp>
#include <emu/mapper/mapper071.hpp>
#include <emu/mapper/mapper072.hpp>
#include <emu/mapper/mapper073.hpp>
#include <emu/mapper/mapper075.hpp>
#include <emu/mapper/mapper077.hpp>
#include <emu/mapper/mapper078.hpp>
#include <emu/mapper/mapper079.hpp>
#include <emu/mapper/mapper080.hpp>
#include <emu/mapper/mapper082.hpp>
#include <emu/mapper/mapper085.hpp>
#include <emu/mapper/mapper086.hpp>
#include <emu/mapper/mapper087.hpp>
#include <emu/mapper/mapper089.hpp>
#include <emu/mapper/mapper090.hpp>
#include <emu/mapper/mapper091.hpp>
#include <emu/mapper/mapper093.hpp>
#include <emu/mapper/mapper094.hpp>
#include <emu/mapper/mapper097.hpp>
#include <emu/mapper/mapper105.hpp>
#include <emu/mapper/mapper111.hpp>
#include <emu/mapper/mapper112.hpp>
#include <emu/mapper/mapper113.hpp>
#include <emu/mapper/mapper114.hpp>
#include <emu/mapper/mapper115.hpp>
#include <emu/mapper/mapper121.hpp>
#include <emu/mapper/mapper132.hpp>
#include <emu/mapper/mapper133.hpp>
#include <emu/mapper/mapper140.hpp>
#include <emu/mapper/mapper141.hpp>
#include <emu/mapper/mapper143.hpp>
#include <emu/mapper/mapper144.hpp>
#include <emu/mapper/mapper145.hpp>
#include <emu/mapper/mapper148.hpp>
#include <emu/mapper/mapper149.hpp>
#include <emu/mapper/mapper150.hpp>
#include <emu/mapper/mapper155.hpp>
#include <emu/mapper/mapper156.hpp>
#include <emu/mapper/mapper176.hpp>
#include <emu/mapper/mapper177.hpp>
#include <emu/mapper/mapper178.hpp>
#include <emu/mapper/mapper180.hpp>
#include <emu/mapper/mapper184.hpp>
#include <emu/mapper/mapper185.hpp>
#include <emu/mapper/mapper189.hpp>
#include <emu/mapper/mapper190.hpp>
#include <emu/mapper/mapper196.hpp>
#include <emu/mapper/mapper206.hpp>
#include <emu/mapper/mapper210.hpp>
#include <emu/mapper/mapper212.hpp>
#include <emu/mapper/mapper215.hpp>
#include <emu/mapper/mapper227.hpp>
#include <emu/mapper/mapper228.hpp>
#include <emu/mapper/mapper232.hpp>
#include <emu/mapper/mapper241.hpp>
#include <emu/mapper/mapper268.hpp>
#include <new>

namespace mite {

// the only mapper, so the firmware needs no heap
alignas(std::max_align_t) static byte mapper_storage[128];
static u8 state_version;

template <class T, auto... Args>
MITE_COLD static Mapper* construct()
{
    static_assert(sizeof(T) <= sizeof(mapper_storage));
    static_assert(std::is_trivially_destructible_v<T>); // never destroyed
    frontend_load_mapper_code(T::FAMILY);
    state_version = T::STATE_VERSION;
    return new (mapper_storage) T(Args...);
}

MITE_COLD u8 mapper_state_version()
{
    return state_version;
}

static constexpr MapperType MAPPER_TYPES[] = {
    {0, 16, 8, construct<Mapper0>},
    {3, 32, 8, construct<Mapper3>},
    {4, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_TXROM>},
    {118, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_TXSROM>},
    {1, 16, 4, construct<Mapper1>},
    {2, 16, 8, construct<Mapper2>},
    {5, 8, 1, construct<Mapper5>},
    {7, 32, 8, construct<Mapper7>},
    {9, 8, 4, construct<Mapper9>},
    {10, 16, 4, construct<Mapper10>},
    {11, 32, 8, construct<Mapper11>},
    {13, 32, 4, construct<Mapper13>},
    {15, 8, 8, construct<Mapper15>},
    {16, 16, 1, construct<Mapper16>},
    {18, 8, 1, construct<Mapper18>},
    {19, 8, 1, construct<Mapper19>},
    {20, 8, 8, construct<Mapper20>},
    {21, 8, 1, construct<Mapper21>},
    {22, 8, 1, construct<Mapper22>},
    {23, 8, 1, construct<Mapper23>},
    {24, 8, 1, construct<Mapper24>},
    {25, 8, 1, construct<Mapper25>},
    {26, 8, 1, construct<Mapper26>},
    {28, 16, 8, construct<Mapper28>},
    {30, 16, 8, construct<Mapper30>},
    {32, 8, 1, construct<Mapper32>},
    {33, 8, 1, construct<Mapper33>},
    {34, 32, 4, construct<Mapper34>},
    {35, 8, 1, construct<Mapper35>},
    {36, 32, 8, construct<Mapper132>},
    {41, 32, 8, construct<Mapper41>},
    {46, 32, 8, construct<Mapper46>},
    {47, 8, 1, construct<Mapper47>},
    {48, 8, 1, construct<Mapper48>},
    {64, 8, 1, construct<Mapper64, false>},
    {65, 8, 1, construct<Mapper65>},
    {66, 32, 8, construct<Mapper66>},
    {67, 16, 2, construct<Mapper67>},
    {68, 16, 2, construct<Mapper68>},
    {69, 8, 1, construct<Mapper69>},
    {70, 16, 8, construct<Mapper70, false>},
    {71, 16, 8, construct<Mapper71>},
    {72, 16, 8, construct<Mapper72, 0>},
    {73, 16, 8, construct<Mapper73>},
    {74, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_74>},
    {75, 8, 4, construct<Mapper75>},
    {76, 8, 2, construct<Mapper76>},
    {77, 32, 2, construct<Mapper77>},
    {78, 16, 8, construct<Mapper78>},
    {79, 32, 8, construct<Mapper79>},
    {80, 8, 1, construct<Mapper80, false>},
    {82, 8, 1, construct<Mapper82>},
    {85, 8, 1, construct<Mapper85>},
    {86, 32, 8, construct<Mapper86>},
    {87, 32, 8, construct<Mapper87>},
    {88, 8, 1, construct<Mapper206, 0x40>},
    {89, 16, 8, construct<Mapper89>},
    {90, 8, 1, construct<Mapper90>},
    {91, 8, 2, construct<Mapper91>},
    {92, 16, 8, construct<Mapper72, 1>},
    {93, 16, 8, construct<Mapper93>},
    {94, 16, 8, construct<Mapper94>},
    {95, 8, 1, construct<Mapper95>},
    {97, 16, 8, construct<Mapper97>},
    {105, 16, 4, construct<Mapper105>},
    {111, 32, 8, construct<Mapper111>},
    {112, 8, 1, construct<Mapper112>},
    {113, 32, 8, construct<Mapper113>},
    {114, 8, 1, construct<Mapper114>},
    {115, 8, 1, construct<Mapper115>},
    {119, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_TQROM>},
    {121, 8, 1, construct<Mapper121>},
    {132, 32, 8, construct<Mapper132>},
    {133, 32, 8, construct<Mapper133>},
    {136, 32, 8, construct<Mapper132>},
    {138, 32, 2, construct<Mapper141, 0>},
    {139, 32, 2, construct<Mapper141, 2>},
    {140, 32, 8, construct<Mapper140>},
    {141, 32, 2, construct<Mapper141, 1>},
    {143, 16, 8, construct<Mapper143>},
    {144, 32, 8, construct<Mapper144>},
    {145, 32, 8, construct<Mapper145>},
    {146, 32, 8, construct<Mapper79>}, // Sachen 3015, the same board
    {147, 32, 8, construct<Mapper132>},
    {148, 32, 8, construct<Mapper148>},
    {149, 32, 8, construct<Mapper149>},
    {150, 32, 8, construct<Mapper150>},
    {152, 16, 8, construct<Mapper70, true>},
    {153, 16, 1, construct<Mapper16>},
    {154, 8, 1, construct<Mapper154>},
    {155, 16, 4, construct<Mapper155>},
    {156, 16, 1, construct<Mapper156>},
    {157, 16, 1, construct<Mapper16>},
    {158, 8, 1, construct<Mapper64, true>},
    {159, 16, 1, construct<Mapper16>},
    {172, 32, 8, construct<Mapper132>},
    {173, 32, 8, construct<Mapper132>},
    {176, 8, 1, construct<Mapper176>},
    {177, 32, 8, construct<Mapper177>},
    {178, 16, 8, construct<Mapper178>},
    {180, 16, 8, construct<Mapper180>},
    {184, 32, 4, construct<Mapper184>},
    {185, 32, 8, construct<Mapper185>},
    {189, 8, 1, construct<Mapper189>},
    {190, 16, 2, construct<Mapper190>},
    {191, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_191>},
    {192, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_192>},
    {195, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_195>},
    {196, 8, 1, construct<Mapper196>},
    {197, 8, 1, construct<Mmc3Mapper<MAPPER_FAMILY_MMC3>, MMC3_BOARD_197>},
    {206, 8, 1, construct<Mapper206>},
    {207, 8, 1, construct<Mapper80, true>},
    {209, 8, 1, construct<Mapper209>},
    {210, 8, 1, construct<Mapper210>},
    {211, 8, 1, construct<Mapper211>},
    {212, 16, 8, construct<Mapper212>},
    {215, 8, 1, construct<Mapper215>},
    {227, 16, 8, construct<Mapper227, true>},
    {228, 16, 8, construct<Mapper228>},
    {232, 16, 8, construct<Mapper232>},
    {241, 32, 8, construct<Mapper241>},
    {242, 16, 8, construct<Mapper227, false>},
    {243, 32, 8, construct<Mapper150>},
    {268, 8, 1, construct<Mapper268>},
    {552, 8, 1, construct<Mapper82>},
};

MITE_COLD const MapperType* find_mapper_type(u16 id)
{
    for (const MapperType& type : MAPPER_TYPES) {
        if (type.id == id) {
            return &type;
        }
    }
    return nullptr;
}

MITE_COLD void Mapper::soft_reset()
{
}

u8 Mapper::mem_read_low_range(u16 addr)
{
    return open_bus_read(addr);
}

void Mapper::mem_write_low_range(u16 addr, u8 val)
{
    if (0x6000 <= addr && prg_r_data_writable != nullptr) {
        prg_r_data_writable[addr & cart.prg_ram_bits_mask] = val;
    }
}

void Mapper::mem_write(u16 addr, u8 val)
{
    auto bank_data = prg_data_writable[(addr >> 13) - 4];
    if (bank_data != nullptr) {
        bank_data[addr & 0x1FFF] = val;
    }
}

void Mapper::update_scanline_counter()
{
}

void Mapper::on_ppu_a12_rise()
{
}

void Mapper::on_deadline()
{
}

bool Mapper::has_chr_latch() const
{
    return false;
}

bool Mapper::latch_chr_banks(u16 addr)
{
    return false;
}

void Mapper::on_ignored_chr_write(u16 addr)
{
}

void Mapper::on_ppu_ctrl_change(u8 ctrl)
{
}

bool Mapper::has_expansion_audio() const
{
    return false;
}

void Mapper::catch_up_audio(u32 time)
{
}

s32 Mapper::resync_audio(u32 time)
{
    return 0;
}

void Mapper::pause(u32 cycles)
{
}

MITE_COLD u8 Mapper::disk_side()
{
    return 0;
}

MITE_COLD void Mapper::insert_disk(u8 side)
{
}

Span<byte> Mapper::state()
{
    return {};
}

MITE_COLD void Mapper::on_state_loaded()
{
}

} // namespace mite
