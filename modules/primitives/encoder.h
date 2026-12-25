// Incremental rotary encoder: a knob that turns round and round and clicks, and closes two contacts one after
// the other at each click. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdlib>
#include <string>

#include "theseus/module.h"

namespace theseus {

// Input channel "turn" takes the clicks as text, clockwise above zero; "press" closes the button. The contacts
// are analog switches in module.json, driven by the internal pins CLOSE_A, CLOSE_B and, with a button, CLOSE_S,
// which come after the pins of the part.
template <int kPins, bool kButton> class RotaryEncoder : public Module {
  public:
    explicit RotaryEncoder(const Params &p) : quarter_(static_cast<Time>(p.num("speed", 2) * 1e-3 * kSec)) {}
    void start() override {
        for (int i = 0; i < (kButton ? 3 : 2); i++)
            drive(kPins + i, false, 0);
    }
    void on_input(std::string_view channel, std::span<const std::uint8_t> bytes) override {
        if (kButton && channel == "press" && !bytes.empty()) {
            drive(kPins + 2, bytes[0] != 0, 0);
        } else if (channel == "turn") {
            const int clicks = std::atoi(std::string(bytes.begin(), bytes.end()).c_str());
            left_ = std::clamp(left_ + std::clamp(clicks, -kMost, kMost), -kMost, kMost);
            if (!moving_ && left_) {
                moving_ = true;
                schedule(0);
            }
        }
    }
    void on_event(std::uint32_t) override {
        if (place_ == 0) { // at rest, both contacts open
            if (!left_) {
                moving_ = false;
                return;
            }
            way_ = left_ > 0 ? 1 : 3;
            left_ -= left_ > 0 ? 1 : -1;
        }
        place_ = (place_ + way_) % 4; // clockwise, A closes first and opens first
        drive(kPins, place_ == 1 || place_ == 2, 0);
        drive(kPins + 1, place_ == 2 || place_ == 3, 0);
        schedule(quarter_);
    }

  private:
    static constexpr int kMost = 1000; // clicks that can wait; a preset of the control panel may send many
    Time quarter_;
    int left_ = 0, place_ = 0, way_ = 1;
    bool moving_ = false;
};

} // namespace theseus
