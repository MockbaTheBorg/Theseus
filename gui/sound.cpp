// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sound.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef THESEUS_PULSE
#include <pulse/simple.h>
#endif

namespace {
constexpr int kRate = 48000, kBlock = kRate / 100;
constexpr double kReserve = kRate * 0.12; // samples kept waiting, because the window brings them in lumps
constexpr std::size_t kMost = kRate;
} // namespace

Sound::~Sound() {
    {
        const std::lock_guard lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void Sound::add(const std::string &speaker, const std::string &samples) {
    const std::lock_guard lock(mutex_);
    if (broken_)
        return;
    std::deque<float> &q = queues_[speaker];
    for (std::size_t i = 0; i + 1 < samples.size(); i += 2) {
        std::int16_t s;
        std::memcpy(&s, &samples[i], 2);
        q.push_back(static_cast<float>(s) / 32768);
    }
    if (q.size() > kMost)
        q.erase(q.begin(), q.end() - static_cast<std::ptrdiff_t>(kReserve));
    if (!thread_.joinable())
        thread_ = std::thread(&Sound::play, this);
    wake_.notify_all();
}

void Sound::silence() {
    const std::lock_guard lock(mutex_);
    queues_.clear();
}

void Sound::play() {
#ifdef THESEUS_PULSE
    const pa_sample_spec format{PA_SAMPLE_S16NE, kRate, 1};
    const pa_buffer_attr buffer{std::uint32_t(-1), kBlock * 2 * 5, std::uint32_t(-1), std::uint32_t(-1), std::uint32_t(-1)};
    pa_simple *out = nullptr;
    // Samples are taken as fast as they come. A circuit that runs too slowly for real time sounds lower, not broken.
    double speed = 1, place = 0;
    bool playing = false;
    for (;;) {
        std::vector<std::int16_t> block(kBlock);
        {
            std::unique_lock lock(mutex_);
            auto waiting = [this] {
                std::size_t n = 0;
                for (const auto &[ref, q] : queues_)
                    n = std::max(n, q.size());
                return static_cast<double>(n);
            };
            if (!playing) {
                wake_.wait(lock, [&] { return quit_ || waiting() >= kReserve; });
                playing = true, speed = 1, place = 0;
            }
            if (quit_)
                break;
            const double wish = std::clamp(waiting() / kReserve, 0.05, 2.0);
            speed += (wish - speed) * (std::abs(wish - speed) > 0.5 ? 0.03 : 0.004);
            const double step = std::abs(speed - 1) < 0.1 ? 1 + (speed - 1) / 20 : speed;
            for (std::int16_t &s : block) {
                const auto at = static_cast<std::size_t>(place);
                double sum = 0;
                for (const auto &[ref, q] : queues_)
                    if (at + 1 < q.size())
                        sum += q[at] + (q[at + 1] - q[at]) * (place - static_cast<double>(at));
                s = static_cast<std::int16_t>(std::clamp(sum, -1.0, 1.0) * 32767);
                place += step;
            }
            const auto used = static_cast<std::size_t>(place);
            place -= static_cast<double>(used);
            for (auto &[ref, q] : queues_)
                q.erase(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(std::min(used, q.size())));
            playing = waiting() > 1;
        }
        if (!out)
            out = pa_simple_new(nullptr, "Theseus", PA_STREAM_PLAYBACK, nullptr, "Loudspeakers", &format, nullptr, &buffer, nullptr);
        if (!out || pa_simple_write(out, block.data(), block.size() * 2, nullptr) < 0) {
            const std::lock_guard lock(mutex_);
            broken_ = true;
            break;
        }
    }
    if (out)
        pa_simple_free(out);
#else
    const std::lock_guard lock(mutex_);
    broken_ = true;
#endif
}
