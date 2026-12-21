// 74LS283: 4-bit binary full adder with fast carry. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS095); the delays are estimates near those of the datasheet.
#include "../combinational.h"

namespace {

const char *const kPins[] = {"A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4", "C0", "S1", "S2", "S3", "S4", "C4", "VCC", "GND"};

std::uint64_t add(std::uint64_t in) { return (in & 15) + (in >> 4 & 15) + (in >> 8 & 1); }

class Chip : public theseus::Combinational {
  public:
    explicit Chip(const theseus::Params &) : Combinational({9, 5, add, {6, 16, 24}}) {}
};

} // namespace

THESEUS_MODULE("74ls283", Chip, kPins)
