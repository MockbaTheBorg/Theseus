// 7492: a flip-flop that divides by two and a counter that divides by six. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS940A). CKB counts QB and QC through 0, 1 and 2, and each third count turns QD.
// R0(1) and R0(2) both high clear it. For a divide by twelve QA goes to CKB.
#include "../ripple.h"

namespace {

const char *const kPins[] = {"CKA", "CKB", "R01", "R02", "QA", "QB", "QC", "QD", "VCC", "GND"};

class Chip : public theseus::Ripple {
  public:
    explicit Chip(const theseus::Params &)
        : Ripple({6, false, {6, 12, 18}, {6, 12, 21}, {6, 12, 21}, {11, 23, 35}, {13, 26, 40}}) {}
};

} // namespace

THESEUS_MODULE("7492", Chip, kPins)
