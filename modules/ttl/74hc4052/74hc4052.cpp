// 74HC4052: two analog multiplexers, one of four, with common selects. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SCHS122); delays at 5 V, the shortest ones estimates. S1 S0 connect X to one of X0..X3
// and Y to one of Y0..Y3 while E is low. The signals may swing from VEE up to VCC.
#include "../analogmux.h"
#include "../timing.h"

namespace {

const char *const kPins[] = {"X0", "X1", "X2", "X3", "Y0", "Y1", "Y2", "Y3", "X",  "Y",  "S0", "S1", "E",  "VCC",
                             "GND", "VEE", "W0", "W1", "W2", "W3", "W4", "W5", "W6", "W7"};

unsigned two_of_four(unsigned s) { return 0x11u << s; }

class Chip : public theseus::AnalogMux<theseus::FixedTimes> {
  public:
    explicit Chip(const theseus::Params &) : AnalogMux({10, 2, 16, 8, 13, 14, two_of_four, {9, 27, 54}, {6, 33, 66}}) {}
};

} // namespace

THESEUS_MODULE("74hc4052", Chip, kPins)
