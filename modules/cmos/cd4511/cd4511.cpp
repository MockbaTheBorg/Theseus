// CD4511: BCD to seven-segment latch, decoder and LED driver. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4511B); the shortest delays are estimates. A segment output goes high to light its
// segment and can source 25 mA. LE high holds the last data. LT low lights all; BI low blanks. 6 and 9 have no
// tails.
#include "../segments4000.h"

namespace {

class Chip : public theseus::Segments4000 {
  public:
    explicit Chip(const theseus::Params &) : Segments4000({false, {200, 520, 1040}, {100, 300, 600}}) {}
};

} // namespace

THESEUS_MODULE("cd4511", Chip, theseus::kSegments4511Pins)
