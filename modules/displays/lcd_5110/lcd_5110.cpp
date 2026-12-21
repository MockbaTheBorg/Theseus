// LCD of 84 x 48 dots from the Nokia 5110, with its PCD8544 controller. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: Philips PCD8544 datasheet, 1999 Apr 12. The pins are those of the usual small board.
#include <array>

#include "../lcd.h"

using namespace theseus;

namespace {

enum { RST, CE, DC, DIN, CLK, VCC, GND, BL };
const char *const kPins[] = {"RST", "CE", "D/C", "DIN", "CLK", "VCC", "GND", "BL"};

class Lcd5110 : public Module {
  public:
    explicit Lcd5110(const Params &) {}

    void start() override {
        for (std::uint8_t &b : ram_)
            b = static_cast<std::uint8_t>(random());
        sensitive(RST, 5, Edge::Both);
        if (!bit(RST))
            reset();
    }

    void on_change() override {
        if (changed(DIN))
            data_ = now();
        if (changed(RST) && !bit(RST))
            reset();
        if (!bit(RST))
            return;
        if (changed(CE))
            count_ = 0;
        if (!changed(CLK) || !bit(CLK) || bit(CE))
            return;
        require(now() - rose_, ns(250), "clock-cycle", "the clock is faster than 4 MHz");
        require(now() - data_, ns(100), "data-setup", "DIN changed less than 100 ns before CLK rises");
        rose_ = now();
        if (!ready_) {
            warn("no-reset", "the controller needs a low level at RST after its supply came on");
            ready_ = true;
        }
        shift_ = static_cast<std::uint8_t>(shift_ << 1 | bit(DIN));
        if (++count_ < 8)
            return;
        count_ = 0;
        bit(DC) ? write(shift_) : command(shift_);
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t>) override {
        if (channel != "look")
            return;
        const Glass glass{48, bias_, 1.06, 0.17};
        const double volts = down_ || !voltage_ ? 0 : 3.06 + 0.06 * voltage_; // a pump inside makes it
        const std::uint8_t dark = glass.darkness(volts, true), pale = glass.darkness(volts, false);
        auto f = frame(84, 48, 0, 0, backlight(voltage(BL) - voltage(GND), 2.8, 22));
        for (int y = 0; y < 48; y++)
            for (int x = 0; x < 84; x++) {
                const bool set = ram_[static_cast<std::size_t>((y >> 3) * 84 + x)] >> (y & 7) & 1;
                const bool on = mode_ == 0 ? false : mode_ == 1 ? true : set != (mode_ == 5);
                f[static_cast<std::size_t>(6 + y * 84 + x)] = on ? dark : pale;
            }
        emit("frame", f);
    }

    std::vector<MemoryView> memories() override { return {{"RAM", ram_}}; }

  private:
    void reset() {
        ready_ = true;
        down_ = true, vertical_ = extended_ = false;
        mode_ = x_ = y_ = count_ = voltage_ = 0;
        bias_ = 11;
    }
    void write(std::uint8_t v) {
        ram_[static_cast<std::size_t>(y_ * 84 + x_)] = v;
        if (vertical_) {
            if (++y_ == 6)
                y_ = 0, x_ = (x_ + 1) % 84;
        } else if (++x_ == 84) {
            x_ = 0, y_ = (y_ + 1) % 6;
        }
    }
    void command(std::uint8_t v) {
        if ((v & 0xf8) == 0x20) {
            down_ = v & 4, vertical_ = v & 2, extended_ = v & 1;
        } else if (extended_) {
            if (v & 0x80)
                voltage_ = v & 0x7f;
            else if ((v & 0xf8) == 0x10)
                bias_ = 11 - (v & 7);
        } else if (v & 0x80) {
            if ((v & 0x7f) < 84)
                x_ = v & 0x7f;
        } else if ((v & 0xf8) == 0x40) {
            if ((v & 7) < 6)
                y_ = v & 7;
        } else if ((v & 0xf8) == 8) {
            mode_ = v & 5; // D and E: 0 blank, 1 all dots, 4 normal, 5 inverse
        }
    }

    std::array<std::uint8_t, 504> ram_{};
    bool down_ = true, vertical_ = false, extended_ = false, ready_ = false;
    int mode_ = 0, x_ = 0, y_ = 0, count_ = 0, voltage_ = 0;
    double bias_ = 11;
    std::uint8_t shift_ = 0;
    Time rose_ = -kSec, data_ = -kSec;
};

} // namespace

THESEUS_MODULE("lcd-5110", Lcd5110, kPins)
