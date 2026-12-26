// A cassette player whose tape is a file. SPDX-License-Identifier: AGPL-3.0-or-later
//
// It plays as soon as the tape is in, from its beginning, and stops at its end. OUT is high or low, as the signal
// on the tape is above or below its middle. A tape is one of:
//
// - a WAV file: 8 or 16 bits, of any rate and number of channels, of which the first is played. Its level follows
//   the sign of the samples, with a little hysteresis, so that noise around the middle does not count;
// - a program of the ZX81, a .p file: the bytes from 4009h on, as SAVE writes them. The tape then holds what the
//   ZX81 would write: a second of silence, the name "P" and the bytes, each bit as 4 pulses for a 0 or 9 for a 1, of
//   150 us high and 150 us low, and 1300 us of silence after each bit.
//
// A tape can be put in and taken out while the circuit runs: the bytes of a file on the input "insert", and
// nothing on "eject".
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { OUT, GND };
const char *const kPins[] = {"OUT", "GND"};

class Player : public Module {
  public:
    explicit Player(const Params &p) {
        if (std::string f = p.str("image"); !f.empty() && p.flag("inserted", true)) {
            std::ifstream in(f, std::ios::binary);
            if (!in)
                missing_ = true;
            else
                bad_ = !load({std::istreambuf_iterator<char>(in), {}});
        }
    }

    void start() override {
        if (missing_)
            warn("no-tape", "the tape file does not exist, so the player is empty");
        if (bad_)
            warn("tape", "the tape is neither a WAV file of 8 or 16 bits nor a .p file, so the player is empty");
        drive(OUT, false, 0);
        play();
    }

    void on_event(std::uint32_t tag) override {
        if (tag != serial_ || next_ >= edges_.size())
            return; // planned for a tape that is out now
        high_ = !high_;
        drive(OUT, high_, 0);
        if (++next_ < edges_.size())
            schedule(began_ + edges_[next_] - now(), serial_);
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t> bytes) override {
        if (channel == "insert") {
            if (!load({bytes.begin(), bytes.end()}))
                warn("tape", "the tape is neither a WAV file of 8 or 16 bits nor a .p file, so the player is empty");
        } else if (channel == "eject") {
            edges_.clear();
        } else {
            return;
        }
        play();
    }

  private:
    // From now on, what is on the tape; nothing when it is empty.
    void play() {
        serial_++;
        next_ = 0;
        began_ = now();
        if (high_) {
            high_ = false;
            drive(OUT, false, 0);
        }
        if (!edges_.empty())
            schedule(edges_[0], serial_);
    }

    // The moments at which the level changes, from the start of the tape. False: the bytes are no tape.
    bool load(const std::vector<std::uint8_t> &b) {
        edges_.clear();
        if (b.size() >= 12 && std::string(b.begin(), b.begin() + 4) == "RIFF" &&
            std::string(b.begin() + 8, b.begin() + 12) == "WAVE")
            return wave(b);
        if (b.empty())
            return false;
        zx81(b);
        return true;
    }

    bool wave(const std::vector<std::uint8_t> &b) {
        auto u16 = [&](std::size_t at) { return static_cast<unsigned>(b[at] | b[at + 1] << 8); };
        auto u32 = [&](std::size_t at) { return static_cast<std::uint32_t>(u16(at) | u16(at + 2) << 16); };
        unsigned format = 0, channels = 0, bits = 0;
        std::uint32_t rate = 0;
        for (std::size_t at = 12; at + 8 <= b.size();) {
            const std::string id(b.begin() + static_cast<long>(at), b.begin() + static_cast<long>(at) + 4);
            const std::size_t size = u32(at + 4), body = at + 8;
            if (id == "fmt " && size >= 16 && body + 16 <= b.size()) {
                format = u16(body);
                channels = u16(body + 2);
                rate = u32(body + 4);
                bits = u16(body + 14);
            } else if (id == "data") {
                if (format != 1 || !channels || !rate || (bits != 8 && bits != 16))
                    return false;
                const std::size_t step = channels * bits / 8, end = std::min(b.size(), body + size);
                bool high = false;
                std::size_t n = 0;
                for (std::size_t s = body; s + step <= end; s += step, n++) {
                    const int v = bits == 8 ? (b[s] - 128) * 256 : static_cast<std::int16_t>(u16(s));
                    if (v > 1000 && !high)
                        high = true;
                    else if (v < -1000 && high)
                        high = false;
                    else
                        continue;
                    edges_.push_back(static_cast<Time>(n * (kSec / rate)));
                }
                return true;
            }
            at = body + size + (size & 1);
        }
        return false;
    }

    void zx81(const std::vector<std::uint8_t> &program) {
        Time t = kSec;
        auto byte = [&](std::uint8_t v) {
            for (int i = 7; i >= 0; i--) {
                for (int p = v >> i & 1 ? 9 : 4; p > 0; p--) {
                    edges_.push_back(t);
                    edges_.push_back(t + 150 * kUs);
                    t += 300 * kUs;
                }
                t += 1300 * kUs;
            }
        };
        byte(0x35 | 0x80); // "P", the last letter of the name
        for (const std::uint8_t v : program)
            byte(v);
    }

    std::vector<Time> edges_;
    std::size_t next_ = 0;
    Time began_ = 0;
    std::uint32_t serial_ = 0;
    bool high_ = false, missing_ = false, bad_ = false;
};

} // namespace

THESEUS_MODULE("cassette-player", Player, kPins)
