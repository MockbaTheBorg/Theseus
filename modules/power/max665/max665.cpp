// Oscillator and switches of the MAX660 and MAX665 charge pumps. SPDX-License-Identifier: AGPL-3.0-or-later
//
// A source of 1 uA charges and discharges the capacitor at OSC; FC makes it stronger. Every second half of the
// oscillation the capacitor at CAP+ and CAP- moves from the supply to the output.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"FC", "CAP+", "GND", "CAP-", "OUT", "LV", "OSC", "V+", "RUN", "HIGH", "LOW", "FAST", "UP", "DOWN", "FILL", "EMPTY"};
enum { RUN = 8, HIGH, LOW, FAST, UP, DOWN, FILL, EMPTY };

class Pump : public Module {
  public:
    explicit Pump(const Params &) {}

    void start() override {
        for (int pin : {RUN, HIGH, LOW})
            sensitive(pin);
        show();
    }

    void on_change() override {
        if (is_high(in(HIGH))) {
            up_ = false;
        } else if (is_high(in(LOW)) && !up_) {
            up_ = true;
            fill_ = !fill_;
        }
        show();
    }

  private:
    void show() {
        const bool run = is_high(in(RUN));
        drive(UP, up_, 0);
        drive(DOWN, !up_, 0);
        drive(FILL, run && fill_, run && fill_ ? ns(200) : 0); // break before make
        drive(EMPTY, run && !fill_, run && !fill_ ? ns(200) : 0);
    }

    bool up_ = true, fill_ = false;
};

} // namespace

THESEUS_MODULE("max665", Pump, kPins)
