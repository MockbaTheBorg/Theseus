// Am26S12 quad bus transceiver. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The bus pin goes low while the input is high and both enables are low. The receiver inverts the bus.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"I0", "B0", "Z0", "I1", "B1", "Z1", "I2", "B2", "Z2", "I3", "B3", "Z3", "E1", "E2", "VCC", "GND"};
enum { I = 0, B, Z, E1 = 12, E2 };

class Transceivers : public Module {
  public:
    explicit Transceivers(const Params &) {}

    void start() override {
        for (int i = 0; i < 4; i++) {
            sensitive(3 * i + I);
            sensitive(3 * i + B);
        }
        sensitive(E1);
        sensitive(E2);
    }

    void on_change() override {
        const bool enable = changed(E1) || changed(E2), on = !bit(E1) && !bit(E2);
        for (int i = 0; i < 12; i += 3) {
            if (enable || changed(i + I)) {
                const bool low = on && bit(i + I);
                const Time delay = (enable ? Delay{5, 10, 15} : low ? Delay{7, 14, 21} : Delay{3, 7, 11}).at(corner());
                drive(i + B, low ? Level::Low : Level::Z, delay);
            }
            if (changed(i + B))
                drive(i + Z, !bit(i + B), Delay{9, 18, 26}.at(corner()));
        }
    }
};

} // namespace

THESEUS_MODULE("26s12", Transceivers, kPins)
