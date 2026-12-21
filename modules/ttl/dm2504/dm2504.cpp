// DM2504 successive approximation register. SPDX-License-Identifier: AGPL-3.0-or-later
//
// S low at a rising clock sets Q11 low and all others high. Each further clock stores D in the bit that is
// low as a trial and makes the next one low. CC goes low when Q0 is done. E high holds Q11 high and stops
// everything, so that CC of one register can start the next.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"CP", "D", "S", "E", "Q0", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "Q8", "Q9", "Q10", "Q11", "Q11_N", "DO", "CC", "NC10", "NC15", "NC22", "VCC", "GND"};
enum { CP, D, S, E, Q0, Q11 = 15, Q11_N, DO, CC };

class Register : public Module {
  public:
    explicit Register(const Params &) {}

    void start() override {
        sensitive(CP);
        sensitive(E);
        high_ = bit(CP);
        show(0, 0);
        fill_bus(Q0, 11, Level::X, 0); // whatever the flip-flops wake up with
    }

    void on_change() override {
        const bool clock = bit(CP), rise = clock && !high_;
        if (clock && !high_)
            require(now() - fell_, ns(Delay{30, 30, 42}.at(corner()) / ns(1)), "clock-low", "CP was low for too short a time");
        if (!clock && high_)
            fell_ = now();
        high_ = clock;
        if (rise) {
            if (!bit(S)) {
                value_ = 0x7ff;
                at_ = 11;
            } else if (!bit(E) && at_ >= 0) {
                if (bit(D))
                    value_ |= 1 << at_;
                else
                    value_ &= ~(1 << at_);
                if (--at_ >= 0)
                    value_ &= ~(1 << at_);
            }
            last_ = bit(D);
            show(Delay{10, 26, 38}.at(corner()), Delay{10, 18, 28}.at(corner()));
        } else if (changed(E)) {
            show(Delay{6, 13, 19}.at(corner()), Delay{8, 16, 24}.at(corner()));
        }
    }

  private:
    void show(Time up, Time down) {
        auto put = [&](int pin, bool v) { drive(pin, v, v ? up : down); };
        for (int i = 0; i < 11; i++)
            put(Q0 + i, value_ >> i & 1);
        const bool top = (value_ >> 11 & 1) || bit(E);
        put(Q11, top);
        put(Q11_N, !top);
        put(DO, last_);
        put(CC, at_ >= 0);
    }

    int value_ = 0xfff, at_ = -1;
    bool high_ = false, last_ = false;
    Time fell_ = -kSec;
};

} // namespace

THESEUS_MODULE("dm2504", Register, kPins)
