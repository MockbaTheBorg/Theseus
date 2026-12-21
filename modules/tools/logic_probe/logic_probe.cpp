// Logic probe: shows a level or a frequency. SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <cstring>

#include "theseus/module.h"
#include "theseus/recorder.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"TIP"};

// It measures a few edges between two looks of the user, so that a fast clock costs nothing.
class LogicProbe : public Module {
  public:
    explicit LogicProbe(const Params &) {}

    void start() override {}

    void on_change() override {
        const Level l = in(0);
        if (l == Level::Low)
            low_ = true;
        if (l != Level::High || !low_)
            return;
        low_ = false;
        if (!rises_++)
            first_ = now();
        last_ = now();
        if (rises_ == kEnough)
            schedule(0);
    }

    void on_event(std::uint32_t) override {
        if (listening_)
            release(0, 1);
        listening_ = false;
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t>) override {
        if (channel != "look")
            return;
        if (rises_ >= 2) {
            period_ = static_cast<double>(last_ - first_) / (rises_ - 1);
            first_ = last_;
            rises_ = listening_ ? 1 : 0;
        }
        if (!listening_) { // the pause does not count as silence
            sensitive(0, Edge::Both);
            listening_ = true;
            low_ = in(0) == Level::Low;
            if (period_ > 0)
                last_ = now();
            rises_ = 0;
        }
        if (period_ > 0 && static_cast<double>(now() - last_) > std::max(3 * period_, 1e6))
            period_ = 0;
        ProbeReading r{};
        switch (in(0)) {
        case Level::Low:
        case Level::SettlingLow:
            r.level = 'L';
            break;
        case Level::High:
        case Level::SettlingHigh:
            r.level = 'H';
            break;
        case Level::Z:
            r.level = 'Z';
            break;
        default:
            r.level = 'X';
        }
        r.hertz = period_ > 0 ? static_cast<double>(kSec) / period_ : 0;
        r.analog = is_analog(0);
        r.value = voltage(0);
        std::uint8_t out[sizeof r];
        std::memcpy(out, &r, sizeof r);
        emit("reading", out);
    }

  private:
    static constexpr int kEnough = 65;
    Time first_ = 0, last_ = 0;
    double period_ = 0;
    int rises_ = 0;
    bool listening_ = false, low_ = false;
};

} // namespace

THESEUS_MODULE("logic-probe", LogicProbe, kPins)
