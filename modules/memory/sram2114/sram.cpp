// 2114 static RAM. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Timing of the Intel 2114A (1979).
#include "../sram.h"

#include <stdexcept>

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5",  "A6", "A7",  "A8",
                             "A9", "D0", "D1", "D2", "D3", "CS",  "WE", "VCC", "GND"};

theseus::SramTiming timing(int access) {
    switch (access) {
    case 100: return {100, 70, 0, 30, 75, 70};
    case 120: return {120, 70, 0, 35, 75, 70};
    case 150: return {150, 70, 0, 40, 90, 90};
    case 200: return {200, 70, 0, 50, 120, 120};
    case 250: return {250, 85, 0, 60, 135, 135};
    }
    throw std::runtime_error("2114: there is no such speed grade");
}

class Ram : public theseus::Sram {
  public:
    explicit Ram(const theseus::Params &p)
        : Sram(kPins, std::size(kPins), 10, 4, timing(static_cast<int>(p.num("access_ns", 200)))) {}
};

} // namespace

THESEUS_MODULE("2114", Ram, kPins)
