// MP7512: two changeover switches. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"A1", "A2", "S1", "OUT1", "S2", "S3", "OUT2", "S4", "VDD", "GND", "VSS",
                             "NC5", "NC6", "NC8", "ON1", "ON2", "ON3", "ON4"};

class Switches : public Module {
  public:
    explicit Switches(const Params &) {}
    void start() override {
        for (int i = 0; i < 2; i++) {
            sensitive(i);
            drive(14 + 2 * i, bit(i), 0);
            drive(15 + 2 * i, !bit(i), 0);
        }
    }
    void on_change() override {
        for (int i = 0; i < 2; i++) {
            if (!changed(i))
                continue;
            const Time at = Delay{150, 300, 600}.at(corner()); // the datasheet has only the typical one
            drive(14 + 2 * i, bit(i), bit(i) ? at : at / 2);   // break before make
            drive(15 + 2 * i, !bit(i), bit(i) ? at / 2 : at);
        }
    }
};

} // namespace

THESEUS_MODULE("mp7512", Switches, kPins)
