// 74HC165: 8-bit shift register with parallel load and serial outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SCLS116H); the shortest delays are estimates, at 4.5 V.
#include "../loadshift.h"

namespace {

class Chip : public theseus::LoadShift {
  public:
    explicit Chip(const theseus::Params &) : LoadShift({{5, 15, 30}, {7, 20, 30}, {5, 15, 30}, 16, 8}) {}
};

} // namespace

THESEUS_MODULE("74hc165", Chip, theseus::kLoadShiftPins)
