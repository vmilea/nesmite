#include <emu/memory.hpp>
#include <base/assert.hpp>
#include <base/math.hpp>
#include <base/min_max.hpp>
#include <emu/cart.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/ppu_mapper.hpp>
#include <emu/serializer.hpp>

namespace mite {

alignas(1024) static u8 ram[2_KiB];
alignas(1024) static u8 pool[MEM_POOL_SIZE]; // PRG RAM, CHR RAM and nametable RAM, sized for the cart

static u8* prg_ram;
static u8* chr_ram;
static u8* vram;

static MITE_HOT_BSS bool notifications_enabled;

MITE_HOT_BSS u8 vram_read_only_pages;
MITE_HOT_BSS NametableLayout vram_write_layout;

MITE_HOT_BSS ExtAttributes ext_attributes;
MITE_HOT_BSS VerticalSplit vertical_split;

static void update_vram_bank_pointer();

struct PoolLayout final
{
    u32 prg_ram_size;
    u32 chip_ram_size; // right after the PRG RAM
    u32 chr_ram_size;
    u32 vram_size;
    u32 vram_fill_size; // read-only pages after the nametable RAM, rebuilt by the mapper (not saved): MMC5's fill mode, ROM nametables
};

// only the parts of the RAM that the cart can reach, in 1 KiB multiples
MITE_COLD static PoolLayout pool_layout(const CartConfig& cart)
{
    return {
        (u32)max<u8>(cart.prg_ram_bank_count, 1) << 13, // no PRG RAM: open bus
        (cart.chip_ram_size != 0 && cart.mapper_id == 85) ? 5_KiB : (u32)align_up(cart.chip_ram_size, 1_KiB),
        cart.chr_ram_size != 0 ? (u32)cart.chr_ram_bank_count << cart.chr_bits : 1_KiB, // CHR ROM only: disconnected reads
        ((cart.mapper_id == 111) ? 4_KiB : 0) + ((cart.mapper_id == 5) ? 1_KiB : 0) + ((cart.default_nametable_layout == NAMETABLE_LAYOUT_FOUR_SCREEN) ? 4_KiB : 2_KiB),
        ((cart.mapper_id == 5) ? 1_KiB : 0) + ((cart.mapper_id == 19 || cart.mapper_id == 35 || cart.mapper_id == 68 || cart.mapper_id == 209 || cart.mapper_id == 211) ? 2_KiB : 0),
    };
}

u32 mem_pool_size(const CartConfig& cart)
{
    auto layout = pool_layout(cart);
    return layout.prg_ram_size + layout.chip_ram_size + layout.chr_ram_size + layout.vram_size + layout.vram_fill_size;
}

MITE_COLD Span<byte> mem_pool()
{
    return byte_span(pool, sizeof(pool));
}

// the PRG RAM the cart can reach
static u32 prg_ram_used_size(const CartConfig& cart)
{
    return min(cart.prg_ram_size, (u32)cart.prg_ram_bank_count << 13);
}

MITE_COLD static Span<u8> battery_ram(const CartConfig& cart)
{
    // with volatile PRG RAM too, the battery keeps the second chip on SOROM / SZROM, the first on ETROM
    u32 size = min(cart.prg_nvram_size, prg_ram_used_size(cart));
    u32 offset = cart.mapper_id == 1 ? prg_ram_used_size(cart) - size : 0;
    if (cart.chip_nvram_size != 0) {
        // as other emulators keep it, after the PRG RAM
        offset = pool_layout(cart).prg_ram_size - size;
        size += cart.chip_nvram_size;
    }
    return {pool + offset, size};
}

MITE_COLD Span<byte> mem_battery_ram()
{
    return byte_span(battery_ram(cart));
}

MITE_COLD u32 mem_battery_ram_size(const CartConfig& cart)
{
    return (u32)battery_ram(cart).size();
}

MITE_COLD u8* mem_chip_ram()
{
    return prg_ram + pool_layout(cart).prg_ram_size;
}

MITE_COLD u8* mem_prg_ram()
{
    return prg_ram;
}

MITE_COLD Span<u8> mem_open_bus()
{
    MITE_ASSERT(cart.prg_ram_bank_count == 0);
    return {prg_ram, 8_KiB};
}

MITE_COLD void mem_hard_reset()
{
    auto layout = pool_layout(cart);
    prg_ram = pool;
    chr_ram = prg_ram + layout.prg_ram_size + layout.chip_ram_size;
    vram = chr_ram + layout.chr_ram_size;
    MITE_ASSERT(vram + layout.vram_size + layout.vram_fill_size <= pool + sizeof(pool));
    vram_read_only_pages = layout.vram_fill_size ? (0x0F << (layout.vram_size >> 10)) & 0x0F : 0x00;
    vram_write_layout = 0xFF; // page 3

    MITE_ASSERT(reinterpret_cast<uintptr_t>(ram) % 1024 == 0);
    MITE_ASSERT(reinterpret_cast<uintptr_t>(pool) % 1024 == 0);

    memset(ram, 0x00, sizeof(ram));
    auto kept = battery_ram(cart);
    memset(pool, 0x00, kept.begin() - pool);
    memset(kept.end(), 0x00, pool + sizeof(pool) - kept.end());

    if (cart.chr_ram_size == 0) {
        // Every CHR bank points here when disconnected: a read gets the address's low byte, floating
        // on the bus. Bit 0 is set on all carts, though only the board of Mighty Bomb Jack's first version
        // pulls it up, as that game needs $0000 to read as nonzero and the others' checks pass either
        // way.
        for (u32 i = 0; i < 1_KiB; i++) {
            chr_ram[i] = (u8)i | 1;
        }
    }

    if (cart.prg_ram_bank_count == 0) {
        // no PRG RAM: the buffer serves $6000-$7FFF open bus reads, approximated by the address high byte (Low G Man)
        for (u32 i = 0; i < 8_KiB; i++) {
            prg_ram[i] = (u8)(0x60 + (i >> 8));
        }
    } else if (cart.trainer != nullptr) {
        // over any battery RAM there: the game runs from it
        memcpy(prg_ram + (0x1000 & cart.prg_ram_bits_mask), cart.trainer, 512);
    }

    notifications_enabled = false;

    mem_banks.prg_r = {0, (cart.prg_ram_bank_count == 0) ? BANK_BINDING_DISCONNECTED : BANK_BINDING_RAM};
    for (auto& prg_bank : mem_banks.prg) {
        prg_bank = {0, BANK_BINDING_ROM};
    }
    for (auto& chr_bank : mem_banks.chr) {
        chr_bank = {0, (cart.chr_rom == nullptr) ? BANK_BINDING_RAM : BANK_BINDING_ROM};
    }
    memcpy(mem_banks.chr_bg, mem_banks.chr, sizeof(mem_banks.chr_bg));
    mem_banks.vram = 0;
    mem_banks.chr_bg_separate = false;
    ext_attributes = {};
    vertical_split = {};

    ram_data = ram;
    update_vram_bank_pointer();
    update_prg_r_bank_pointer();
    update_prg_bank_pointers();
    update_chr_bank_pointers();
}

void mem_enable_notifications()
{
    notifications_enabled = true;
}

static void update_vram_bank_pointer()
{
    if (notifications_enabled) {
        ppu_vram_bank_will_change();
    }
    // used for mapper 111, but each page is only 4 KiB instead of 8 KiB because we don't simulate the bonus RAM
    vram_data = vram + mem_banks.vram * 4_KiB;
}

void set_vram_bank_index(u8 index)
{
    u8 bank_index = index & 0x01;
    if (mem_banks.vram == bank_index) {
        return;
    }

    mem_banks.vram = bank_index;
    update_vram_bank_pointer();
}

void update_prg_r_bank_pointer()
{
    bool has_prg_ram = cart.prg_ram_bank_count != 0;
    if (mem_banks.prg_r.kind == BANK_BINDING_ROM) {
        MITE_ASSERT(cart.prg_rom_bits == 13); // PRG ROM banks should be 8 KiB
        prg_r_data = cart.prg_rom + ((mem_banks.prg_r.index % cart.prg_rom_bank_count) << 13);
    } else if (has_prg_ram) {
        prg_r_data = prg_ram + ((mem_banks.prg_r.index % cart.prg_ram_bank_count) << 13); // stays readable when disconnected
    } else {
        prg_r_data = prg_ram; // open bus
    }
    prg_r_data_writable = (mem_banks.prg_r.kind == BANK_BINDING_RAM && has_prg_ram) ? const_cast<u8*>(prg_r_data) : nullptr;
}

void update_prg_bank_pointers()
{
    // $8000-$FFFF (32 KiB) in 8 KiB chunks
    u32 offset = 0;
    for (u8 i = 0; i < 4; i++) {
        const auto& bank = mem_banks.prg[i >> (cart.prg_rom_bits - 13)];
        const u8* data;
        if (bank.kind >= BANK_BINDING_RAM) {
            MITE_ASSERT(cart.prg_rom_bits == 13); // PRG ROM banks should be 8 KiB
            data = prg_ram + ((bank.index % cart.prg_ram_bank_count) << 13) + offset;
        } else {
            MITE_ASSERT(bank.kind == BANK_BINDING_ROM); // disconnecting $8000-$FFFF is unsupported
            data = cart.prg_rom + ((bank.index % cart.prg_rom_bank_count) << cart.prg_rom_bits) + offset;
        }
        prg_data[4 + i] = data - (0x8000 + i * 8_KiB);
        prg_data_writable[i] = (bank.kind == BANK_BINDING_RAM) ? const_cast<u8*>(data) : nullptr;

        offset += 8_KiB;
        if (offset == (1u << cart.prg_rom_bits)) {
            offset = 0;
        }
    }
}

void update_chr_bank_pointers()
{
    auto bank_data = [](const BankBinding& bank, u32 offset) -> const u8* {
        if (bank.kind == BANK_BINDING_ROM) {
            return cart.chr_rom + ((bank.index % cart.chr_rom_bank_count) << cart.chr_bits) + offset;
        }
        if (bank.kind >= BANK_BINDING_RAM) {
            return chr_ram + ((bank.index % cart.chr_ram_bank_count) << cart.chr_bits) + offset;
        }
        MITE_ASSERT(bank.kind == BANK_BINDING_DISCONNECTED);
        MITE_ASSERT(cart.chr_rom != nullptr);
        return chr_ram; // unused with CHR ROM, filled on reset
    };

    // $0000-$1FFF (8 KiB) in 1 KiB chunks
    const u8* data[8];
    u8* data_writable[8];
    const u8* bg_data[8];
    u32 offset = 0;
    for (u8 i = 0; i < 8; i++) {
        u8 slot = i >> (cart.chr_bits - 10);
        const auto& bank = mem_banks.chr[slot];
        data[i] = bank_data(bank, offset);
        data_writable[i] = (bank.kind == BANK_BINDING_RAM) ? const_cast<u8*>(data[i]) : nullptr;
        bg_data[i] = mem_banks.chr_bg_separate ? bank_data(mem_banks.chr_bg[slot], offset) : data[i];

        offset += 1_KiB;
        if (offset == (1u << cart.chr_bits)) {
            offset = 0;
        }
    }

    if (notifications_enabled) {
        ppu_chr_banks_will_change(bg_data);
    }
    memcpy(chr_data, data, sizeof(chr_data));
    memcpy(chr_data_writable, data_writable, sizeof(chr_data_writable));
    memcpy(chr_bg_data, bg_data, sizeof(chr_bg_data));
}

// the 4 KiB CHR banks' mask, for the MMC5's banks that ignore the CHR mode
static u32 chr_4k_bank_mask()
{
    u32 chr_size = cart.chr_rom ? cart.chr_rom_size : ((u32)cart.chr_ram_bank_count << cart.chr_bits);
    return max<u32>(chr_size >> 12, 1) - 1;
}

static const u8* chr_4k_bank(u32 index)
{
    return (cart.chr_rom ? cart.chr_rom : chr_ram) + ((index & chr_4k_bank_mask()) << 12);
}

void set_ext_attributes(const u8* data, u8 chr_upper_bits)
{
    if (notifications_enabled) {
        ppu_chr_banks_will_change();
    }
    ext_attributes = {data, chr_4k_bank(chr_upper_bits << 6), (u8)(chr_4k_bank_mask() & 0x3F)};
}

void set_vertical_split(const u8* exram, u8 mode, u8 scroll, u8 chr_bank)
{
    if (notifications_enabled) {
        ppu_chr_banks_will_change();
    }
    vertical_split = {exram, chr_4k_bank(chr_bank), mode, scroll};
}

template <typename Serializer>
MITE_COLD void mem_serialize(Serializer& s)
{
    auto layout = pool_layout(cart);
    u32 prg_ram_size = prg_ram_used_size(cart);
    u32 chr_ram_size = cart.chr_ram_size != 0 ? layout.chr_ram_size : 0;

    s(ram);
    s(vram, layout.vram_size);
    s(prg_ram, prg_ram_size);
    s(prg_ram + layout.prg_ram_size, cart.chip_ram_size);
    s(chr_ram, chr_ram_size);
    s(mem_banks);

    if constexpr (std::is_same_v<Serializer, Deserializer>) {
        notifications_enabled = false;
        update_vram_bank_pointer();
        update_prg_r_bank_pointer();
        update_prg_bank_pointers();
        update_chr_bank_pointers();
        notifications_enabled = true;
    } else {
        MITE_ASSERT(notifications_enabled);
    }
}

template void mem_serialize<Serializer>(Serializer& s);
template void mem_serialize<Deserializer>(Deserializer& s);

} // namespace mite
