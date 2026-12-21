// CD4035: shift register of four stages, loaded serially or in parallel. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { J, K, D1, PS = 6, TC, RESET, CLK, Q1, VDD = 14, VSS };
const char *const kPins[] = {"J",     "K",   "D1", "D2", "D3", "D4", "P/S", "T/C",
                             "RESET", "CLK", "Q1", "Q2", "Q3", "Q4", "VDD", "VSS"};

class ShiftRegister : public Cd4000 {
  public:
    explicit ShiftRegister(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        for (int pin : {TC, RESET, CLK})
            sensitive(pin);
        data_ = bit(RESET) ? 0 : static_cast<unsigned>(random()) & 15;
        show(0);
    }

    void on_change() override {
        if (bit(RESET)) {
            data_ = 0;
            if (changed(RESET))
                show(at({100, 300, 500}));
        } else if (changed(CLK) && bit(CLK)) {
            require(now() - edge_, limit(335), "clock-pulse", "the clock was low for too short a time");
            if (sample(PS, 1, limit(200), "setup", "P/S changed too close to the rising clock")) {
                data_ = static_cast<unsigned>(sample(D1, 4, limit(500), "setup", "data changed too close to the rising clock"));
            } else {
                const auto jk = sample(J, 2, limit(500), "setup", "J or K changed too close to the rising clock");
                const bool q = data_ & 1;
                // The K input is active low: with both inputs joined, the stage is a D flip-flop.
                data_ = (data_ << 1 & 15) | (q ? jk >> 1 & 1 : jk & 1);
            }
            show(at({90, 250, 500}));
        }
        if (changed(CLK))
            edge_ = edge_time();
        if (changed(TC)) // the datasheet does not tell this delay
            show(at({90, 250, 500}));
    }

  private:
    void show(Time delay) { drive_bus(Q1, 4, bit(TC) ? data_ : ~data_ & 15, delay); }

    Time edge_ = -kSec;
    unsigned data_ = 0;
};

} // namespace

THESEUS_MODULE("cd4035", ShiftRegister, kPins)
