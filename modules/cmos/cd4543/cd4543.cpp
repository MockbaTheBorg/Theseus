// CD4543: BCD to seven-segment latch, decoder and LCD driver. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4543B); the shortest delays are estimates. LD high lets the data in, low holds it. BI
// high blanks. The outputs are the segments XOR PH: for an LCD, drive PH and the backplane with the same square
// wave, so that lit segments see it inverted. For LEDs, PH is low for common cathode, high for common anode.
#include "../segments4000.h"

namespace {

class Chip : public theseus::Segments4000 {
  public:
    explicit Chip(const theseus::Params &) : Segments4000({true, {200, 500, 1000}, {150, 400, 800}}) {}
};

} // namespace

THESEUS_MODULE("cd4543", Chip, theseus::kSegments4543Pins)
