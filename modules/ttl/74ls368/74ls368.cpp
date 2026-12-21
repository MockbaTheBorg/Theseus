// 74LS368A: six inverting bus drivers with three-state outputs, in groups of four and two.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet; the delays of the 'LS368A are estimates near those of the 'LS367A.
#include "../buffers.h"

namespace {

const char *const kPins[] = {"1A1", "1A2", "1A3", "1A4", "2A1", "2A2", "1Y1", "1Y2",
                             "1Y3", "1Y4", "2Y1", "2Y2", "1OE", "2OE", "VCC", "GND"};

class Chip : public theseus::Buffers {
  public:
    explicit Chip(const theseus::Params &) : Buffers({{4, 10, 18}, {8, 20, 40}, {5, 15, 35}, true, 4, 2}) {}
};

} // namespace

THESEUS_MODULE("74ls368", Chip, kPins)
