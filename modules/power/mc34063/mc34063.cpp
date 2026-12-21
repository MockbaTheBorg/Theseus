// The oscillator and the latch of the MC34063 switching regulator. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the datasheet of the MC34063C. The oscillator charges the capacitor at TC with 35 uA and discharges it
// with 220 uA. The switch can close only while it charges, as soon as FB is below 1.25 V, and opens when the
// capacitor is full. Too much current through the resistor between VCC and IPK fills the capacitor at once.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"SWC", "SWE", "TC", "GND", "FB", "VCC", "IPK", "DRC", "LIMIT", "FULL", "ABOVE", "ENOUGH", "CHARGE", "DISCHARGE", "PULL", "ON", "OFF"};
enum { LIMIT = 8, FULL, ABOVE, ENOUGH, CHARGE, DISCHARGE, PULL, ON, OFF };

class Controller : public Module {
  public:
    explicit Controller(const Params &) {}

    void start() override {
        for (int pin : {LIMIT, FULL, ABOVE, ENOUGH})
            sensitive(pin);
        show();
    }

    void on_change() override {
        if (filling_ && is_high(in(FULL)))
            filling_ = false;
        else if (!filling_ && is_low(in(ABOVE)))
            filling_ = true;
        if (!filling_)
            on_ = false;
        else if (is_low(in(ENOUGH)))
            on_ = true;
        show();
    }

  private:
    void show() {
        drive(CHARGE, filling_, 0);
        drive(DISCHARGE, !filling_, 0);
        drive(PULL, filling_ && is_high(in(LIMIT)), ns(50));
        drive(OFF, !on_, ns(200));
        drive(ON, on_, ns(200));
    }

    bool filling_ = true, on_ = false;
};

} // namespace

THESEUS_MODULE("mc34063", Controller, kPins)
