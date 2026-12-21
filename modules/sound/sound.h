// Turns the voltage between two pins into sound. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "theseus/module.h"

namespace theseus {

// Emits 48000 samples for each simulated second on the channel "sound", as 16-bit numbers. Each is the mean of the
// voltage during that time, so that frequencies beyond hearing do not fold back.
class Loudspeaker : public Module {
  public:
    explicit Loudspeaker(const Params &p) : loud_(p.num("loud", 1)) {}

    void start() override {
        for (int pin : {0, 1})
            if (is_analog(pin))
                watch_voltage(pin, true);
        schedule(kBlock);
    }
    void on_voltage() override { follow(); }
    void on_event(std::uint32_t) override {
        follow();
        if (std::any_of(samples_.begin(), samples_.end(), [](std::int16_t s) { return s != 0; }))
            emit("sound", {reinterpret_cast<const std::uint8_t *>(samples_.data()), samples_.size() * 2});
        samples_.clear();
        schedule(kBlock);
    }
    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        const std::string text(b.begin(), b.end());
        if (double v; channel == "set" && text.starts_with("loud=") && parse_number(text.substr(5), v) && v > 0)
            loud_ = v;
    }

  private:
    static constexpr Time kBlock = 10 * kMs;
    static constexpr double kDrift = 2 * M_PI * 20 / 48000; // a cone does not follow below 20 Hz

    // Between two calls the voltage moves in a straight line.
    void follow() {
        double v = voltage(0) - voltage(1);
        if (std::isnan(v))
            v = 0;
        while (then_ < now()) {
            const Time edge = (count_ + 1) * 62'500'000 / 3, end = std::min(edge, now());
            const double part = static_cast<double>(end - then_) / static_cast<double>(now() - then_);
            const double at = volts_ + (v - volts_) * part;
            sum_ += (volts_ + at) / 2 * static_cast<double>(end - then_);
            volts_ = at, then_ = end;
            if (end == edge) {
                const double mean = sum_ / static_cast<double>(edge - start_);
                sum_ = 0, start_ = edge, count_++;
                rest_ += (mean - rest_) * kDrift;
                samples_.push_back(static_cast<std::int16_t>(std::clamp((mean - rest_) / loud_, -1.0, 1.0) * 32767));
            }
        }
        volts_ = v;
    }

    double loud_, volts_ = 0, sum_ = 0, rest_ = 0;
    Time then_ = 0, start_ = 0, count_ = 0;
    std::vector<std::int16_t> samples_;
};

inline const char *const kSoundPins[] = {"+", "-"};

} // namespace theseus
