// The two flip-flops of the 556, each as in the 555. The comparators and the dividers are analog devices in
// module.json. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { TR1, Q1, R1, CV1, THR1, DIS1, TR2, Q2, R2, CV2, THR2, DIS2, GND, VCC, HIGH1, LOW1, HIGH2, LOW2 };
const char *const kPins[] = {"1TR", "1Q",  "1R",  "1CV",   "1THR", "1DIS",  "2TR",   "2Q",    "2R",
                             "2CV", "2THR", "2DIS", "GND", "VCC", "1HIGH", "1LOW", "2HIGH", "2LOW"};

class DualTimer : public Module {
  public:
    explicit DualTimer(const Params &) {}

    void start() override {
        for (int pin : {R1, HIGH1, LOW1, R2, HIGH2, LOW2})
            sensitive(pin);
        set(0);
    }

    void on_change() override { set(ns(100)); }

  private:
    void set(Time delay) {
        for (int t = 0; t < 2; t++) {
            const int k = 6 * t, high = HIGH1 + 2 * t, low = LOW1 + 2 * t;
            // Reset comes first, then the trigger, then the threshold.
            if (!bit(R1 + k, false))
                on_[t] = false;
            else if (is_high(in(low)))
                on_[t] = true;
            else if (is_high(in(high)))
                on_[t] = false;
            drive(Q1 + k, on_[t], delay);
            drive(DIS1 + k, on_[t] ? Level::Z : Level::Low, delay);
        }
    }

    bool on_[2] = {};
};

} // namespace

THESEUS_MODULE("lm556", DualTimer, kPins)
