// Four 2-to-1 line data selectors, as the 74LS157 and, with three-state outputs, the 74LS257.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class Selector : public Module {
  public:
    enum { A0, B0 = 4, Y0 = 8, SELECT = 12, ENABLE };
    struct Times {
        Delay data, select, enable; // to Y from A or B, from SELECT, and from STROBE or OE
        bool three_state;           // OE high turns the outputs off, instead of STROBE making them low
    };
    explicit Selector(const Times &t) : t_(t) {}

    void start() override {
        sensitive(A0, 8, Edge::Both);
        sensitive(SELECT);
        sensitive(ENABLE);
        show(0);
    }

    void on_change() override {
        show((changed(SELECT) ? t_.select : changed(ENABLE) ? t_.enable : t_.data).at(corner()));
    }

  private:
    void show(Time delay) {
        const bool off = bit(ENABLE);
        if (t_.three_state && off) {
            if (!was_off_ || delay == 0)
                fill_bus(Y0, 4, Level::Z, delay, DelayMode::Inertial);
            was_off_ = true;
            return;
        }
        const unsigned now = off ? 0 : static_cast<unsigned>(bus(bit(SELECT) ? B0 : A0, 4));
        for (int i = 0; i < 4; i++)
            if (delay == 0 || was_off_ || ((now ^ shown_) >> i & 1))
                drive(Y0 + i, now >> i & 1, delay);
        shown_ = now;
        was_off_ = false;
    }

    Times t_;
    unsigned shown_ = 0;
    bool was_off_ = false;
};

inline constexpr const char *kSelectorPins[] = {"1A", "2A", "3A", "4A", "1B", "2B", "3B", "4B", "1Y",
                                                "2Y", "3Y", "4Y", "SELECT", "STROBE", "VCC", "GND"};
inline constexpr const char *kSelectorOePins[] = {"1A", "2A", "3A", "4A", "1B", "2B", "3B", "4B", "1Y",
                                                  "2Y", "3Y", "4Y", "SELECT", "OE", "VCC", "GND"};

} // namespace theseus
