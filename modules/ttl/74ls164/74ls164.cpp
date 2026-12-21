// 74LS164: 8-bit shift register with serial input and parallel outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS031); the shortest delays are estimates. At the rising clock QA takes A AND B and
// the other stages move on; a low CLR clears all at once.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A, B, CLK, CLR, QA };
const char *const kPins[] = {"A", "B", "CLK", "CLR", "QA", "QB", "QC", "QD", "QE", "QF", "QG", "QH", "VCC", "GND"};

class ShiftRegister : public Module {
  public:
    explicit ShiftRegister(const Params &) {}

    void start() override {
        sensitive(CLK);
        sensitive(CLR);
        q_ = random() & 0xff;
        drive_bus(QA, 8, q_, 0);
    }

    void on_change() override {
        if (changed(CLR) && !bit(CLR) && q_) {
            q_ = 0;
            drive_bus(QA, 8, 0, clear_.at(corner()));
        }
        if (changed(CLK) && bit(CLK) && bit(CLR)) {
            const auto in = sample(A, 2, ns(15), "setup", "A or B changed too close to the rising clock");
            const std::uint64_t q = ((q_ << 1) | (in == 3)) & 0xff;
            if (q != q_)
                drive_bus(QA, 8, q_ = q, clock_.at(corner()));
        }
    }

  private:
    const Delay clock_{7, 19, 32}, clear_{10, 24, 36};
    std::uint64_t q_ = 0;
};

} // namespace

THESEUS_MODULE("74ls164", ShiftRegister, kPins)
