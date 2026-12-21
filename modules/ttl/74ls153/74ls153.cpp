// 74LS153: two 4-to-1 line data selectors with common select inputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS072); the delays are estimates near those of the datasheet. A high G turns its Y low.
#include "../combinational.h"

namespace {

const char *const kPins[] = {"1C0", "1C1", "1C2", "1C3", "2C0", "2C1", "2C2", "2C3", "A", "B", "1G", "2G",
                             "1Y", "2Y", "VCC", "GND"};

std::uint64_t select(std::uint64_t in) {
    const unsigned s = in >> 8 & 3;
    const bool y1 = !(in >> 10 & 1) && (in >> s & 1), y2 = !(in >> 11 & 1) && (in >> (4 + s) & 1);
    return (y1 ? 1u : 0u) | (y2 ? 2u : 0u);
}

class Chip : public theseus::Combinational {
  public:
    explicit Chip(const theseus::Params &) : Combinational({12, 2, select, {7, 19, 29}}) {}
};

} // namespace

THESEUS_MODULE("74ls153", Chip, kPins)
