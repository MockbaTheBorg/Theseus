// The HD44780 controller of character LCDs, without its pins: the module with 16 pins and the one behind an I2C
// backpack both use it. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: Hitachi HD44780U datasheet, ADE-207-272(Z) rev 0.0.
// A write is taken at the falling edge of E. The controller is busy afterwards; what comes in that time is lost.
#pragma once

#include <array>
#include <cstdlib>
#include <string>
#include <utility>

#include "lcd.h"
#include "lcd_font.h"

namespace theseus {

class Hd44780 : public Module {
  public:
    explicit Hd44780(const Params &p) {
        const std::string size = p.str("size", "16x2");
        columns_ = std::atoi(size.c_str());
        rows_ = std::atoi(size.c_str() + size.find('x') + 1);
    }

    std::vector<MemoryView> memories() override { return {{"DDRAM", ddram_}, {"CGRAM", cgram_}}; }

  protected:
    struct Signals {
        bool rs, rw, e;
        std::uint8_t data;  // D0 to D7
        bool e_open;        // an open E is no pulse: controllers start with open pins
    };

    // Drives D0 to D7 (or D4 to D7) with `value`, after `delay`; `bits` is 8 or 4. A negative bits lets them go.
    virtual void put(int value, int bits, Time delay) = 0;

    void start_controller() {
        access_ = Delay{60, 100, 160}.at(corner());
        command_ = Delay{28500, 37000, 52600}.at(corner()); // the clock is between 190 and 350 kHz, 270 kHz typical
        clear_ = Delay{1.17e6, 1.52e6, 2.16e6}.at(corner());
        // Its reset at power-up: cleared, 8 bits, one line, display off, counting up. That takes 10 ms.
        ddram_.fill(0x20);
        for (std::uint8_t &b : cgram_)
            b = static_cast<std::uint8_t>(random()) & 0x1f;
        busy_until_ = 10 * kMs;
        put(0, -1, 0);
    }

    // Some of the inputs changed now.
    void inputs(const Signals &s, bool address_changed, bool data_changed) {
        rs_ = s.rs, rw_ = s.rw;
        if (address_changed)
            addressed_ = now();
        if (data_changed && !driving_)
            data_ = now();
        const bool was = std::exchange(enabled_, s.e && !s.e_open);
        if (enabled_ == was) {
            if (enabled_ && address_changed)
                outputs();
            return;
        }
        if (enabled_) {
            require(now() - addressed_, ns(40), "address-setup", "RS or R/W changed less than 40 ns before E rises");
            require(now() - rose_, ns(500), "enable-cycle", "E comes again in less than 500 ns");
            rose_ = now();
            outputs();
            return;
        }
        require(now() - rose_, ns(230), "enable-width", "E is high for less than 230 ns");
        if (rw_) {
            outputs();
            if (four_ && !half_) {
                half_ = true;
                return;
            }
            half_ = false;
            if (rs_) { // after a read of data the address moves
                step(up_);
                busy_until_ = now() + command_;
            }
            return;
        }
        require(now() - data_, ns(80), "data-setup", "data changed less than 80 ns before E falls");
        const std::uint8_t v = s.data;
        if (four_) {
            if (!half_) {
                high_ = v & 0xf0;
                half_ = true;
                first_at_ = now();
                return;
            }
            half_ = false;
            take(high_ | v >> 4, first_at_);
        } else {
            take(v, now());
        }
    }

  private:
    void outputs() {
        driving_ = enabled_ && rw_;
        if (!driving_) {
            put(0, -1, ns(20));
            return;
        }
        if (!half_ || !four_) // both halves belong to one moment
            read_ = rs_ ? (character_ ? cgram_[address_ & 63] : ddram_[place(address_)])
                            : static_cast<std::uint8_t>((now() < busy_until_ ? 0x80 : 0) | (address_ & 0x7f));
        if (four_)
            put((half_ ? read_ : read_ >> 4) & 15, 4, access_);
        else
            put(read_, 8, access_);
    }

