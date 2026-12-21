// 74LS175: four D flip-flops with clear and inverted outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet; the shortest delays are estimates.
#include "../dflipflops.h"

namespace {

const char *const kPins[] = {"D1", "D2", "D3", "D4", "Q1", "Q2", "Q3", "Q4", "QN1", "QN2", "QN3", "QN4", "CLK", "CLR", "VCC", "GND"};

class Chip : public theseus::DFlipFlops {
  public:
    explicit Chip(const theseus::Params &) : DFlipFlops({4, true, {8, 20, 30}, {9, 23, 35}, 20, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls175", Chip, kPins)
