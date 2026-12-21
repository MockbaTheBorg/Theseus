// 74LS85: 4-bit magnitude comparator that can be cascaded. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS123); the delays are estimates near those of the datasheet. When A and B are equal
// the outputs follow the cascade inputs: A=B wins, and with neither A>B nor A<B in, both of those outputs go high.
#include "../combinational.h"

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "A3", "B0", "B1", "B2", "B3", "IA<B", "IA=B", "IA>B",
                             "A<B", "A=B", "A>B", "VCC", "GND"};

std::uint64_t compare(std::uint64_t in) {
    const unsigned a = in & 15, b = in >> 4 & 15;
    const bool lt = in >> 8 & 1, eq = in >> 9 & 1, gt = in >> 10 & 1;
    if (a != b)
        return a < b ? 1 : 4;
    return (!gt && !eq ? 1u : 0u) | (eq ? 2u : 0u) | (!lt && !eq ? 4u : 0u);
}

class Chip : public theseus::Combinational {
  public:
    explicit Chip(const theseus::Params &) : Combinational({11, 3, compare, {8, 23, 36}}) {}
};

} // namespace

THESEUS_MODULE("74ls85", Chip, kPins)
