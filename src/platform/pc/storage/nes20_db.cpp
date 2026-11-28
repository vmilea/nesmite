#include <platform/common/storage/nes20_db.hpp>
#include <base/log.hpp>
#include <platform/common/storage/io.hpp>
#include <cstring>

namespace mite {

static constexpr const char* NES20_DB_PATH = "nes20.db";

MITE_COLD bool load_nes20_db(DataBuffer& out_db)
{
    if (IOResult read = read_file(NES20_DB_PATH, out_db); read != IO_OK) {
        if (read == IO_NOT_FOUND) {
            MITE_LOGE("No %s", NES20_DB_PATH);
        }
        return false;
    }
    auto header = reinterpret_cast<const Nes20DbHeader*>(out_db.data());
    if (out_db.size() < sizeof(*header) || !header->valid((u32)out_db.size())) {
        MITE_LOGE("%s is invalid or from another version", NES20_DB_PATH);
        return false;
    }
    return true;
}

MITE_COLD void apply_nes20_db(const DataBuffer& db, DataBuffer& rom)
{
    if (db.is_empty() || rom.size() < INES_HEADER_SIZE) {
        return;
    }
    RomCrcs crcs(rom.data(), (u32)rom.size());
    crcs.add(rom.span().sub(INES_HEADER_SIZE));
    if (auto match = nes20_db_find(*reinterpret_cast<const Nes20DbHeader*>(db.data()), crcs)) {
        memcpy(rom.data(), match->ines_header, INES_HEADER_SIZE);
        rom.resize(match->size);
    }
}

} // namespace mite
