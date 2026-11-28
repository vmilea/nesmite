#include <platform/common/storage/nes20_db.hpp>
#include <base/crc32.hpp>
#include <base/log.hpp>
#include <cstddef>
#include <cstring>

namespace mite {

MITE_COLD bool Nes20DbHeader::valid(u32 size) const
{
    u32 checked = offsetof(Nes20DbHeader, format);
    if (magic != NES20_DB_MAGIC || format != NES20_DB_FORMAT || count > 0xFFFF || header_count > NES20_DB_BUCKETS || board_count > 1u << NES20_DB_BOARD_BITS || sizes_count > 1u << NES20_DB_SIZES_BITS || extras_count > 1u << NES20_DB_EXTRAS_BITS) {
        return false;
    }
    u32 db_size = (u32)(extras() - reinterpret_cast<const byte*>(this)) + extras_count * NES20_DB_EXTRAS_SIZE;
    return db_size <= size && check == crc32(reinterpret_cast<const byte*>(this) + checked, db_size - checked);
}

MITE_COLD RomCrcs::RomCrcs(const byte* ines_header, u32 file_size)
{
    auto data_size = ines_data_size(ines_header);
    if (data_size && data_size.value() < file_size - INES_HEADER_SIZE) {
        sized_size = data_size.value();
    }
}

MITE_COLD void RomCrcs::add(Span<const byte> data)
{
    auto p = data.begin();
    u32 size = (u32)data.size();
    if (added < sized_size && sized_size <= added + size) {
        u32 before = sized_size - added;
        sized = crc32(p, before, whole);
        whole = crc32(p + before, size - before, sized);
    } else {
        whole = crc32(p, size, whole);
    }
    added += size;
}

MITE_COLD std::optional<Nes20Match> nes20_db_find(const Nes20DbHeader& db, const RomCrcs& crcs)
{
    // by the whole, then by the sized part: the CRC's bucket, then its header
    for (u32 sized = 0; sized < (crcs.sized_size != 0 ? 2u : 1u); sized++) {
        u32 crc = sized ? crcs.sized : crcs.whole;
        const u16* bucket = db.buckets() + (crc >> (32 - NES20_DB_BUCKET_BITS));
        for (u32 i = bucket[0]; i < bucket[1]; i++) {
            u32 record = db.records()[i];
            if (record >> NES20_DB_BUCKET_BITS != (crc & (~0u >> NES20_DB_BUCKET_BITS))) {
                continue;
            }
            Nes20Match match = {{byte{'N'}, byte{'E'}, byte{'S'}, byte{0x1A}}, INES_HEADER_SIZE + (sized ? crcs.sized_size : crcs.added), crc};
            u32 header = db.headers()[record & (NES20_DB_BUCKETS - 1)];
            const byte* board = db.boards() + (header >> (NES20_DB_SIZES_BITS + NES20_DB_EXTRAS_BITS)) * NES20_DB_BOARD_SIZE;
            const byte* sizes = db.sizes() + (header >> NES20_DB_EXTRAS_BITS & ((1u << NES20_DB_SIZES_BITS) - 1)) * NES20_DB_SIZES_SIZE;
            const byte* extras = db.extras() + (header & ((1u << NES20_DB_EXTRAS_BITS) - 1)) * NES20_DB_EXTRAS_SIZE;
            memcpy(match.ines_header + 4, sizes, 2);
            memcpy(match.ines_header + 6, board, NES20_DB_BOARD_SIZE);
            memcpy(match.ines_header + 9, sizes + 2, NES20_DB_SIZES_SIZE - 2);
            memcpy(match.ines_header + 12, extras, NES20_DB_EXTRAS_SIZE);
            if (sized) {
                MITE_LOGI("Header from the DB for ROM %08X, without the %u bytes appended", (uint)crc, (uint)(crcs.added - crcs.sized_size));
            } else {
                MITE_LOGI("Header from the DB for ROM %08X", (uint)crc);
            }
            return match;
        }
    }
    return std::nullopt;
}

} // namespace mite
