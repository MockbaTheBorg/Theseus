// Oscilloscope with four channels. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Analog nets are recorded at every step of the solver, digital ones at every change. Between two
// samples the voltage moves in a straight line; a jump is two samples at the same time.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "theseus/module.h"
#include "theseus/recorder.h"

using namespace theseus;

namespace {

constexpr int kChannels = 4;
const char *const kPins[] = {"CH1", "CH2", "CH3", "CH4", "GND"};

class Oscilloscope : public Module {
  public:
    explicit Oscilloscope(const Params &) {}

    void start() override {}

    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel != "arm" || b.size() != sizeof settings_)
            return;
        RecorderSettings wanted;
        std::memcpy(&wanted, b.data(), sizeof wanted);
        if (!wanted.possible(kChannels))
            return;
        settings_ = wanted;
        run_++; // events of the previous recording no longer count
        ring_.clear();
        oldest_ = 0;
        armed_ = now();
        triggered_ = full_ = ending_ = false;
        ready_ = settings_.before <= 0;
        was_low_ = was_high_ = false;
        for (int i = 0; i < kChannels; i++)
            range_[i] = {INFINITY, -INFINITY};
        listen(true);
        push(read());
        if (!ready_)
            schedule(settings_.before, tag(kReady));
        if (settings_.timeout > 0)
            schedule(settings_.before + settings_.timeout, tag(kTimeout));
        if (settings_.channel < 0 && ready_)
            trigger(now(), true);
    }

    void on_change() override {
        if (!active_ || ending_)
            return;
        // Digital nets jump. The analog ones are somewhere between two steps.
        push(before_jump());
        push(read());
    }

    void on_voltage() override {
        if (active_ && !ending_)
            push(read());
    }

    void on_event(std::uint32_t t) override {
        if (t >> 2 != (run_ & 0x3fffffff) || !active_)
            return;
        switch (t & 3) {
        case kReady:
            ready_ = true;
            if (settings_.channel < 0)
                trigger(now(), true);
            break;
        case kTimeout:
            if (!triggered_)
                trigger(now(), false);
            break;
        case kEnd:
            finish();
            break;
        }
    }

  private:
    static constexpr std::size_t kDepth = 1 << 18;
    enum : std::uint32_t { kReady, kTimeout, kEnd };
    std::uint32_t tag(std::uint32_t kind) const { return (run_ & 0x3fffffff) << 2 | kind; }

    void listen(bool on) {
        if (on == active_)
            return;
        active_ = on;
        for (int i = 0; i < kChannels; i++)
            if (on ? (analog_[i] = is_analog(i)) : analog_[i])
                watch_voltage(i, on);
            else if (on)
                sensitive(i, Edge::Both);
        if (!on)
            release(0, kChannels);
    }

    ScopeSample read() const {
        ScopeSample s{now(), {}};
        for (int i = 0; i < kChannels; i++)
            s.volts[i] = static_cast<float>(voltage(i));
        return s;
    }
    ScopeSample before_jump() const {
        ScopeSample s = read();
        for (int i = 0; i < kChannels; i++)
            if (!analog_[i])
                s.volts[i] = newest().volts[i];
        return s;
    }
    const ScopeSample &newest() const { return ring_[(oldest_ + ring_.size() - 1) % ring_.size()]; }

    void push(const ScopeSample &s) {
        const ScopeSample last = ring_.empty() ? s : newest();
        if (ring_.size() < kDepth) {
            ring_.push_back(s);
        } else if (triggered_ && ring_[(oldest_ + 1) % kDepth].time > beginning()) { // this would lose the beginning
            full_ = ending_ = true;
            schedule(0, tag(kEnd));
            return;
        } else {
            ring_[oldest_] = s;
            oldest_ = (oldest_ + 1) % kDepth;
        }
        for (int i = 0; i < kChannels; i++)
            if (!std::isnan(s.volts[i])) {
                range_[i].low = std::min(range_[i].low, s.volts[i]);
                range_[i].high = std::max(range_[i].high, s.volts[i]);
            }
        if (!triggered_ && settings_.channel >= 0)
            look_for_edge(last, s);
    }

    void look_for_edge(const ScopeSample &last, const ScopeSample &s) {
        const int c = settings_.channel;
        const float a = last.volts[c], b = s.volts[c];
        if (std::isnan(b))
            return;
        // Half way between the lowest and the highest voltage, unless the user wants another level.
        const Range r = range_[c].high - range_[c].low > 0.6f * (before_[c].high - before_[c].low) ? range_[c] : before_[c];
        const float wide = r.high - r.low;
        const float level = std::isnan(settings_.level) ? (r.low + r.high) / 2 : static_cast<float>(settings_.level);
        if (wide < 2e-3f)
            return;
        const float margin = std::min(0.1f * wide, 0.2f);
        const bool up = was_low_ && b >= level, down = was_high_ && b <= level;
        if (ready_ && ((up && settings_.edges & 1) || (down && settings_.edges & 2))) {
            const float part = a == b || std::isnan(a) ? 1 : std::clamp((level - a) / (b - a), 0.f, 1.f);
            trigger(last.time + static_cast<Time>(static_cast<double>(s.time - last.time) * part), true);
        }
        was_low_ = b < level - margin || (was_low_ && b < level);
        was_high_ = b > level + margin || (was_high_ && b > level);
    }

    Time beginning() const { return std::max(armed_, trigger_ - settings_.before); }

    void trigger(Time at, bool real) {
        triggered_ = true;
        real_ = real;
        trigger_ = at;
        schedule(std::max<Time>(at + settings_.after - now(), 0), tag(kEnd));
    }

    void finish() {
        if (!full_)
            push(before_jump());
        listen(false);
        std::copy(std::begin(range_), std::end(range_), before_);
        std::rotate(ring_.begin(), ring_.begin() + static_cast<std::ptrdiff_t>(oldest_), ring_.end());
        oldest_ = 0;
        const Time from = trigger_ - settings_.before;
        auto first = std::upper_bound(ring_.begin(), ring_.end(), from,
                                      [](Time t, const ScopeSample &s) { return t < s.time; });
        if (first != ring_.begin())
            --first;
        const RecorderHeader h{from, trigger_, now(), static_cast<std::uint32_t>(ring_.end() - first), settings_.request,
                               real_, full_};
        std::vector<std::uint8_t> out(sizeof h + h.samples * sizeof(ScopeSample));
        std::memcpy(out.data(), &h, sizeof h);
        std::memcpy(out.data() + sizeof h, &*first, h.samples * sizeof(ScopeSample));
        emit("frame", out);
    }

    struct Range {
        float low = 0, high = 0;
    };
    RecorderSettings settings_;
    std::uint32_t run_ = 0;
    std::vector<ScopeSample> ring_;
    std::size_t oldest_ = 0;
    Range range_[kChannels], before_[kChannels]; // of this recording and the last one
    bool analog_[kChannels] = {};
    Time armed_ = 0, trigger_ = 0;
    bool active_ = false, ready_ = false, triggered_ = false, real_ = false, full_ = false, ending_ = false;
    bool was_low_ = false, was_high_ = false; // clearly below or above the trigger level since it was crossed last
};

} // namespace

THESEUS_MODULE("oscilloscope", Oscilloscope, kPins)
