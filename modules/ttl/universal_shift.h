// Bidirectional universal shift registers, as the 74LS194A (4 bits) and the 74198 (8 bits).
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// At the rising clock S1 S0 choose: 00 holds, 01 shifts right (SR into QA, QA into QB and on), 10 shifts left (SL
// into the last, the last into the one before and on), 11 loads A and the others. A low CLR clears it at once.
#pragma once

#include "theseus/module.h"

namespace theseus {

// Pins: CLR, SR, the N data inputs, SL, S0, S1, CLK, the N outputs, then VCC and GND.
template <int N> class UniversalShift : public Module {
    enum { CLR, SR, A, SL = A + N, S0, S1, CLK, QA };
    static constexpr std::uint64_t kMask = (1u << N) - 1;

  public:
    struct Times {
        Delay clock, clear;
        double setup, mode_setup; // nanoseconds before the rising clock
    };
    explicit UniversalShift(const Times &t) : t_(t) {}

    void start() override {
        sensitive(CLK);
        sensitive(CLR);
        q_ = random() & kMask;
        drive_bus(QA, N, q_, 0);
    }

    void on_change() override {
        if (changed(CLR) && !bit(CLR) && q_)
            drive_bus(QA, N, q_ = 0, t_.clear.at(corner()));
        if (!changed(CLK) || !bit(CLK) || !bit(CLR))
            return;
        const Time setup = ns(t_.setup);
        const auto mode = sample(S0, 2, ns(t_.mode_setup), "mode-setup", "S0 or S1 changed too close to the rising clock");
        std::uint64_t q = q_;
        if (mode == 1)
            q = ((q_ << 1) | sample(SR, 1, setup, "setup", "SR changed too close to the rising clock")) & kMask;
        else if (mode == 2)
            q = (q_ >> 1) | sample(SL, 1, setup, "setup", "SL changed too close to the rising clock") << (N - 1);
        else if (mode == 3)
            q = sample(A, N, setup, "setup", "data changed too close to the rising clock");
        if (q != q_)
            drive_bus(QA, N, q_ = q, t_.clock.at(corner()));
    }

  private:
    Times t_;
    std::uint64_t q_ = 0;
};

} // namespace theseus
