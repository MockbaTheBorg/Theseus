// LTC1043: the oscillator and the order of its switches. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pins and timing from the Linear Technology datasheet "LTC1043". While COSC is high the switches S1
// and S3 are closed, while it is low S2 and S4 are. A weak output charges and discharges the capacitor
// at COSC; any other source there takes over.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"S1A", "S2A", "CA+", "CA-", "S3A", "S4A", "S1B", "S2B",  "CB+",    "CB-", "S3B",  "S4B",
                             "COSC", "SHA", "SHB", "NC",  "V+",  "V-",  "TOP", "BOTTOM", "UP", "DOWN", "HIGH", "LOW"};
enum { TOP = 18, BOTTOM, UP, DOWN, HIGH, LOW };

class Building : public Module {
  public:
    explicit Building(const Params &) {}

    void start() override {
        delay_ = Delay{40, 75, 150}.at(corner());
        gap_ = Delay{10, 25, 50}.at(corner());
        sensitive(HIGH);
        sensitive(LOW);
        drive(high_ ? BOTTOM : TOP, false, 0);
        set(0);
    }

    void on_change() override {
        const bool before = high_;
        if (is_high(in(HIGH)))
            high_ = true;
        else if (is_high(in(LOW)))
            high_ = false;
        if (high_ != before)
            set(delay_);
    }

  private:
    void set(Time delay) {
        drive(high_ ? BOTTOM : TOP, false, delay); // break before make
        drive(high_ ? TOP : BOTTOM, true, delay + gap_);
        drive(UP, !high_, 0);
        drive(DOWN, high_, 0);
    }

    Time delay_ = 0, gap_ = 0;
    bool high_ = false;
};

} // namespace

THESEUS_MODULE("ltc1043", Building, kPins)
