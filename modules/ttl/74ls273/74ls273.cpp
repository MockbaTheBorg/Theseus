// 74LS273: eight D flip-flops with clear. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet; the shortest delays are estimates.
#include "../dflipflops.h"

namespace {

const char *const kPins[] = {"D1", "D2", "D3", "D4", "D5", "D6", "D7", "D8", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "Q8", "CLK", "CLR", "VCC", "GND"};

class Chip : public theseus::DFlipFlops {
  public:
    explicit Chip(const theseus::Params &) : DFlipFlops({8, false, {7, 18, 27}, {7, 18, 27}, 20, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls273", Chip, kPins)
