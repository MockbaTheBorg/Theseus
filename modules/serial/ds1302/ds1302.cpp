// DS1302 trickle-charge timekeeping chip: a clock and calendar with 31 bytes of RAM behind a three-wire
// interface. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the Maxim datasheet. A transfer begins when CE rises. The command byte comes first, least significant
// bit first, sampled at rising edges of SCLK: bit 7 must be 1, bit 6 chooses RAM or clock, bits 5 to 1 the
// address (31 for a burst) and bit 0 a read. A write takes its data bits at the next rising edges. A read
// puts its first bit out at the falling edge after the command, and one more at each falling edge; a single
// byte is sent again and again, a burst goes on to the next register. CE low ends the transfer and lets go
// of I/O.
//
// The 32 768 Hz crystal is not simulated: the clock counts the time of the simulation. CH, bit 7 of the
// seconds, stops it. WP, bit 7 of the control register, blocks every write but its own. The trickle charger
// only keeps the byte that the program wrote. The RAM is kept in the image when the simulation stops; the
// time comes from the parameter at each start.
#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <string>

#include "theseus/image.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { VCC2, X1, X2, GND, CE, IO, SCLK, VCC1 };
const char *const kPins[] = {"VCC2", "X1", "X2", "GND", "CE", "I/O", "SCLK", "VCC1"};

