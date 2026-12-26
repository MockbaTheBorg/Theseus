// 74198: 8-bit bidirectional universal shift register, standard TTL. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS123); the shortest delays are estimates.
#include "../universal_shift.h"

namespace {

const char *const kPins[] = {"CLR", "SR", "A", "B", "C", "D", "E", "F", "G", "H", "SL", "S0", "S1",
                             "CLK", "QA", "QB", "QC", "QD", "QE", "QF", "QG", "QH", "VCC", "GND"};

class Chip : public theseus::UniversalShift<8> {
  public:
    explicit Chip(const theseus::Params &) : UniversalShift({{8, 17, 26}, {10, 23, 35}, 20, 30}) {}
};

} // namespace

THESEUS_MODULE("74198", Chip, kPins)
