// 74LS123: two retriggerable monostable multivibrators with clear. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS043). The timing is done by the real R and C on the pins: CEXT is tied to ground
// inside, and REXT/CEXT has the capacitor to CEXT and the resistor to VCC. A trigger sets Q and turns on a switch
// that empties the capacitor down to 0.3 V; then the resistor charges it again, and the pulse ends when it
// passes 1.75 V. That gives tw = 0.37 R C at 5 V, as the datasheet's K. A new trigger in the pulse empties the
// capacitor again, so the pulse goes on. A falling A while B is high, a rising B while A is low, or a rising CLR
// while A is low and B is high is a trigger; a low CLR ends the pulse at once.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A, B, CLR, Q, QN, UNIT = 7, DIS = 16, LOW = 18, END = 20 };
const char *const kPins[] = {"1A", "1B", "1CLR", "1Q", "1QN", "1CEXT", "1REXT/CEXT", "2A", "2B", "2CLR", "2Q", "2QN",
                             "2CEXT", "2REXT/CEXT", "VCC", "GND", "1DIS", "2DIS", "1LOW", "2LOW", "1END", "2END"};

class OneShots : public Module {
  public:
    explicit OneShots(const Params &) {}

    void start() override {
        for (int u = 0; u < 2; u++) {
            for (int pin : {A, B, CLR})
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
            if (!bit(o + CLR)) {
                if (changed(o + CLR) && (s.on || s.emptying)) {
                    s.on = s.emptying = false;
                    show(u, clear_.at(corner()));
                }
                continue;
            }
            const bool trigger = (changed(o + A) && !bit(o + A) && bit(o + B)) ||
                                 (changed(o + B) && bit(o + B) && !bit(o + A)) ||
                                 (changed(o + CLR) && !bit(o + A) && bit(o + B));
            if (trigger) {
                s.on = true, s.emptying = bit(LOW + u); // an empty capacitor needs no emptying
                show(u, trigger_.at(corner()));
            } else if (s.emptying && changed(LOW + u) && !bit(LOW + u)) {
                s.emptying = false;
                show(u, 0);
            } else if (s.on && !s.emptying && changed(END + u) && bit(END + u)) {
                s.on = false;
                show(u, end_.at(corner()));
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

    const Delay trigger_{9, 23, 44}, clear_{8, 20, 27}, end_{5, 15, 30};
    Unit units_[2];
};

} // namespace

THESEUS_MODULE("74ls123", OneShots, kPins)
