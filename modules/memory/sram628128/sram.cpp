// 628128 static RAM. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../sram.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9", "A10",
                             "A11", "A12", "A13", "A14", "A15", "A16", "D0", "D1", "D2", "D3", "D4",
                             "D5",  "D6",  "D7",  "CS1", "CS2", "OE",  "WE", "VCC", "GND"};

class Ram : public theseus::Sram {
  public:
    explicit Ram(const theseus::Params &p) : Ram(p.num("access_ns", 70)) {}

  private:
    explicit Ram(double t) : Sram(kPins, std::size(kPins), 17, 8, {t, t, t * 0.5, 25, t * 0.7, t * 0.43}) {}
};

} // namespace

THESEUS_MODULE("628128", Ram, kPins)
