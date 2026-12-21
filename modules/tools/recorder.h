// The recording half of the oscilloscope and the logic analyzer. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

#include "theseus/module.h"
#include "theseus/recorder.h"

// Pins 0 to `channels` - 1 are the inputs.
class Recorder : public theseus::Module {
  public:
    explicit Recorder(int channels) : channels_(channels) {}

    void start() override {}

    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel != "arm" || b.size() != sizeof settings_)
            return;
        theseus::RecorderSettings wanted;
        std::memcpy(&wanted, b.data(), sizeof wanted);
        if (!wanted.possible(channels_))
            return;
        settings_ = wanted;
        run_++; // events of the previous recording no longer count
        ring_.clear();
        oldest_ = 0;
        armed_ = now();
        triggered_ = full_ = ending_ = false;
        active_ = true;
        sensitive(0, channels_, theseus::Edge::Both);
        record();
        definite_ = ring_.back().val;
        matched_ = matches(ring_.back());
        if (settings_.before > 0)
            schedule(settings_.before, tag(kReady));
        else
            ready();
        if (settings_.timeout > 0 && active_ && !triggered_)
            schedule(settings_.before + settings_.timeout, tag(kTimeout));
    }

    void on_change() override {
        if (!active_ || ending_)
            return;
        record();
        const theseus::RecorderSample &s = ring_[(oldest_ + ring_.size() - 1) % ring_.size()];
        const std::uint32_t known = ~(s.z | s.x), before = definite_;
        definite_ = (definite_ & ~known) | (s.val & known);
        const bool matched = matches(s), was_matched = std::exchange(matched_, matched);
        if (triggered_ || now() < armed_ + settings_.before || !matched)
            return;
        if (settings_.channel < 0) {
            if (!was_matched)
                trigger(true);
            return;
        }
        const std::uint32_t edge = (definite_ ^ before) >> settings_.channel & 1;
        const bool high = definite_ >> settings_.channel & 1;
        if (edge && (settings_.edges & (high ? 1 : 2)))
            trigger(true);
    }

    void on_event(std::uint32_t t) override {
        if (t >> 2 != (run_ & 0x3fffffff) || !active_)
            return;
        switch (t & 3) {
        case kReady:
            ready();
            break;
        case kTimeout:
            if (!triggered_)
                trigger(false);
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

    void ready() { // what came before the trigger is recorded
        if (!triggered_ && settings_.channel < 0 && matched_)
            trigger(true);
    }

    bool matches(const theseus::RecorderSample &s) const {
        return !((s.val ^ settings_.value) & settings_.mask) && !((s.z | s.x) & settings_.mask);
    }

    void record() {
        theseus::RecorderSample s{now(), 0, 0, 0};
        each_run(0, channels_, [&](const theseus::NetGroup &g, int bit, int n, int at) {
            const std::uint64_t keep = theseus::low_bits(n);
            s.val |= static_cast<std::uint32_t>((g.now.val >> bit & keep) << at);
            s.z |= static_cast<std::uint32_t>((g.now.z >> bit & keep) << at);
            s.x |= static_cast<std::uint32_t>(((g.now.x | g.now.settle) >> bit & keep) << at);
        });
        if (ring_.size() < kDepth) {
            ring_.push_back(s);
            return;
        }
        if (triggered_ && ring_[(oldest_ + 1) % kDepth].time > beginning()) { // this would lose the beginning
            full_ = ending_ = true;
            schedule(0, tag(kEnd));
            return;
        }
        ring_[oldest_] = s;
        oldest_ = (oldest_ + 1) % kDepth;
    }

    theseus::Time beginning() const { return std::max(armed_, trigger_ - settings_.before); }

    void trigger(bool real) {
        triggered_ = true;
        real_ = real;
        trigger_ = now();
        schedule(settings_.after, tag(kEnd));
    }

    void finish() {
        active_ = false;
        release(0, channels_);
        std::rotate(ring_.begin(), ring_.begin() + static_cast<std::ptrdiff_t>(oldest_), ring_.end());
        oldest_ = 0;
        // The last sample before the beginning tells the levels there.
        const theseus::Time from = trigger_ - settings_.before;
        auto first = std::upper_bound(ring_.begin(), ring_.end(), from,
                                      [](theseus::Time t, const theseus::RecorderSample &s) { return t < s.time; });
        if (first != ring_.begin())
            --first;
        const theseus::RecorderHeader h{from, trigger_, now(), static_cast<std::uint32_t>(ring_.end() - first),
                                        settings_.request, real_, full_};
        std::vector<std::uint8_t> out(sizeof h + h.samples * sizeof(theseus::RecorderSample));
        std::memcpy(out.data(), &h, sizeof h);
        std::memcpy(out.data() + sizeof h, &*first, h.samples * sizeof(theseus::RecorderSample));
        emit("frame", out);
    }

    int channels_;
    theseus::RecorderSettings settings_;
    std::uint32_t run_ = 0;
    std::vector<theseus::RecorderSample> ring_;
    std::size_t oldest_ = 0;
    theseus::Time armed_ = 0, trigger_ = 0;
    std::uint32_t definite_ = 0; // last low or high level of each channel
    bool active_ = false, triggered_ = false, real_ = false, full_ = false, ending_ = false, matched_ = false;
};
