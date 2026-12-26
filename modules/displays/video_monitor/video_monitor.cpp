// A black and white monitor for composite video. SPDX-License-Identifier: AGPL-3.0-or-later
//
// It follows the voltage at VIDEO as a monitor does: the lowest level is the sync tip, a level less than 0.15 V
// above it is sync, and the picture goes from black at 0.3 V above the tip to white at 1 V. A sync pulse of up to
// 16 us ends a line; a longer one is the vertical sync, which ends the picture. Each line is drawn from the end of
// its sync to the start of the next, across `dots` dots, and the picture has as many rows as it had lines, so it
// shows all that lies between the sync pulses.
#include <algorithm>
#include <limits>
#include <vector>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { VIDEO, GND };
const char *const kPins[] = {"VIDEO", "GND"};

class Monitor : public Module {
  public:
    explicit Monitor(const Params &p) : dots_(std::clamp(static_cast<int>(p.num("dots", 640)), 64, 2048)) {
        const std::string c = p.str("colour", "white");
        colour_[0] = c == "white" ? 235 : c == "amber" ? 255 : 80;
        colour_[1] = c == "white" ? 240 : c == "amber" ? 176 : 255;
        colour_[2] = c == "white" ? 255 : c == "amber" ? 0 : 110;
    }

    void start() override {
        if (is_analog(VIDEO))
            watch_voltage(VIDEO, true);
        else
            sensitive(VIDEO);
    }
    void on_voltage() override { follow(); }
    void on_change() override { follow(); }

    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel != "look")
            return;
        const bool text = !b.empty() && b[0] == 't'; // one byte for each dot, which the command line can print
        const std::size_t rows = picture_.size() / static_cast<std::size_t>(dots_);
        std::vector<std::uint8_t> f{static_cast<std::uint8_t>(dots_), static_cast<std::uint8_t>(dots_ >> 8),
                                    static_cast<std::uint8_t>(rows), static_cast<std::uint8_t>(rows >> 8), 0, 255};
        f.reserve(6 + picture_.size() * (text ? 1 : 3));
        for (const std::uint8_t v : picture_)
            if (text)
                f.push_back(v);
            else
                for (const int c : colour_)
                    f.push_back(static_cast<std::uint8_t>(c * v / 255));
        emit("frame", f);
    }

  private:
    static constexpr double kSync = 0.15, kBlack = 0.3, kWhite = 1.0;
    static constexpr Time kLongest = 16 * kUs; // of a horizontal sync pulse, and the shortest line

    void follow() {
        const double v = voltage(VIDEO) - voltage(GND);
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
            }
        }
        if (!sync) {
            const auto b = static_cast<std::uint8_t>(std::clamp((v - tip_ - kBlack) / (kWhite - kBlack), 0.0, 1.0) * 255);
            if (spans_.empty() || spans_.back().level != b)
                spans_.push_back({now(), b});
        }
    }

    // Draws the line that ends now, after the picture before it if a vertical sync came between them.
    void end_line() {
        if (vertical_) {
            vertical_ = false;
            picture_.swap(field_);
            field_.clear();
            tip_ = lowest_; // the sync tip of the picture just ended, for the next
            lowest_ = std::numeric_limits<double>::infinity();
        }
        if (field_.size() >= static_cast<std::size_t>(dots_) * 1024 || spans_.empty())
            return;
        const double wide = static_cast<double>(now() - line_start_);
        std::size_t s = 0;
        for (int x = 0; x < dots_; x++) {
            const Time t = line_start_ + static_cast<Time>((x + 0.5) * wide / dots_);
            while (s + 1 < spans_.size() && spans_[s + 1].at <= t)
                s++;
            field_.push_back(spans_[s].at <= t ? spans_[s].level : 0);
        }
    }

    struct Span {
        Time at;
        std::uint8_t level;
    };
    int dots_;
    int colour_[3];
    double tip_ = std::numeric_limits<double>::infinity(), lowest_ = std::numeric_limits<double>::infinity();
    bool sync_ = false, vertical_ = false;
    Time sync_start_ = 0, line_start_ = 0;
    std::vector<Span> spans_;
    std::vector<std::uint8_t> field_, picture_;
};

} // namespace

THESEUS_MODULE("video-monitor", Monitor, kPins)
