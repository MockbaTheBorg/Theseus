// 74LS194A: 4-bit bidirectional universal shift register. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS075); the shortest delays are estimates.
#include "../universal_shift.h"

namespace {

const char *const kPins[] = {"CLR", "SR", "A", "B", "C", "D", "SL", "S0", "S1", "CLK", "QA", "QB", "QC", "QD", "VCC", "GND"};

class Chip : public theseus::UniversalShift<4> {
  public:
    explicit Chip(const theseus::Params &) : UniversalShift({{7, 17, 26}, {8, 19, 30}, 20, 30}) {}
};

} // namespace

THESEUS_MODULE("74ls194", Chip, kPins)
