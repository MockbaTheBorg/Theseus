// AT93C46 serial EEPROM with four wires. SPDX-License-Identifier: AGPL-3.0-or-later
//
// 64 words of 16 bits, or 128 bytes when ORG is low. The low byte of a word is the one at the even address.
#include <algorithm>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { CS, SK, DI, DO, ORG };
const char *const kPins[] = {"CS", "SK", "DI", "DO", "ORG", "VCC", "GND"};

class Chip : public Module {
  public:
    explicit Chip(const Params &p) : mem_(128, 0xff) {
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_);
    }

    void start() override {
        sensitive(CS);
        sensitive(SK, Edge::Both);
        drive(DO, Level::Z, 0);
        cs_ = bit(CS, false), sk_ = bit(SK);
    }

    void on_change() override {
        const bool cs = bit(CS, false), sk = bit(SK);
        if (cs != cs_) {
            if (cs) {
                require(now() - fell_, ns(250), "select", "CS was not low for long enough");
                phase_ = Start, status_ = busy_;
                if (status_)
                    drive(DO, false, output_.at(corner()));
            } else {
                if (phase_ == Code || phase_ == Data)
                    warn("command", "CS went low in the middle of an instruction");
                fell_ = now();
                status_ = false;
                phase_ = Done;
                drive(DO, Level::Z, Delay{20, 50, 100}.at(corner()));
            }
        }
        if (sk != sk_) {
            if (cs && cs_) {
                require(now() - edge_, ns(250), "clock", "SK is faster than 2 MHz");
                if (sk)
                    clock(sample(DI, 1, ns(100), "data-setup", "DI was not stable before SK went high"));
            }
            edge_ = now();
        }
        cs_ = cs, sk_ = sk;
    }

    void on_event(std::uint32_t) override {
        busy_ = false;
        if (status_)
            drive(DO, true, output_.at(corner()));
    }

    std::vector<MemoryView> memories() override { return {{"EEPROM", mem_, true, true}}; }

  private:
    enum Phase { Start, Code, Data, Read, Done };

    void clock(bool d) {
        switch (phase_) {
        case Start:
            if (!d)
                break;
            if (busy_) {
                warn("busy", "instruction ignored: the chip is still storing");
                phase_ = Done;
                break;
            }
            wide_ = bit(ORG); // open means wide
            phase_ = Code, word_ = 0, left_ = wide_ ? 8 : 9, status_ = false;
            drive(DO, Level::Z, Delay{20, 50, 100}.at(corner()));
            break;
        case Code:
            word_ = word_ << 1 | d;
            if (--left_ == 0)
                decode();
            break;
        case Data:
            word_ = word_ << 1 | d;
            if (--left_ == 0)
                store(all_, static_cast<std::uint16_t>(word_));
            break;
        case Read:
            if (left_ == 0)
                break; // the last bit stays
            left_--;
            drive(DO, word_ >> left_ & 1, output_.at(corner()));
            break;
        case Done:
            break;
        }
    }

    void decode() {
        const int bits = wide_ ? 6 : 7;
        const std::uint32_t code = word_ >> bits;
        at_ = word_ & ((1u << bits) - 1);
        all_ = false;
        phase_ = Done;
        switch (code) {
        case 2:
            word_ = wide_ ? mem_[at_ * 2] | mem_[at_ * 2 + 1] << 8 : mem_[at_];
            left_ = wide_ ? 16 : 8;
            phase_ = Read;
            drive(DO, false, output_.at(corner())); // a zero comes first
            break;
        case 1:
            phase_ = Data, word_ = 0, left_ = wide_ ? 16 : 8;
            break;
        case 3:
            store(false, 0xffff);
            break;
        default:
            switch (at_ >> (bits - 2)) {
            case 0:
                enabled_ = false;
                break;
            case 1:
                all_ = true;
                phase_ = Data, word_ = 0, left_ = wide_ ? 16 : 8;
                break;
            case 2:
                store(true, 0xffff);
                break;
            case 3:
                enabled_ = true;
            }
        }
    }

    void store(bool everywhere, std::uint16_t v) {
        phase_ = Done;
        if (!enabled_) {
            warn("not-enabled", "write ignored: EWEN must come first");
            return;
        }
        if (wide_) {
            for (std::uint32_t a = everywhere ? 0 : at_; a < (everywhere ? 64 : at_ + 1); a++)
                mem_[a * 2] = static_cast<std::uint8_t>(v), mem_[a * 2 + 1] = static_cast<std::uint8_t>(v >> 8);
        } else if (everywhere) {
            std::fill(mem_.begin(), mem_.end(), static_cast<std::uint8_t>(v));
        } else {
            mem_[at_] = static_cast<std::uint8_t>(v);
        }
        busy_ = true;
        schedule(Delay{1e6, 3e6, 10e6}.at(corner()));
    }

    std::vector<std::uint8_t> mem_;
    Delay output_{50, 120, 250};
    Phase phase_ = Done;
    std::uint32_t word_ = 0, at_ = 0;
    int left_ = 0;
    Time fell_ = -kSec, edge_ = -kSec;
    bool cs_ = false, sk_ = false, wide_ = true, enabled_ = false, busy_ = false, status_ = false, all_ = false;
};

} // namespace

THESEUS_MODULE("93c46", Chip, kPins)
