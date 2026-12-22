// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sound.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef THESEUS_PULSE
#include <pulse/simple.h>
#elif defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {
constexpr int kRate = 48000, kBlock = kRate / 100;
constexpr double kReserve = kRate * 0.12; // samples kept waiting, because the window brings them in lumps
constexpr std::size_t kMost = kRate;

#ifdef THESEUS_PULSE
#define THESEUS_SOUND
// The sound server of Linux. A write waits while its buffer is full, which keeps the pace.
class Output {
  public:
    bool write(const std::vector<std::int16_t> &block) {
        static const pa_sample_spec format{PA_SAMPLE_S16NE, kRate, 1};
        static const pa_buffer_attr buffer{std::uint32_t(-1), kBlock * 2 * 5, std::uint32_t(-1), std::uint32_t(-1), std::uint32_t(-1)};
        if (!out_)
            out_ = pa_simple_new(nullptr, "Theseus", PA_STREAM_PLAYBACK, nullptr, "Loudspeakers", &format, nullptr, &buffer, nullptr);
        return out_ && pa_simple_write(out_, block.data(), block.size() * 2, nullptr) >= 0;
    }
    ~Output() {
        if (out_)
            pa_simple_free(out_);
    }

  private:
    pa_simple *out_ = nullptr;
};
#elif defined(_WIN32)
#define THESEUS_SOUND
// The wave output of Windows, with a few blocks under way. A write waits until one of them has been played.
class Output {
  public:
    bool write(const std::vector<std::int16_t> &block) {
        if (!out_) {
            const WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, kRate, kRate * 2, 2, 16, 0};
            done_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!done_ || waveOutOpen(&out_, WAVE_MAPPER, &format, reinterpret_cast<DWORD_PTR>(done_), 0, CALLBACK_EVENT) !=
                              MMSYSERR_NOERROR) {
                out_ = nullptr;
                return false;
            }
        }
        Slot *free = nullptr;
        while (!free) {
            for (Slot &s : slots_)
                if (!s.busy || (s.header.dwFlags & WHDR_DONE)) {
                    free = &s;
                    break;
                }
            if (!free)
                WaitForSingleObject(done_, 100);
        }
        if (free->busy)
            waveOutUnprepareHeader(out_, &free->header, sizeof free->header);
        free->samples = block;
        free->header = {};
        free->header.lpData = reinterpret_cast<LPSTR>(free->samples.data());
        free->header.dwBufferLength = static_cast<DWORD>(free->samples.size() * 2);
        free->busy = waveOutPrepareHeader(out_, &free->header, sizeof free->header) == MMSYSERR_NOERROR &&
                     waveOutWrite(out_, &free->header, sizeof free->header) == MMSYSERR_NOERROR;
        return free->busy;
    }
    ~Output() {
        if (out_) {
            waveOutReset(out_);
            for (Slot &s : slots_)
                if (s.busy)
                    waveOutUnprepareHeader(out_, &s.header, sizeof s.header);
            waveOutClose(out_);
        }
        if (done_)
            CloseHandle(done_);
    }

  private:
    struct Slot {
        WAVEHDR header{};
        std::vector<std::int16_t> samples;
        bool busy = false;
    };
    HWAVEOUT out_ = nullptr;
    HANDLE done_ = nullptr;
    Slot slots_[5];
};
#endif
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
#ifdef THESEUS_SOUND
    Output out;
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
        if (!out.write(block)) {
            const std::lock_guard lock(mutex_);
            broken_ = true;
            break;
        }
    }
#else
    const std::lock_guard lock(mutex_);
    broken_ = true;
#endif
}
