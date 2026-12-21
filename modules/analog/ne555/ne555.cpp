// The flip-flop of the 555 timer. The comparators and the divider are analog devices in module.json.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { GND, TR, Q, R, CV, THR, DIS, VCC, HIGH, LOW };
const char *const kPins[] = {"GND", "TR", "Q", "R", "CV", "THR", "DIS", "VCC", "HIGH", "LOW"};

class Timer : public Module {
  public:
    explicit Timer(const Params &) {}

    void start() override {
        for (int pin : {R, HIGH, LOW})
            sensitive(pin);
        set(0);
    }

    void on_change() override { set(ns(100)); }

  private:
    void set(Time delay) {
        // Reset comes first, then the trigger, then the threshold.
        if (!bit(R, false))
            on_ = false;
        else if (is_high(in(LOW)))
            on_ = true;
        else if (is_high(in(HIGH)))
            on_ = false;
        drive(Q, on_, delay);
        drive(DIS, on_ ? Level::Z : Level::Low, delay);
    }

    bool on_ = false;
};

} // namespace

THESEUS_MODULE("ne555", Timer, kPins)
