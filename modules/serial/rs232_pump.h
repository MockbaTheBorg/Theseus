// The MAX232 and the MAX202, which have the same pins: the clock of the charge pump, and the logic of the drivers
// and receivers. The switches, the thresholds and the loads are analog devices in module.json.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus::rs232 {

inline const char *const kRs232Pins[] = {"C1+",   "V+",    "C1-",   "C2+",  "C2-",   "V-",   "T2OUT", "R2IN",
                                         "R2OUT", "T2IN",  "T1IN",  "R1OUT", "R1IN", "T1OUT", "GND",  "VCC",
                                         "FILL",  "EMPTY", "1HIGH", "1LOW", "2HIGH", "2LOW", "1IN",  "2IN"};
enum : int { R2OUT = 8, T2IN, T1IN, R1OUT, FILL = 16, EMPTY, HIGH1, LOW1, HIGH2, LOW2, IN1, IN2 };

template <Time Half> // of a period of the charge pump
class Rs232Pump : public Module {
  public:
    explicit Rs232Pump(const Params &) {}

    void start() override {
        for (const int pin : {T1IN, T2IN, IN1, IN2})
            sensitive(pin);
        pump();
        show(0);
    }

    void on_change() override {
        show(Delay{200, 500, 1000}.at(corner()));
    }

    void on_event(std::uint32_t) override {
        fill_ = !fill_;
        pump();
    }

  private:
    void pump() { // about 20 kHz, with a short break before each half
        drive(FILL, false, 0);
        drive(EMPTY, false, 0);
        drive(fill_ ? FILL : EMPTY, true, ns(200));
        schedule(Half);
    }

    void show(Time delay) {
        const bool one = bit(T1IN), two = bit(T2IN); // the drivers invert
        drive(HIGH1, !one, delay), drive(LOW1, one, delay);
        drive(HIGH2, !two, delay), drive(LOW2, two, delay);
        drive(R1OUT, !is_high(in(IN1)), delay); // and so do the receivers
        drive(R2OUT, !is_high(in(IN2)), delay);
    }

    bool fill_ = true;
};

} // namespace theseus::rs232