    void take(std::uint8_t v, Time at) {
        if (at < busy_until_) {
            warn("busy", "a write while the controller is still busy with the one before. It is lost", busy_until_ - at, 0);
            return;
        }
        busy_until_ = now() + command_;
        if (rs_) {
            if (character_)
                cgram_[address_ & 63] = v;
            else
                ddram_[place(address_)] = v;
            step(up_);
            if (shifts_ && !character_)
                shift_ += up_ ? 1 : -1;
        } else if (v & 0x80) {
            address_ = v & 0x7f, character_ = false;
        } else if (v & 0x40) {
            address_ = v & 0x3f, character_ = true;
        } else if (v & 0x20) {
            four_ = !(v & 0x10);
            half_ = false;
            two_ = v & 8;
        } else if (v & 0x10) {
            if (v & 8)
                shift_ += v & 4 ? -1 : 1;
            else
                step(v & 4);
        } else if (v & 8) {
            on_ = v & 4, cursor_ = v & 2, blink_ = v & 1;
        } else if (v & 4) {
            up_ = v & 2, shifts_ = v & 1;
        } else if (v) {
            if (v == 1)
                ddram_.fill(0x20), up_ = true;
            address_ = 0, shift_ = 0, character_ = false;
            busy_until_ = now() + clear_;
        }
    }

    // Two lines have 40 characters each, at 00 and 40; one line has 80.
    int place(int a) const { return two_ ? (a & 0x40 ? 40 : 0) + (a & 0x3f) % 40 : a % 80; }
    void step(bool up) {
        if (character_) {
            address_ = (address_ + (up ? 1 : 63)) & 63;
        } else {
            const int at = (place(address_) + (up ? 1 : 79)) % 80;
            address_ = two_ && at >= 40 ? at - 40 + 0x40 : at;
        }
    }

  protected:
    // What the glass shows with `volts` between VDD and VO, and the backlight at `light`.
    void show(bool as_text, double volts, std::uint8_t light) {
        // The resistors for the bias are part of the module, but the duty follows the number of lines. That is why
        // a display that nobody has set up shows dark boxes in its first row.
        const Glass glass{two_ ? 16.0 : 8.0, 5, 1.18, 0.25};
        const std::uint8_t dark = glass.darkness(volts, true), pale = glass.darkness(volts, false);
        auto f = frame(5 * columns_, 8 * rows_, 5, 8, light);
        std::string text;
        const bool phase = now() / (409600 * kUs) & 1;
        for (int r = 0; r < rows_; r++) {
            for (int c = 0; c < columns_; c++) {
                // Displays with one row are often two halves, and four rows are two long ones.
                int line = r & 1, at = c + (r >> 1) * columns_;
                if (rows_ == 1 && c >= 8)
                    line = 1, at = c - 8;
                const bool driven = two_ || line == 0;
                const int size = two_ ? 40 : 80;
                const int cell = ((at + shift_) % size + size) % size + (line ? 40 : 0);
                const std::uint8_t code = driven && on_ ? ddram_[cell % 80] : 0x20;
                const bool here = driven && on_ && !character_ && cell == place(address_);
                for (int y = 0; y < 8; y++) {
                    int dots = code < 16 ? cgram_[(code & 7) * 8 + y] : kLcdFont[code][y];
                    if (here && ((cursor_ && y == 7) || (blink_ && phase)))
                        dots = 31;
                    for (int x = 0; x < 5; x++)
                        f[static_cast<std::size_t>(6 + (r * 8 + y) * 5 * columns_ + c * 5 + x)] = !driven ? 0 : dots >> (4 - x) & 1 ? dark : pale;
                }
                text += dark < 80 || pale > 180 ? ' ' : code < 16 ? '*' : code < 0x7e && code != 0x5c ? static_cast<char>(code) : '?';
            }
            text += '\n';
        }
        if (as_text)
            emit("text", std::span(reinterpret_cast<const std::uint8_t *>(text.data()), text.size()));
        else
            emit("frame", f);
    }

  private:
    int columns_ = 16, rows_ = 2;
    std::array<std::uint8_t, 80> ddram_{};
    std::array<std::uint8_t, 64> cgram_{};
    int address_ = 0, shift_ = 0;
    bool character_ = false, four_ = false, half_ = false, two_ = false, up_ = true, shifts_ = false;
    bool on_ = false, cursor_ = false, blink_ = false, driving_ = false, enabled_ = false, rs_ = false, rw_ = false;
    std::uint8_t high_ = 0, read_ = 0;
    Time access_ = 0, command_ = 0, clear_ = 0, busy_until_ = 0, rose_ = -kSec, addressed_ = -kSec, data_ = -kSec, first_at_ = 0;
};

} // namespace theseus
