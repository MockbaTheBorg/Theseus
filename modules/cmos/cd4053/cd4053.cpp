// CD4053: three analog switches, one of two each. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4051B), at 5 V and faster with VDD; the shortest delays are estimates. While INH is
// low, A connects X to X1 when high and to X0 when low; B does the same for Y and C for Z. The signals may swing
// from VEE up to VDD.
#include "../../ttl/analogmux.h"
#include "theseus/cmos.h"

namespace {

const char *const kPins[] = {"X0", "X1", "Y0", "Y1", "Z0", "Z1", "X", "Y", "Z", "A", "B", "C", "INH", "VDD", "VSS", "VEE",
                             "W0", "W1", "W2", "W3", "W4", "W5"};

unsigned one_of_two(unsigned s) { return (s & 1 ? 2u : 1u) | (s & 2 ? 8u : 4u) | (s & 4 ? 32u : 16u); }

class Chip : public theseus::AnalogMux<theseus::Cd4000> {
  public:
    explicit Chip(const theseus::Params &) : AnalogMux({9, 3, 16, 6, 13, 14, one_of_two, {120, 360, 720}, {150, 400, 800}}) {}
};

} // namespace

THESEUS_MODULE("cd4053", Chip, kPins)
