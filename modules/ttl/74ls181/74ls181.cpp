// 74LS181: 4-bit arithmetic logic unit. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS136); the delays are estimates near those of the datasheet. Read with active-high
// data. Each bit makes two terms from A, B and S3..S0, as the chip does: t1 = A OR (B AND S0) OR (NOT B AND S1),
// t2 = (A AND NOT B AND S2) OR (A AND B AND S3). With M low, F = t1 PLUS t2 PLUS the carry, where CN low brings a
// carry in and CN+4 low sends one out; with M high, F = NOT (t1 XOR t2). P is low when t1 is all ones, G when t1
// PLUS t2 carries alone, and the open collector A=B lets go when F is all ones.
#include "../combinational.h"

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "A3", "B0", "B1", "B2", "B3", "S0", "S1", "S2", "S3", "M", "CN",
                             "F0", "F1", "F2", "F3", "A=B", "P", "CN+4", "G", "VCC", "GND"};

std::uint64_t alu(std::uint64_t in) {
    const unsigned a = in & 15, b = in >> 4 & 15, s = in >> 8 & 15;
    const unsigned all = 15, nb = ~b & 15;
    const unsigned t1 = a | (s & 1 ? b : 0) | (s & 2 ? nb : 0), t2 = (s & 4 ? a & nb : 0) | (s & 8 ? a & b : 0);
    const unsigned sum = t1 + t2 + ((in >> 13 & 1) ? 0 : 1);
    const unsigned f = (in >> 12 & 1) ? ~(t1 ^ t2) & all : sum & all;
    return f | (f == all ? 16u : 0u) | (t1 == all ? 0u : 32u) | (sum > all ? 0u : 64u) | (t1 + t2 > all ? 0u : 128u);
}

class Chip : public theseus::Combinational {
  public:
    explicit Chip(const theseus::Params &) : Combinational({14, 8, alu, {8, 22, 40}, 1u << 4}) {}
};

} // namespace

THESEUS_MODULE("74ls181", Chip, kPins)
