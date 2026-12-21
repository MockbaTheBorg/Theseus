// 74LS280: 9-bit odd/even parity generator and checker. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS152); the delays are estimates near those of the datasheet. EVEN is high when an even
// number of the inputs A to I are high, ODD when an odd number is.
#include "../combinational.h"

#include <bit>

namespace {

const char *const kPins[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "EVEN", "ODD", "VCC", "GND"};

std::uint64_t parity(std::uint64_t in) { return std::popcount(in & 0x1ff) & 1 ? 2 : 1; }

class Chip : public theseus::Combinational {
  public:
    explicit Chip(const theseus::Params &) : Combinational({9, 2, parity, {12, 33, 50}}) {}
};

} // namespace

THESEUS_MODULE("74ls280", Chip, kPins)
