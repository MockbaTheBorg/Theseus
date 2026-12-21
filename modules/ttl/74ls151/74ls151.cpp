// 74LS151: 8-to-1 line data selector with true and inverted outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS054); the delays are estimates near those of the datasheet. A high G turns Y low.
#include "../combinational.h"

namespace {

const char *const kPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "A", "B", "C", "G", "Y", "W", "VCC", "GND"};

std::uint64_t select(std::uint64_t in) {
    const bool y = !(in >> 11 & 1) && (in >> (in >> 8 & 7) & 1);
    return y ? 1 : 2;
}

class Chip : public theseus::Combinational {
  public:
    explicit Chip(const theseus::Params &) : Combinational({12, 2, select, {7, 20, 38}}) {}
};

} // namespace

THESEUS_MODULE("74ls151", Chip, kPins)
