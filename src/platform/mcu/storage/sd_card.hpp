#pragma once

namespace mite {

// Speeds up an operation that only reads: between these calls, consecutive sectors are read in one
// go, without paying the latency of the card each time. The calls can be nested.
void sd_card_begin_stream();
void sd_card_end_stream();

} // namespace mite
