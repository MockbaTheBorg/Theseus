// 74LS93: a flip-flop that divides by two and a ripple counter that divides by eight. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS940A). CKB counts QB, QB the stage of QC and QC that of QD. While R01 and R02 are
// both high, all outputs are low and nothing counts. For four bits, QA goes to CKB.
#include "../ripple.h"

namespace {

const char *const kPins[] = {"CKA", "CKB", "R01", "R02", "QA", "QB", "QC", "QD", "VCC", "GND"};

class Chip : public theseus::Ripple {
  public:
    explicit Chip(const theseus::Params &)
        : Ripple({8, false, {5, 12, 18}, {5, 12, 21}, {9, 22, 35}, {14, 34, 51}, {10, 26, 40}}) {}
};

} // namespace

THESEUS_MODULE("74ls93", Chip, kPins)
