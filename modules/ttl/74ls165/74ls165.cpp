// 74LS165A: 8-bit shift register with parallel load and serial outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS062D); the shortest delays are estimates.
#include "../loadshift.h"

namespace {

class Chip : public theseus::LoadShift {
  public:
    explicit Chip(const theseus::Params &) : LoadShift({{6, 16, 31}, {8, 21, 35}, {7, 18, 27}, 45, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls165", Chip, theseus::kLoadShiftPins)
