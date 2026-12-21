// ADG411: four switches that close for a low level. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"IN1", "IN2", "IN3", "IN4", "S1", "D1", "S2", "D2", "S3", "D3", "S4", "D4",
                             "VDD", "VL", "GND", "VSS", "ON1", "ON2", "ON3", "ON4"};

class Switches : public Module {
  public:
    explicit Switches(const Params &) {}
    void start() override {
        for (int i = 0; i < 4; i++) {
            sensitive(i);
            drive(16 + i, !bit(i), 0);
        }
    }
    void on_change() override {
        for (int i = 0; i < 4; i++)
            if (changed(i)) // opens faster than it closes
                drive(16 + i, !bit(i), (bit(i) ? Delay{50, 100, 145} : Delay{60, 110, 175}).at(corner()));
    }
};

} // namespace

THESEUS_MODULE("adg411", Switches, kPins)
