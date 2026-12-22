// Clock modules for PC/AT computers, with battery and crystal inside. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Registers, timing and the order of events from the Dallas DS12C887 datasheet; the DS1287 and its ancestor
// MC146818 differ in the amount of memory.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

class RtcModule : public Module {
  public:
    // `century` is the address of the century byte, or 0.
    RtcModule(const Params &p, const char *const *names, int count, int address_bits, int century)
        : mem_(std::size_t(1) << address_bits), battery_(sizeof(Battery)), century_(century) {
        auto pin = [&](std::string_view wanted) {
            for (int i = 0; i < count; i++)
                if (wanted == names[i])
                    return i;
            return -1;
        };
        ad_ = pin("AD0"), mot_ = pin("MOT"), cs_ = pin("CS"), as_ = pin("AS"), rw_ = pin("R/W"), ds_ = pin("DS");
        reset_ = pin("RESET"), irq_ = pin("IRQ"), sqw_ = pin("SQW");
        mem_[kA] = 0x26; // a chip that has been in use: it runs, in BCD and 24 hours
        mem_[kB] = 0x0a;
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_);
        set_clock(p.str("time", "now"));
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (int pin : {cs_, as_, rw_, ds_, reset_})
            sensitive(pin);
        if (Battery b = battery(); b.valid && running()) { // the clock went on while the supply was off
            seconds_ = b.seconds;
            weekday_ = b.weekday;
            for (Time t = b.next_update; t <= now(); t += kSec)
                advance(), b.next_update = t + kSec;
            origin_ = b.next_update - kSec;
            put_time();
        } else {
            origin_ = now();
        }
        mem_[kB] |= 0x08; // SQWE is set at power-up
        flags_ = 0;
        drive(sqw_, false, 0);
        restart();
    }

    void on_change() override {
        if (changed(reset_) && !bit(reset_)) {
            mem_[kB] &= 0x87;
            flags_ = 0;
            update_outputs();
            drive_wave();
        }
        motorola_ = bit(mot_, false); // the pin has a resistor to ground inside
        if (in(as_) == Level::High) {
            latching_ = true;
        } else if (latching_ && !bit(as_)) {
            latching_ = false;
            address_ = static_cast<std::uint32_t>(
                           sample(ad_, 8, ns(30), "address-setup", "the address was not stable before AS fell")) &
                       (static_cast<std::uint32_t>(mem_.size()) - 1);
        }
        const bool on = !bit(cs_) && bit(reset_);
        const bool read = on && (motorola_ ? bit(ds_) && bit(rw_) : !bit(ds_));
        const bool write = on && !read && (motorola_ ? bit(ds_) && !bit(rw_) : !bit(rw_));
        if (write && !writing_)
            began_ = now();
        if (!write && writing_) {
            require(now() - began_, ns(125), "write-pulse", "write pulse is too short");
            store(static_cast<std::uint8_t>(
                sample(ad_, 8, ns(100), "write-setup", "data was not stable before the end of the write")));
        }
        writing_ = write;
        if (read && !reading_) {
            const std::uint8_t v = fetch();
            drive_bus(ad_, 8, v, 0, false);
            drive_bus(ad_, 8, v, ns(120 * k_));
        } else if (!read && reading_) {
            fill_bus(ad_, 8, Level::Z, ns(80 * k_));
            if (address_ == kC) { // reading the flags clears them
                flags_ = 0;
                update_outputs();
                plan_wave();
            }
        }
        reading_ = read;
    }

    void on_event(std::uint32_t tag) override {
        if (tag >> 1 != (serial_ & 0x7fffffff))
            return;
        if (tag & 1) {
            waiting_ = false;
            if (wave())
                flags_ |= 0x40;
            drive_wave();
            plan_wave();
        } else {
            origin_ = now();
            update();
            schedule(kSec, (serial_ & 0x7fffffff) << 1);
        }
        update_outputs();
    }

    std::vector<MemoryView> memories() override {
        return {{"CLOCK", mem_, true, true}, {"BATTERY", battery_, false, true}};
    }

  private:
    enum { kA = 10, kB, kC, kD };
    // What the chip has to know when its supply returns.
    struct Battery {
        std::int64_t seconds = 0; // local time, from 1970
        std::int64_t next_update = 0;
        std::int32_t weekday = 0;
        std::int32_t valid = 0;
    };
    Battery battery() const {
        Battery b;
        std::copy_n(battery_.begin(), sizeof b, reinterpret_cast<std::uint8_t *>(&b));
        return b;
    }
    void keep() {
        const Battery b{seconds_, origin_ + kSec, weekday_, 1};
        std::copy_n(reinterpret_cast<const std::uint8_t *>(&b), sizeof b, battery_.begin());
    }

    void set_clock(const std::string &text) {
        using namespace std::chrono;
        int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
        if (text == "now") {
            const std::time_t t = std::time(nullptr);
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &t);
#else
            localtime_r(&t, &local);
#endif
            y = local.tm_year + 1900, mo = local.tm_mon + 1, d = local.tm_mday;
            h = local.tm_hour, mi = local.tm_min, s = std::min(local.tm_sec, 59);
        } else if (std::sscanf(text.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 3) {
            throw std::runtime_error("the time has to be 'now' or like '2026-12-31 23:59:00'");
        }
        const year_month_day date{year{y}, month{unsigned(mo)}, day{unsigned(d)}};
        if (!date.ok() || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59)
            throw std::runtime_error("there is no time '" + text + "'");
        const sys_days days{date};
        seconds_ = duration_cast<seconds>(days.time_since_epoch()).count() + h * 3600 + mi * 60 + s;
        weekday_ = static_cast<int>(weekday{days}.c_encoding()) + 1;
        put_time();
    }

    // ---- the time in the format of register B
    std::uint8_t coded(int v) const { return static_cast<std::uint8_t>(mem_[kB] & 4 ? v : v / 10 << 4 | v % 10); }
    int decoded(std::uint8_t v) const { return mem_[kB] & 4 ? v : (v >> 4) * 10 + (v & 15); }
    void put_time() {
        using namespace std::chrono;
        const sys_days days = floor<std::chrono::days>(sys_seconds{seconds{seconds_}});
        const year_month_day date{days};
        const int rest = static_cast<int>(seconds_ - duration_cast<seconds>(days.time_since_epoch()).count());
        const int h = rest / 3600;
        mem_[0] = coded(rest % 60);
        mem_[2] = coded(rest / 60 % 60);
        mem_[4] = mem_[kB] & 2 ? coded(h) : static_cast<std::uint8_t>(coded((h + 11) % 12 + 1) | (h >= 12) << 7);
        mem_[6] = static_cast<std::uint8_t>(weekday_);
        mem_[7] = coded(static_cast<int>(unsigned(date.day())));
        mem_[8] = coded(static_cast<int>(unsigned(date.month())));
        mem_[9] = coded(int(date.year()) % 100);
        if (century_) {
            const int c = int(date.year()) / 100;
            mem_[century_] = static_cast<std::uint8_t>(c / 10 << 4 | c % 10);
        }
        written_ = false;
    }
    // Takes over what the program wrote.
    void take_time() {
        using namespace std::chrono;
        int h = decoded(mem_[4] & 0x7f), c = 20;
        if (!(mem_[kB] & 2))
            h = h % 12 + (mem_[4] & 0x80 ? 12 : 0);
        if (century_)
            c = (mem_[century_] >> 4) * 10 + (mem_[century_] & 15);
        const year_month_day date{year{c * 100 + decoded(mem_[9])}, month{unsigned(decoded(mem_[8]))},
                                  day{unsigned(decoded(mem_[7]))}};
        const int s = decoded(mem_[0] & 0x7f), m = decoded(mem_[2]);
        written_ = false;
        if (!date.ok() || h > 23 || m > 59 || s > 59) {
            warn("time", "the program wrote a time that does not exist; the clock keeps the old one");
            return;
        }
        seconds_ = duration_cast<seconds>(sys_days{date}.time_since_epoch()).count() + h * 3600 + m * 60 + s;
        weekday_ = (mem_[6] + 6) % 7 + 1;
    }
    void advance() {
        using namespace std::chrono;
        seconds_++;
        if (seconds_ % 86400 == 0)
            weekday_ = weekday_ % 7 + 1;
        const std::int64_t of_day = seconds_ % 86400;
        if (!(mem_[kB] & 1) || of_day != 7200)
            return;
        const year_month_day date{floor<days>(sys_seconds{seconds{seconds_}})};
        const unsigned d = unsigned(date.day()), m = unsigned(date.month());
        if (weekday_ == 1 && m == 4 && d <= 7)
            seconds_ += 3600;
        if (weekday_ == 1 && m == 10 && d > 24 && !set_back_) {
            seconds_ -= 3600;
            set_back_ = true;
        } else {
            set_back_ = false;
        }
    }

    // ---- the divider chain: origin_ is when the last second began
    bool running() const { return (mem_[kA] >> 4 & 7) == 2; }
    void restart() {
        serial_++;
        waiting_ = false;
        if (running())
            schedule(origin_ + kSec - now(), (serial_ & 0x7fffffff) << 1);
        keep();
        drive_wave();
        plan_wave();
    }
    void update() {
        const bool frozen = mem_[kB] & 0x80;
        if (written_ && !frozen)
            take_time();
        if (!written_)
            advance();
        keep();
        if (frozen)
            return;
        put_time();
        flags_ |= 0x10;
        auto matches = [&](int alarm, int time) { return mem_[alarm] >= 0xc0 || mem_[alarm] == mem_[time]; };
        if (matches(1, 0) && matches(3, 2) && matches(5, 4))
            flags_ |= 0x20;
    }
    // Half a cycle of the chosen tap.
    Time half() const {
        const int rate = mem_[kA] & 15;
        return rate ? kSec / (131072 >> (rate < 3 ? rate + 7 : rate)) : 0;
    }
    bool wave() const { return half() && running() && ((now() - origin_) / half() & 1); }
    void drive_wave() { drive(sqw_, wave() && (mem_[kB] & 8), 0); }
    void plan_wave() { // nothing to do while neither the pin nor the flag can change
        const Time h = half();
        if (waiting_ || !h || !running() || (!(mem_[kB] & 8) && (flags_ & 0x40)))
            return;
        waiting_ = true;
        schedule(h - (now() - origin_) % h, (serial_ & 0x7fffffff) << 1 | 1);
    }

    void update_outputs() {
        const bool request = flags_ & mem_[kB] & 0x70;
        if (request != requesting_)
            drive(irq_, request ? Level::Low : Level::Z, request ? 0 : ns(2000 * k_));
        requesting_ = request;
    }

    // ---- registers
    std::uint8_t fetch() const {
        if (address_ == kA) {
            const bool soon = running() && !(mem_[kB] & 0x80) && origin_ + kSec - now() <= 244 * kUs;
            return static_cast<std::uint8_t>(mem_[kA] | soon << 7);
        }
        if (address_ == kC)
            return static_cast<std::uint8_t>(flags_ | requesting_ << 7);
        return address_ == kD ? 0x80 : mem_[address_];
    }
    void store(std::uint8_t v) {
        if (address_ == kC || address_ == kD)
            return;
        if (address_ == kA) {
            const bool ran = running();
            mem_[kA] = v & 0x7f;
            if (running() && !ran)
                origin_ = now() - kSec / 2; // the next second begins after half of one
            restart();
            return;
        }
        if (address_ == kB) {
            if (v & 0x80)
                v &= 0xef;
            const bool format = (mem_[kB] ^ v) & 6;
            mem_[kB] = v;
            if (format)
                written_ = true; // the bytes now mean something else
            update_outputs();
            drive_wave();
            plan_wave();
            return;
        }
        mem_[address_] = v;
        if (address_ == 0 || address_ == 2 || address_ == 4 || (address_ >= 6 && address_ <= 9) ||
            (century_ && address_ == static_cast<std::uint32_t>(century_)))
            written_ = true;
    }

    std::vector<std::uint8_t> mem_, battery_;
    int century_;
    int ad_, mot_, cs_, as_, rw_, ds_, reset_, irq_, sqw_;
    double k_ = 1;
    std::int64_t seconds_ = 0;
    int weekday_ = 1;
    std::uint32_t address_ = 0, serial_ = 0;
    std::uint8_t flags_ = 0;
    Time origin_ = 0, began_ = 0;
    bool motorola_ = false, latching_ = false, reading_ = false, writing_ = false, written_ = false, set_back_ = false, waiting_ = false,
         requesting_ = false;
};

} // namespace theseus
