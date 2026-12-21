// Serial EEPROMs on the two-wire bus. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <utility>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

struct SerialKind {
    int address_bits, page;
    int address_bytes;       // after the device address
    std::uint8_t wired;      // which of the three address bits must match the pins; the others select a block
    bool refuses_data;       // no acknowledge for data while write protected
    Delay valid, write;      // SCL low to data, in ns; storing a page, in ns
    double high, low, setup; // of SCL and SDA in ns, at least
    double free;             // between stop and start
};

// Pins: A0 A1 A2 SCL SDA WP.
class SerialEeprom : public Module {
  public:
    SerialEeprom(const Params &p, const SerialKind &k)
        : kind_(k), mem_(std::size_t(1) << k.address_bits, 0xff), page_(k.page), filled_(k.page) {
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_);
    }

    void start() override {
        sensitive(SCL);
        sensitive(SDA);
        drive(SDA, Level::Z, 0);
        scl_ = bit(SCL), sda_ = bit(SDA);
    }

    void on_change() override {
        const bool scl = bit(SCL), sda = bit(SDA);
        if (scl && !scl_ && in(SDA) == Level::Z)
            warn("pull-up", "SDA floats: the bus needs a pull-up resistor");
        if (scl && scl_ && sda != sda_)
            sda ? stop() : begin();
        if (scl != scl_) {
            if (moving_)
                require(now() - edge_, ns(scl ? kind_.low : kind_.high), "clock", "SCL is faster than the chip allows");
            edge_ = now();
            scl ? rise(sda) : fall();
        }
        scl_ = scl, sda_ = sda;
    }

    void on_event(std::uint32_t) override { // the page is stored
        for (int i = 0; i < kind_.page; i++)
            if (std::exchange(filled_[i], 0))
                mem_[page_at_ + i] = page_[i];
        busy_ = false;
    }

    std::vector<MemoryView> memories() override { return {{"EEPROM", mem_, true, true}}; }

  private:
    enum { A0, A1, A2, SCL, SDA, WP };
    enum State { Idle, Receive, Acknowledge, Send, Listen };
    enum Byte { Device, Address, Data };

    void begin() {
        require(now() - stopped_, ns(kind_.free), "bus-free", "the bus was not free for long enough between stop and start");
        if (!busy_)
            std::fill(filled_.begin(), filled_.end(), 0);
        state_ = busy_ ? Idle : Receive;
        next_ = Device;
        count_ = 0;
        moving_ = true;
        drive(SDA, Level::Z, 0);
    }
    void stop() {
        stopped_ = now();
        // Only a stop right after an acknowledge starts the writing.
        const bool whole = state_ == Receive && next_ == Data && count_ <= 1;
        if (!busy_ && whole && std::find(filled_.begin(), filled_.end(), 1) != filled_.end()) {
            busy_ = true;
            schedule(kind_.write.at(corner()));
        } else if (!busy_) {
            std::fill(filled_.begin(), filled_.end(), 0);
        }
        state_ = Idle;
        moving_ = false;
        drive(SDA, Level::Z, 0);
    }

    void rise(bool sda) {
        if (state_ == Receive) {
            if (!is_valid(in(SDA)) || now() - changed_at(SDA) < ns(kind_.setup))
                sample(SDA, 1, ns(kind_.setup), "data-setup", "SDA was not stable before SCL went high");
            shift_ = static_cast<std::uint8_t>(shift_ << 1 | sda);
            count_++;
        } else if (state_ == Listen) {
            more_ = !sda;
        }
    }
    void fall() {
        switch (state_) {
        case Receive:
            if (count_ == 8) {
                const bool good = take(shift_);
                state_ = good ? Acknowledge : Idle;
                say(!good);
            }
            break;
        case Acknowledge:
            count_ = 0;
            state_ = reading_ ? Send : Receive;
            if (reading_)
                fetch();
            else
                say(true);
            break;
        case Send:
            count_++;
            if (count_ == 8)
                state_ = Listen;
            say(count_ == 8 || (shift_ >> (7 - count_) & 1));
            break;
        case Listen:
            count_ = 0;
            state_ = more_ ? Send : Idle;
            if (more_)
                fetch();
            break;
        case Idle:
            break;
        }
    }
    void say(bool high) { drive(SDA, high ? Level::Z : Level::Low, kind_.valid.at(corner())); }
    void fetch() {
        shift_ = mem_[at_];
        at_ = (at_ + 1) % mem_.size();
        say(shift_ >> 7);
    }

    bool take(std::uint8_t v) { // whether to acknowledge
        switch (next_) {
        case Device: {
            const int pins = bit(A0, false) | bit(A1, false) << 1 | bit(A2, false) << 2;
            if (v >> 4 != 0xa || ((v >> 1 ^ pins) & kind_.wired))
                return false;
            reading_ = v & 1;
            block_ = static_cast<std::uint32_t>(v >> 1 & 7 & ~kind_.wired);
            if (reading_ && kind_.wired != 7)
                at_ = (at_ & 0xff) | block_ << 8;
            next_ = Address, taken_ = 0;
            return true;
        }
        case Address:
            at_ = taken_++ ? (at_ << 8 | v) : v;
            if (taken_ == kind_.address_bytes) {
                at_ = (kind_.wired != 7 ? at_ | block_ << 8 : at_) % mem_.size();
                page_at_ = at_ - at_ % kind_.page;
                next_ = Data;
            }
            return true;
        default:
            if (bit(WP, false)) {
                warn("protected", "write ignored: the chip is write protected");
                return !kind_.refuses_data;
            }
            page_[at_ % kind_.page] = v;
            filled_[at_ % kind_.page] = 1;
            at_ = page_at_ + (at_ + 1) % kind_.page;
            return true;
        }
    }

    SerialKind kind_;
    std::vector<std::uint8_t> mem_, page_;
    std::vector<char> filled_; // which bytes of the page have come
    State state_ = Idle;
    Byte next_ = Device;
    std::uint32_t at_ = 0, page_at_ = 0, block_ = 0;
    std::uint8_t shift_ = 0;
    int count_ = 0, taken_ = 0;
    Time edge_ = 0, stopped_ = -kSec;
    bool scl_ = true, sda_ = true, reading_ = false, more_ = false, busy_ = false, moving_ = false;
};

} // namespace theseus
