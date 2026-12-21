// 8-bit shift registers with parallel load and serial outputs, as the 74LS165A and 74HC165. While SH/LD is low
// the stages follow A to H. While it is high, a rising edge of CLK OR CLKINH (the two are gated together) moves
// SER into the first stage and the others on; QH and QHN show the last stage. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class LoadShift : public Module {
  public:
    enum { LOAD, CLK, INH, SER, A, QH = 12, QHN };
    struct Times {
        Delay clock, load, data; // CLK, SH/LD and A..H to QH
        double load_setup, setup; // nanoseconds: SH/LD high and SER before the clock
    };
    explicit LoadShift(const Times &t) : t_(t) {}

    void start() override {
        sensitive(LOAD);
        sensitive(CLK);
        sensitive(INH);
        q_ = random() & 0xff;
        clock_high_ = bit(CLK) || bit(INH);
        follow();
        show(0);
    }

    void on_change() override {
        if (changed(LOAD)) {
            follow();
            if (bit(LOAD))
                released_ = now();
        }
        if (!bit(LOAD)) {
            q_ = bus(A, 8);
            show(changed(LOAD) ? t_.load.at(corner()) : t_.data.at(corner()));
        }
        const bool high = bit(CLK) || bit(INH);
        if (high && !clock_high_ && bit(LOAD)) {
            require(now() - released_, ns(t_.load_setup), "load-setup", "the clock came too soon after SH/LD went high");
            const auto ser = sample(SER, 1, ns(t_.setup), "setup", "SER changed too close to the rising clock");
            q_ = ((q_ << 1) | ser) & 0xff;
            show(t_.clock.at(corner()));
        }
        clock_high_ = high;
    }

  private:
    void follow() { sensitive(A, 8, bit(LOAD) ? Edge::None : Edge::Both); }
    void show(Time delay) {
        drive(QH, (q_ >> 7) != 0, delay);
        drive(QHN, (q_ >> 7) == 0, delay);
    }

    Times t_;
    std::uint64_t q_ = 0;
    bool clock_high_ = false;
    Time released_ = -kSec;
};

inline constexpr const char *kLoadShiftPins[] = {"SH/LD", "CLK", "CLKINH", "SER", "A", "B", "C", "D",
                                                  "E",     "F",   "G",      "H",   "QH", "QHN", "VCC", "GND"};

} // namespace theseus
