// 74LS194A: 4-bit bidirectional universal shift register. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS075); the shortest delays are estimates. At the rising clock S1 S0 choose: 00 holds,
// 01 shifts right (SR into QA, QA into QB and on), 10 shifts left (SL into QD, QD into QC and on), 11 loads A..D.
// A low CLR clears it at once.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { CLR, SR, A, SL = 6, S0, S1, CLK, QA };
const char *const kPins[] = {"CLR", "SR", "A", "B", "C", "D", "SL", "S0", "S1", "CLK", "QA", "QB", "QC", "QD", "VCC", "GND"};

class ShiftRegister : public Module {
  public:
    explicit ShiftRegister(const Params &) {}

    void start() override {
        sensitive(CLK);
        sensitive(CLR);
        q_ = random() & 15;
        drive_bus(QA, 4, q_, 0);
    }

    void on_change() override {
        if (changed(CLR) && !bit(CLR) && q_)
            drive_bus(QA, 4, q_ = 0, clear_.at(corner()));
        if (!changed(CLK) || !bit(CLK) || !bit(CLR))
            return;
        const auto mode = sample(S0, 2, ns(30), "mode-setup", "S0 or S1 changed too close to the rising clock");
        std::uint64_t q = q_;
        if (mode == 1)
            q = ((q_ << 1) | sample(SR, 1, ns(20), "setup", "SR changed too close to the rising clock")) & 15;
        else if (mode == 2)
            q = (q_ >> 1) | sample(SL, 1, ns(20), "setup", "SL changed too close to the rising clock") << 3;
        else if (mode == 3)
            q = sample(A, 4, ns(20), "setup", "data changed too close to the rising clock");
        if (q != q_)
            drive_bus(QA, 4, q_ = q, clock_.at(corner()));
    }

  private:
    const Delay clock_{7, 17, 26}, clear_{8, 19, 30};
    std::uint64_t q_ = 0;
};

} // namespace

THESEUS_MODULE("74ls194", ShiftRegister, kPins)
