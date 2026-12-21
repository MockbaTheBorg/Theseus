// A chip on the two-wire bus that answers to an address. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: NXP UM10204, I2C-bus specification, rev. 7.0. The module only says what it does with bytes; start, stop,
// acknowledge and the timing of the bus are here.
#pragma once

#include <cstdint>
#include <utility>

#include "theseus/module.h"

namespace theseus {

struct I2cTiming {
    double low, high; // of SCL in ns, at least: 4700 and 4000 in standard mode, 1300 and 600 in fast mode
    double setup;     // of SDA before SCL rises
    double free;      // between stop and start
    Delay valid;      // SCL low to SDA, in ns
};
constexpr I2cTiming kStandardMode{4700, 4000, 250, 4700, {100, 300, 3450}};
constexpr I2cTiming kFastMode{1300, 600, 100, 1300, {100, 300, 900}};

// Base is Module, or a module class that the chip shares its state with.
template <class Base = Module> class I2cTarget : public Base {
  protected:
    template <class... Args>
    I2cTarget(int scl, int sda, const I2cTiming &t, Args &&...args)
        : Base(std::forward<Args>(args)...), scl_pin_(scl), sda_pin_(sda), timing_(t) {}

    // The chip is addressed with these 7 bits: answer whether it acknowledges.
    virtual bool addressed(std::uint8_t address, bool read) = 0;
    virtual bool received(std::uint8_t) = 0; // whether it acknowledges
    virtual std::uint8_t to_send() { return 0xff; }
    virtual void stopped() {}

    // `pulled`: the board of the chip has pull-up resistors on both lines; SCL is then a bidir pin.
    void start_bus(bool pulled = false) {
        pulled_ = pulled;
        this->sensitive(scl_pin_);
        this->sensitive(sda_pin_);
        if (pulled)
            this->drive(scl_pin_, Level::High, 0, Strength::Weak);
        say(true);
        scl_ = this->bit(scl_pin_), sda_ = this->bit(sda_pin_);
    }

    // To be called from on_change().
    void bus_changed() {
        const bool scl = this->bit(scl_pin_), sda = this->bit(sda_pin_);
        if (scl && !scl_ && this->in(sda_pin_) == Level::Z)
            this->warn("pull-up", "SDA floats: the bus needs a pull-up resistor");
        if (scl && scl_ && sda != sda_) {
            if (sda) {
                stopped_at_ = this->now();
                if (state_ != Idle)
                    stopped();
                state_ = Idle;
                moving_ = false;
                say(true);
            } else {
                this->require(this->now() - stopped_at_, ns(timing_.free), "bus-free", "the bus was not free for long enough between stop and start");
                state_ = Receive;
                first_ = true;
                count_ = 0;
                moving_ = true;
                say(true);
            }
        }
        if (scl != scl_) {
            if (moving_)
                this->require(this->now() - edge_, ns(scl ? timing_.low : timing_.high), "clock", "SCL is faster than the chip allows");
            edge_ = this->now();
            scl ? rise(sda) : fall();
        }
        scl_ = scl, sda_ = sda;
    }

  private:
    enum State { Idle, Receive, Acknowledge, Send, Listen };

    void rise(bool sda) {
        if (state_ == Receive) {
            if (this->now() - this->changed_at(sda_pin_) < ns(timing_.setup))
                this->sample(sda_pin_, 1, ns(timing_.setup), "data-setup", "SDA was not stable before SCL went high");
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
                bool good;
                if (first_) {
                    reading_ = shift_ & 1;
                    good = addressed(shift_ >> 1, reading_);
                    first_ = false;
                } else {
                    good = received(shift_);
                }
                state_ = good ? Acknowledge : Idle;
                say(!good);
            }
            break;
        case Acknowledge:
            count_ = 0;
            state_ = reading_ ? Send : Receive;
            if (reading_) {
                shift_ = to_send();
                say(shift_ >> 7);
            } else {
                say(true);
            }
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
            if (more_) {
                shift_ = to_send();
                say(shift_ >> 7);
            }
            break;
        case Idle:
            break;
        }
    }
    void say(bool high) {
        const Time t = timing_.valid.at(this->corner());
        if (!high)
            this->drive(sda_pin_, Level::Low, t);
        else if (pulled_)
            this->drive(sda_pin_, Level::High, t, Strength::Weak);
        else
            this->drive(sda_pin_, Level::Z, t);
    }

    int scl_pin_, sda_pin_;
    I2cTiming timing_;
    State state_ = Idle;
    std::uint8_t shift_ = 0;
    int count_ = 0;
    Time edge_ = 0, stopped_at_ = -kSec;
    bool pulled_ = false, scl_ = true, sda_ = true, first_ = false, reading_ = false, more_ = false, moving_ = false;
};

} // namespace theseus
