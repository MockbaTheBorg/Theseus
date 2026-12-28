// A colour monitor with separate luminance and colour inputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Y is followed as the black and white monitor follows composite video: the lowest level is the sync tip, a level
// less than 0.15 V above it is sync, black and white are set above it. A sync pulse of up to 16 us ends a line; a
// longer one ends the picture. Each line is drawn from the end of its sync to the start of the next, across
// `dots` dots.
//
// C is the colour carrier, a square wave of about 3.58 MHz whose rising edges the monitor times. Those in the first
// 8 us after the sync are the burst; later ones carry the hue in how late they come after the burst, as the phase
// of NTSC: the burst lies at 180 degrees, and a later edge turns the colour the other way. A carrier adds colour
// of a fixed strength, and lifts the luminance a little, as on the boards that feed it into the video. Where C
// does not change, the picture is grey.
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { Y, C, GND };
const char *const kPins[] = {"Y", "C", "GND"};

class Monitor : public Module {
  public:
    explicit Monitor(const Params &p)
        : dots_(std::clamp(static_cast<int>(p.num("dots", 640)), 64, 2048)), black_(p.num("black", 0.3)),
          white_(std::max(p.num("white", 1.0), black_ + 0.01)) {}

    void start() override {
        if (is_analog(Y))
            watch_voltage(Y, true);
        else
            sensitive(Y);
        sensitive(C, Edge::Rise);
    }
    void on_voltage() override { follow(); }
    void on_change() override {
        if (changed(C) && bit(C))
            carrier();
        if (!is_analog(Y) && changed(Y))
            follow();
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel != "look")
            return;
        const bool text = !b.empty() && b[0] == 't';
        const std::size_t rows = picture_.size() / static_cast<std::size_t>(dots_);
        std::vector<std::uint8_t> f{static_cast<std::uint8_t>(dots_), static_cast<std::uint8_t>(dots_ >> 8),
                                    static_cast<std::uint8_t>(rows), static_cast<std::uint8_t>(rows >> 8), 0, 255};
        f.reserve(6 + picture_.size() * (text ? 1 : 3));
        for (const Dot &d : picture_)
            if (text)
                f.push_back(static_cast<std::uint8_t>((d.r * 299 + d.g * 587 + d.b * 114) / 1000));
            else
                f.insert(f.end(), {d.r, d.g, d.b});
        emit("frame", f);
    }

  private:
    static constexpr double kSync = 0.15;
    static constexpr Time kLongest = 16 * kUs; // of a horizontal sync pulse, and the shortest line
    static constexpr Time kBurst = 8 * kUs;    // after the sync
    static constexpr double kStrength = 0.3, kLift = 0.12;

    struct Dot {
        std::uint8_t r, g, b;
    };
    struct Span {
        Time at;
        double level;
    };
    struct Hue {
        Time at, until;
        double phase; // in turns after the burst
    };

    void follow() {
        const double v = voltage(Y) - voltage(GND);
        if (!(v == v))
            return; // not driven
        lowest_ = std::min(lowest_, v);
        tip_ = std::min(tip_, v);
        const bool sync = v < tip_ + kSync;
        if (sync != sync_) {
            sync_ = sync;
            if (sync) {
                sync_start_ = now();
                if (now() - line_start_ >= kLongest)
                    end_line();
            } else {
                if (now() - sync_start_ > kLongest)
                    vertical_ = true;
                line_start_ = now();
                spans_.clear();
                hues_.clear();
            }
        }
        if (!sync) {
            const double level = std::clamp((v - tip_ - black_) / (white_ - black_), 0.0, 1.0);
            if (spans_.empty() || spans_.back().level != level)
                spans_.push_back({now(), level});
        }
    }

    void carrier() {
        const Time t = now();
        if (sync_)
            return;
        if (t - line_start_ < kBurst) {
            if (burst_ >= 0 && t - burst_ < 2 * kUs / 5)
                period_ = t - burst_;
            burst_ = t;
            return;
        }
        if (burst_ < 0 || period_ <= 0)
            return;
        const double phase = std::fmod(static_cast<double>(t - burst_) / static_cast<double>(period_), 1.0);
        const Time start = t - static_cast<Time>(phase * static_cast<double>(period_));
        if (!hues_.empty()) {
            Hue &last = hues_.back();
            const double d = std::abs(phase - last.phase);
            if (std::min(d, 1 - d) < 0.02 && start <= last.until + period_ / 4) {
                last.until = start + period_;
                return;
            }
            last.until = std::min(last.until, start);
        }
        hues_.push_back({start, start + period_, phase});
    }

    Dot colour(double level, const Hue *hue) const {
        double u = 0, v = 0;
        if (hue) {
            const double angle = M_PI - 2 * M_PI * hue->phase;
            u = kStrength * std::cos(angle);
            v = kStrength * std::sin(angle);
            level += kLift;
        }
        auto byte = [](double x) { return static_cast<std::uint8_t>(std::clamp(x, 0.0, 1.0) * 255 + 0.5); };
        return {byte(level + 1.140 * v), byte(level - 0.395 * u - 0.581 * v), byte(level + 2.032 * u)};
    }

    // Draws the line that ends now, after the picture before it if a vertical sync came between them.
    void end_line() {
        if (vertical_) {
            vertical_ = false;
            picture_.swap(field_);
            field_.clear();
            tip_ = lowest_;
            lowest_ = std::numeric_limits<double>::infinity();
        }
        if (field_.size() >= static_cast<std::size_t>(dots_) * 1024 || spans_.empty())
            return;
        const double wide = static_cast<double>(now() - line_start_);
        std::size_t s = 0, h = 0;
        for (int x = 0; x < dots_; x++) {
            const Time t = line_start_ + static_cast<Time>((x + 0.5) * wide / dots_);
            while (s + 1 < spans_.size() && spans_[s + 1].at <= t)
                s++;
            while (h < hues_.size() && hues_[h].until <= t)
                h++;
            const Hue *hue = h < hues_.size() && hues_[h].at <= t ? &hues_[h] : nullptr;
            field_.push_back(colour(spans_[s].at <= t ? spans_[s].level : 0, hue));
        }
    }

    int dots_;
    double black_, white_;
    double tip_ = std::numeric_limits<double>::infinity(), lowest_ = std::numeric_limits<double>::infinity();
    bool sync_ = false, vertical_ = false;
    Time sync_start_ = 0, line_start_ = 0, burst_ = -1, period_ = 0;
    std::vector<Span> spans_;
    std::vector<Hue> hues_;
    std::vector<Dot> field_, picture_;
};

} // namespace

THESEUS_MODULE("colour-monitor", Monitor, kPins)
