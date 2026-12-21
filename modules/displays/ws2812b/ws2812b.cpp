// Worldsemi WS2812B: an RGB LED that takes its colour from a chain of bits. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

#include <array>
#include <cmath>

using namespace theseus;

namespace {

const char *const kPins[] = {"VDD", "DOUT", "VSS", "DIN"};
enum { VDD, DOUT, VSS, DIN };
enum : std::uint32_t { kSample = 1, kReset = 2 };

class Ws2812b : public Module {
  public:
    explicit Ws2812b(const Params &p) : reset_(ns(p.num("reset", 50) * 1000)) {}

    void start() override {
        sensitive(DIN);
        drive(DOUT, false, 0);
        sample_ = Delay{550, 625, 700}.at(corner());
        delay_ = Delay{200, 300, 400}.at(corner());
    }

    void on_change() override {
        if (bit(DIN)) {
            rise_ = now();
            schedule(sample_, kSample);
            if (count_ >= 24) // passed on
                drive(DOUT, Level::High, delay_, Strength::Strong, DelayMode::Transport);
        } else {
            fall_ = now();
            const Time high = fall_ - rise_;
            if (high + ns(100) > sample_ && high < sample_ + ns(100))
                warn("bit", "a high time near 0.6 µs may be read as a zero or as a one", high, sample_);
            schedule(reset_, kReset);
        }
    }

    void on_event(std::uint32_t tag) override {
        if (tag == kSample) {
            const bool one = bit(DIN);
            if (count_ < 24) {
                data_ = data_ << 1 | one;
                count_++;
            } else { // the next LED gets a clean bit: 0.4 or 0.8 µs high
                const Time end = rise_ + delay_ + ns(one ? 800 : 400);
                drive(DOUT, Level::Low, end > now() ? end - now() : 0, Strength::Strong, DelayMode::Transport);
            }
        } else if (!bit(DIN) && now() - fall_ >= reset_) {
            if (count_ >= 24)
                shown_ = data_;
            count_ = 0;
            data_ = 0;
        }
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t>) override {
        if (channel != "look")
            return;
        // Red, green and blue, as bright as a lamp of the analog engine with that part of its current.
        std::array<std::uint8_t, 3> light{};
        const unsigned values[] = {shown_ >> 8 & 255, shown_ >> 16 & 255, shown_ & 255};
        for (int i = 0; i < 3; i++)
            light[i] = values[i] ? static_cast<std::uint8_t>(45 + 210 * std::sqrt(values[i] / 255.0)) : 0;
        emit("light", light);
    }

  private:
    Time reset_, sample_ = 0, delay_ = 0, rise_ = 0, fall_ = 0;
    std::uint32_t data_ = 0, shown_ = 0;
    int count_ = 0;
};

} // namespace

THESEUS_MODULE("ws2812b", Ws2812b, kPins)