class Ds1302 : public Module {
  public:
    explicit Ds1302(const Params &p) {
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, ram_);
        set_clock(p.str("time", "now"));
    }

    void start() override {
        origin_ = now();
        sensitive(CE);
        sensitive(SCLK);
        drive(IO, Level::Z, 0);
    }

    void on_change() override {
        if (changed(CE)) {
            if (!bit(CE)) {
                phase_ = Phase::Idle;
                drive(IO, Level::Z, Delay{20, 40, 70}.at(corner())); // tCCZ; below the maximum: estimates
                return;
            }
            if (in(CE) == Level::High) {
                phase_ = Phase::Command;
                count_ = 0;
                shift_ = 0;
                began_ = now();
            }
        }
        if (phase_ == Phase::Idle || !changed(SCLK))
            return;
        if (bit(SCLK)) {
            if (now() - began_ < kUs)
                warn("ce-setup", "SCLK rose less than 1 µs after CE", now() - began_, kUs);
            if (phase_ == Phase::Command || phase_ == Phase::Write)
                take(sample(IO, 1, ns(50), "data-setup", "I/O changed less than 50 ns before SCLK rose") & 1);
        } else if (phase_ == Phase::Read) {
            if (count_ == 8) {
                count_ = 0;
                if (burst_)
                    address_ = (address_ + 1) % (ram_mode_ ? 31 : 8);
                shift_ = load();
            }
            drive(IO, (shift_ >> count_++ & 1) != 0, Delay{60, 120, 200}.at(corner())); // tCDD
        }
    }

    std::vector<MemoryView> memories() override { return {{"RAM", ram_, true, true}}; }

  private:
    enum class Phase { Idle, Command, Write, Read, Ignore };

    void take(bool b) {
        shift_ |= static_cast<std::uint8_t>(b) << count_++;
        if (count_ < 8)
            return;
        const std::uint8_t byte = shift_;
        count_ = 0;
        shift_ = 0;
        if (phase_ == Phase::Write) {
            store(byte);
            if (burst_)
                address_ = (address_ + 1) % (ram_mode_ ? 31 : 8);
            return;
        }
        if (!(byte & 0x80)) {
            phase_ = Phase::Ignore;
            return;
        }
        ram_mode_ = byte & 0x40;
        address_ = byte >> 1 & 31;
        burst_ = address_ == 31;
        if (burst_)
            address_ = 0;
        if (byte & 1) {
            phase_ = Phase::Read;
            snapshot();
            shift_ = load();
            count_ = 0;
        } else {
            phase_ = Phase::Write;
        }
    }

    // ---- registers
    static std::uint8_t bcd(int v) { return static_cast<std::uint8_t>(v / 10 << 4 | v % 10); }
    static int binary(std::uint8_t v) { return (v >> 4) * 10 + (v & 15); }

    std::int64_t current() const { return halted_ ? seconds_ : seconds_ + (now() - origin_) / kSec; }

    // The clock registers, copied at the start of a read so that a burst sees one moment.
    void snapshot() {
        using namespace std::chrono;
        const std::int64_t t = current();
        const sys_days days = floor<std::chrono::days>(sys_seconds{seconds{t}});
        const year_month_day date{days};
        const int rest = static_cast<int>(t - duration_cast<seconds>(days.time_since_epoch()).count());
        const int h = rest / 3600;
        const auto elapsed = (days.time_since_epoch().count() - day_of_weekday_);
        regs_[0] = static_cast<std::uint8_t>(bcd(rest % 60) | (halted_ ? 0x80 : 0));
        regs_[1] = bcd(rest / 60 % 60);
        regs_[2] = twelve_ ? static_cast<std::uint8_t>(0x80 | (h >= 12) << 5 | bcd((h + 11) % 12 + 1)) : bcd(h);
        regs_[3] = bcd(static_cast<int>(unsigned(date.day())));
        regs_[4] = bcd(static_cast<int>(unsigned(date.month())));
        regs_[5] = static_cast<std::uint8_t>((weekday_ - 1 + elapsed % 7 + 7) % 7 + 1);
        regs_[6] = bcd(int(date.year()) % 100);
        regs_[7] = control_;
    }

    std::uint8_t load() const {
        if (ram_mode_)
            return address_ < 31 ? ram_[address_] : 0;
        if (address_ < 8)
            return regs_[address_];
        return address_ == 8 ? trickle_ : 0;
    }

    void store(std::uint8_t v) {
        if (control_ & 0x80 && !(!ram_mode_ && address_ == 7))
            return; // write protected
        if (ram_mode_) {
            if (address_ < 31)
                ram_[address_] = v;
            return;
        }
        if (address_ == 7) {
            control_ = v & 0x80;
            return;
        }
        if (address_ == 8) {
            trickle_ = v;
            return;
        }
        if (address_ > 7)
            return;
        snapshot();
        regs_[address_] = v;
        set_from_registers(address_ == 0);
    }

    // Takes over what the program wrote.
    void set_from_registers(bool seconds_written) {
        using namespace std::chrono;
        const std::uint8_t hr = regs_[2];
        int h = 0;
        twelve_ = hr & 0x80;
        if (twelve_)
            h = binary(hr & 0x1f) % 12 + (hr & 0x20 ? 12 : 0);
        else
            h = binary(hr & 0x3f);
        const year_month_day date{year{2000 + binary(regs_[6])}, month{unsigned(binary(regs_[4] & 0x1f))},
                                  day{unsigned(binary(regs_[3] & 0x3f))}};
        const int m = binary(regs_[1] & 0x7f), s = binary(regs_[0] & 0x7f);
        if (!date.ok() || h > 23 || m > 59 || s > 59) {
            warn("time", "the program wrote a time that does not exist; the clock keeps the old one");
            return;
        }
        const Time fraction = halted_ ? 0 : (now() - origin_) % kSec;
        const sys_days days{date};
        seconds_ = duration_cast<seconds>(days.time_since_epoch()).count() + h * 3600 + m * 60 + s;
        day_of_weekday_ = days.time_since_epoch().count();
        weekday_ = std::clamp(regs_[5] & 7, 1, 7);
        halted_ = regs_[0] & 0x80;
        origin_ = now() - (seconds_written ? 0 : fraction);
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
        if (!date.ok() || y < 2000 || y > 2099 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59)
            throw std::runtime_error("there is no time '" + text + "' from 2000 to 2099");
        const sys_days days{date};
        seconds_ = duration_cast<seconds>(days.time_since_epoch()).count() + h * 3600 + mi * 60 + s;
        day_of_weekday_ = days.time_since_epoch().count();
        weekday_ = static_cast<int>(weekday{days}.c_encoding()) + 1; // Sunday is 1
    }

    std::array<std::uint8_t, 31> ram_{};
    std::array<std::uint8_t, 8> regs_{};
    std::uint8_t control_ = 0, trickle_ = 0x5c;
    std::int64_t seconds_ = 0;        // the time at origin_
    std::int64_t day_of_weekday_ = 0; // the day whose weekday is weekday_
    int weekday_ = 1;
    bool halted_ = false, twelve_ = false;
    Time origin_ = 0, began_ = 0;
    Phase phase_ = Phase::Idle;
    std::uint8_t shift_ = 0, address_ = 0;
    int count_ = 0;
    bool ram_mode_ = false, burst_ = false;
};

} // namespace

THESEUS_MODULE("ds1302", Ds1302, kPins)
