#pragma once

namespace mite {

// Whether a card answered when FatFs last tried to mount it, even if that failed
bool sd_card_found();

// Speeds up an operation that only reads: between these calls, consecutive sectors are read in one
// go, without paying the latency of the card each time. The calls can be nested.
void sd_card_begin_stream();
void sd_card_end_stream();

} // namespace mite
