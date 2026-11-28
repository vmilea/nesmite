#pragma once

namespace mite {

// Between these, consecutive sectors read one at a time go as one multi-block read left open between
// them, which spares the card's latency on each. Any other card access first ends it. They're for an
// operation that only reads, leaving the card idle at its end, and nest: the outermost pair counts.
// Without a card, they do nothing.
void sd_card_begin_stream();
void sd_card_end_stream();

} // namespace mite
