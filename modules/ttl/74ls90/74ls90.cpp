// 74LS90: a flip-flop that divides by two and a counter that divides by five. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS940A). R01 and R02 both high clear it; R91 and R92 both high set it to nine, and
// win over the clear. For a decade counter QA goes to CKB; for a square wave at a tenth, QD goes to CKA.
#include "../ripple.h"

namespace {

const char *const kPins[] = {"CKA", "CKB", "R01", "R02", "QA", "QB", "QC", "QD", "VCC", "GND", "R91", "R92"};

class Chip : public theseus::Ripple {
  public:
    explicit Chip(const theseus::Params &)
        : Ripple({5, true, {5, 12, 18}, {5, 12, 21}, {9, 22, 35}, {9, 22, 35}, {10, 26, 40}}) {}
};

} // namespace

THESEUS_MODULE("74ls90", Chip, kPins)
