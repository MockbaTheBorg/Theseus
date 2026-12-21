// CD4538: two precision retriggerable monostable multivibrators. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4538B). The timing is done by the real R and C on the pins: CX is tied to VSS inside,
// and RXCX has the capacitor to CX and the resistor to VDD. A trigger sets Q and turns on a switch that empties
// the capacitor down to 2 % of VDD; then the resistor charges it again, and the pulse ends when it passes 64 % of
// VDD. Both levels follow VDD, so the pulse lasts R C whatever the supply. A trigger in the pulse empties the
// capacitor again. A rising +TR while -TR is high, or a falling -TR while +TR is low, is a trigger; a low RESET
// ends the pulse at once and keeps it from starting.
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { RESET = 2, PLUS, MINUS, Q, QN, UNIT = 7, VDD = 14, VSS, DIS, LOW = 18, END = 20 };
const char *const kPins[] = {"1CX", "1RXCX", "1RESET", "1+TR", "1-TR", "1Q", "1QN", "2CX", "2RXCX", "2RESET", "2+TR", "2-TR",
                             "2Q", "2QN", "VDD", "VSS", "1DIS", "2DIS", "1LOW", "2LOW", "1END", "2END"};

class OneShots : public Cd4000 {
  public:
    explicit OneShots(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        for (int u = 0; u < 2; u++) {
            for (int pin : {RESET, PLUS, MINUS})
                sensitive(u * UNIT + pin);
            sensitive(LOW + u);
            sensitive(END + u);
            show(u, 0);
        }
    }

    void on_change() override {
        for (int u = 0; u < 2; u++) {
            const int o = u * UNIT;
            Unit &s = units_[u];
            if (!bit(o + RESET)) {
                if (changed(o + RESET) && (s.on || s.emptying)) {
                    s.on = s.emptying = false;
                    show(u, at({80, 250, 500}));
                }
                continue;
            }
            const bool trigger = (changed(o + PLUS) && bit(o + PLUS) && bit(o + MINUS)) ||
                                 (changed(o + MINUS) && !bit(o + MINUS) && !bit(o + PLUS));
            if (trigger) {
                s.on = true, s.emptying = bit(LOW + u); // an empty capacitor needs no emptying
                show(u, at({100, 300, 600}));
            } else if (s.emptying && changed(LOW + u) && !bit(LOW + u)) {
                s.emptying = false;
                show(u, 0);
            } else if (s.on && !s.emptying && changed(END + u) && bit(END + u)) {
                s.on = false;
                show(u, at({80, 250, 500}));
            }
        }
    }

  private:
    struct Unit {
        bool on = false, emptying = false;
    };

    void show(int u, Time delay) {
        drive(u * UNIT + Q, units_[u].on, delay);
        drive(u * UNIT + QN, !units_[u].on, delay);
        drive(DIS + u, units_[u].emptying, 0);
    }

    Unit units_[2];
};

} // namespace

THESEUS_MODULE("cd4538", OneShots, kPins)
