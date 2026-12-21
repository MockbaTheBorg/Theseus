// 74HC595: 8-bit shift register with an output register and three-state outputs.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SCLS041); delays at 4.5 V, the shortest ones estimates. At the rising SRCLK, SER goes
// into the first stage and the others move on; QH' shows the last stage, for the next chip. At the rising RCLK
// the output register takes the stages. A low SRCLR clears the stages, not the output register. QA..QH show the
// output register while OE is low.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { SER, SRCLK, RCLK, SRCLR, OE, QA, QH2 = 13 };
const char *const kPins[] = {"SER", "SRCLK", "RCLK", "SRCLR", "OE", "QA",  "QB",  "QC",
                             "QD",  "QE",    "QF",   "QG",    "QH", "QH'", "VCC", "GND"};

class ShiftRegister : public Module {
  public:
    explicit ShiftRegister(const Params &) {}

    void start() override {
        for (int pin : {SRCLK, RCLK, SRCLR, OE})
            sensitive(pin);
        stages_ = random() & 0xff, outputs_ = random() & 0xff;
        drive(QH2, stages_ >> 7 != 0, 0);
        show(0);
    }

    void on_change() override {
        const std::uint64_t before = stages_; // with SRCLK and RCLK tied, the output register is a step behind
        if (changed(SRCLR)) {
            if (!bit(SRCLR)) {
                stages_ = 0;
                drive(QH2, false, clear_.at(corner()));
            } else {
                released_ = now();
            }
        }
        if (changed(SRCLK) && bit(SRCLK) && bit(SRCLR)) {
            require(now() - released_, ns(15), "clear-setup", "SRCLK came too soon after SRCLR went high");
            stages_ = ((stages_ << 1) | sample(SER, 1, ns(25), "setup", "SER changed too close to the rising SRCLK")) & 0xff;
            drive(QH2, stages_ >> 7 != 0, shift_.at(corner()));
            shifted_ = now();
        }
        Time delay = -1;
        if (changed(RCLK) && bit(RCLK)) {
            if (!changed(SRCLK))
                require(now() - shifted_, ns(19), "register-setup", "RCLK came too soon after SRCLK");
            const std::uint64_t taken = changed(SRCLK) ? before : stages_;
            if (outputs_ != taken) {
                outputs_ = taken;
                delay = latch_.at(corner());
            }
        }
        if (changed(OE))
            delay = (bit(OE) ? off_ : on_).at(corner());
        if (delay >= 0)
            show(delay);
    }

  private:
    void show(Time delay) {
        if (bit(OE))
            fill_bus(QA, 8, Level::Z, delay);
        else
            drive_bus(QA, 8, outputs_, delay);
    }

    const Delay shift_{6, 17, 32}, latch_{6, 17, 30}, clear_{6, 18, 35}, on_{5, 15, 30}, off_{8, 23, 40};
    std::uint64_t stages_ = 0, outputs_ = 0;
    Time released_ = -kSec, shifted_ = -kSec;
};

} // namespace

THESEUS_MODULE("74hc595", ShiftRegister, kPins)
