// A bare two-digit 7-segment LCD for static drive. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Each segment is a small capacitor between its pin and the common backplane (pins 1 and 18, joined on the glass).
// The liquid crystal answers to the RMS voltage across it, not to its sign: a segment darkens as that rises
// from `threshold` to `saturation`, with the slow response of the crystal. The usual drive is a square wave on
// the common and, on each segment, the same wave (off) or its inverse (on), from an XOR gate or a CD4543 with its
// phase input on the backplane. A DC part across a segment destroys the glass by electrolysis over time, so a
// mean of more than 0.5 V across any segment over a second is reported.
//
// Open pins couple to the common through the glass and stay clear. The few nanofarads of the segments are not
// modelled as a load on the drivers.
#include "theseus/module.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace theseus;

namespace {

enum { COM1, DP1, E1, D1, C1, DP2, E2, D2, C2, B2, A2, F2, G2, B1, A1, F1, G1, COM2, kCount };
const char *const kPins[] = {"COM1", "DP1", "e1", "d1", "c1", "DP2", "e2", "d2", "c2",
                             "b2",   "a2",  "f2", "g2", "b1", "a1",  "f1", "g1", "COM2"};
// The segments in the order of the display: a to g and the point, digit after digit.
constexpr int kSegments[16] = {A1, B1, C1, D1, E1, F1, G1, DP1, A2, B2, C2, D2, E2, F2, G2, DP2};
constexpr Time kStep = 10 * kMs;     // how often the crystal is brought up to date
constexpr int kDcSteps = 100;        // one second of mean voltage for the DC check

class StaticLcd : public Module {
  public:
    explicit StaticLcd(const Params &p)
        : threshold_(p.num("threshold", 1.5)), saturation_(p.num("saturation", 2.5)), response_(p.num("response", 0.1)) {
        if (saturation_ <= threshold_)
            throw std::runtime_error("saturation must be above threshold");
    }

    void start() override {
        for (int i = 0; i < kCount; i++) {
            sensitive(i, Edge::Both);
            watch_voltage(i, true);
        }
        read();
        last_ = now();
        schedule(kStep);
    }
    void on_change() override { update(); }
    void on_voltage() override { update(); }

    void on_event(std::uint32_t) override {
        update();
        const double seconds = static_cast<double>(kStep) * 1e-12, keep = std::exp(-seconds / response_);
        for (int s = 0; s < 16; s++) {
            const double mean_square = squares_[s] / seconds;
            filtered_[s] = filtered_[s] * keep + mean_square * (1 - keep);
            squares_[s] = 0;
        }
        if (++steps_ == kDcSteps) {
            steps_ = 0;
            for (int s = 0; s < 16; s++) {
                if (std::abs(sums_[s]) / (kDcSteps * seconds) > 0.5) {
                    warn("lcd-dc", "a segment of the LCD has more than 0.5 V of DC across it: drive the common and the "
                                   "segments with a square wave, or electrolysis spoils the glass");
                }
                sums_[s] = 0;
            }
        }
        schedule(kStep);
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t>) override {
        if (channel != "look")
            return;
        std::uint8_t dark[16];
        for (int s = 0; s < 16; s++) {
            const double rms = std::sqrt(filtered_[s]);
            const double part = std::clamp((rms - threshold_) / (saturation_ - threshold_), 0.0, 1.0);
            dark[s] = static_cast<std::uint8_t>(std::lround(part * 255));
        }
        emit("light", dark);
    }

  private:
    // The voltages since the last change held until now; then the new ones.
    void update() {
        const double seconds = static_cast<double>(now() - last_) * 1e-12;
        if (seconds > 0)
            for (int s = 0; s < 16; s++) {
                const double across = volts_[s];
                squares_[s] += across * across * seconds;
                sums_[s] += across * seconds;
            }
        last_ = now();
        read();
    }
    void read() {
        double com = voltage(COM1);
        if (std::isnan(com))
            com = voltage(COM2);
        for (int s = 0; s < 16; s++) {
            const double v = voltage(kSegments[s]);
            volts_[s] = std::isnan(v) || std::isnan(com) ? 0 : v - com;
        }
    }

    double threshold_, saturation_, response_;
    Time last_ = 0;
    int steps_ = 0;
    double volts_[16] = {}, squares_[16] = {}, sums_[16] = {}, filtered_[16] = {};
};

} // namespace

THESEUS_MODULE("lcd-static-2digit", StaticLcd, kPins)
