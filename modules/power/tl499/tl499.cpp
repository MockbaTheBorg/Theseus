// Control of the step-up converter in the TL499. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The switch closes while REF is too low, opens at the current that the resistor at ICTRL sets, and waits until
// the coil has given its energy to the output. The limits match the tables of output current in the datasheet.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"IN1", "REF", "IN2", "ICTRL", "GND", "SWIN", "PGND", "OUT", "RUN", "ENOUGH", "LIMIT", "FLYING", "SWITCH"};
enum { RUN = 8, ENOUGH, LIMIT, FLYING, SWITCH };

class Booster : public Module {
  public:
    explicit Booster(const Params &) {}

    void start() override {
        for (int pin : {RUN, ENOUGH, LIMIT, FLYING})
            sensitive(pin);
        drive(SWITCH, false, 0);
        schedule(ns(1000));
    }

    void on_change() override { step(); }
    void on_event(std::uint32_t tag) override {
        if (tag == turn_ || tag == 0) {
            blind_ = false;
            step();
        }
    }

  private:
    void step() {
        if (blind_)
            return;
        const bool run = is_high(in(RUN)) && !is_high(in(ENOUGH));
        if (on_ ? is_high(in(LIMIT)) || !is_high(in(RUN)) : run && !is_high(in(FLYING))) {
            on_ = !on_;
            drive(SWITCH, on_, ns(100));
            blind_ = true; // until the voltages have followed
            schedule(ns(700), ++turn_);
        }
    }

    bool on_ = false, blind_ = true;
    std::uint32_t turn_ = 0;
};

} // namespace

THESEUS_MODULE("tl499", Booster, kPins)
