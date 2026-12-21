// 74LS174: six D flip-flops with clear. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet; the shortest delays are estimates.
#include "../dflipflops.h"

namespace {

const char *const kPins[] = {"D1", "D2", "D3", "D4", "D5", "D6", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "CLK", "CLR", "VCC", "GND"};

class Chip : public theseus::DFlipFlops {
  public:
    explicit Chip(const theseus::Params &) : DFlipFlops({6, false, {8, 20, 30}, {9, 23, 35}, 20, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls174", Chip, kPins)
