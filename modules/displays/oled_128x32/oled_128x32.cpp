// OLED module of 128 x 32 dots with the SSD1306 controller on the I2C bus. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: Solomon Systech SSD1306 datasheet rev. 1.1. The module has its own regulator and the reset circuit; the
// charge pump of the controller makes the voltage for the dots, so nothing lights until a program switches it on.
#include <array>
#include <cstdlib>
#include <string>

#include "../../serial/i2c_target.h"
#include "../lcd.h"

using namespace theseus;

namespace {

enum { GND, VCC, SCL, SDA };
const char *const kPins[] = {"GND", "VCC", "SCL", "SDA"};
constexpr int kWide = 128, kHigh = 32;

class Oled : public I2cTarget<> {
  public:
    explicit Oled(const Params &p) : I2cTarget(SCL, SDA, kFastMode) {
        address_ = static_cast<int>(std::strtol(p.str("address", "0x3C").c_str(), nullptr, 0));
        pulled_ = p.flag("pullups", true);
    }

    void start() override {
        for (std::uint8_t &b : ram_)
            b = static_cast<std::uint8_t>(random());
        start_bus(pulled_);
    }
    void on_change() override { bus_changed(); }
    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel == "look")
            show(!b.empty());
    }
    std::vector<MemoryView> memories() override { return {{"GDDRAM", ram_}}; }

  private:
    bool addressed(std::uint8_t a, bool) override {
        control_ = true;
        return a == address_;
    }
    std::uint8_t to_send() override { return on_ ? 0 : 0x40; } // the status: bit 6 says the display is off

    bool received(std::uint8_t v) override {
        if (control_) { // Co and D/C
            control_ = false;
            once_ = v & 0x80;
            data_ = v & 0x40;
            return true;
        }
        if (data_)
            store(v);
        else
            command(v);
        control_ = once_;
        return true;
    }

    void store(std::uint8_t v) {
        ram_[page_ * kWide + column_] = v;
        if (mode_ == 2) { // pages: the column goes round within the page
            column_ = (column_ + 1) & 127;
            return;
        }
        if (mode_ == 0) {
            if (column_ < end_column_) {
                column_++;
            } else {
                column_ = first_column_;
                page_ = page_ < end_page_ ? page_ + 1 : first_page_;
            }
        } else {
            if (page_ < end_page_) {
                page_++;
            } else {
                page_ = first_page_;
                column_ = column_ < end_column_ ? column_ + 1 : first_column_;
            }
        }
    }

    void command(std::uint8_t v) {
        if (wanted_) { // the bytes that follow a command
            arguments_[got_++] = v;
            if (got_ < wanted_)
                return;
            wanted_ = 0;
            finish();
            return;
        }
        last_ = v;
        got_ = 0;
        static const std::array<std::pair<std::uint8_t, int>, 13> kMore = {{{0x81, 1}, {0x20, 1}, {0x21, 2}, {0x22, 2}, {0xa8, 1},
                                                                           {0xd3, 1}, {0xda, 1}, {0xd5, 1}, {0xd9, 1}, {0xdb, 1},
                                                                           {0x8d, 1}, {0xa3, 2}, {0x26, 6}}};
        for (const auto &[c, n] : kMore)
            if (v == c)
                wanted_ = n;
        if (v == 0x27)
            wanted_ = 6;
        if (v == 0x29 || v == 0x2a)
            wanted_ = 5;
        if (wanted_)
            return;
        if (v < 0x10) {
            column_ = (column_ & 0xf0) | v;
        } else if (v < 0x20) {
            column_ = (column_ & 0x0f) | (v & 7) << 4;
        } else if (v == 0x2e) {
            scrolling_ = false;
        } else if (v == 0x2f) {
            scrolling_ = true;
            warn("scroll", "scrolling is not simulated: the picture stands still");
        } else if (v >= 0x40 && v < 0x80) {
            start_line_ = v & 63;
        } else if (v == 0xa0 || v == 0xa1) {
            mirror_ = v & 1;
        } else if (v == 0xa4 || v == 0xa5) {
            all_on_ = v & 1;
        } else if (v == 0xa6 || v == 0xa7) {
            inverse_ = v & 1;
        } else if (v == 0xae || v == 0xaf) {
            on_ = v & 1;
        } else if (v >= 0xb0 && v < 0xb8) {
            page_ = v & 7;
        } else if (v == 0xc0 || v == 0xc8) {
            upside_ = v & 8;
        }
    }

    void finish() {
        const std::uint8_t a = arguments_[0], b = arguments_[1];
        switch (last_) {
        case 0x81: contrast_ = a; break;
        case 0x20:
            mode_ = a & 3;
            if (mode_ == 3)
                warn("command", "addressing mode 3 is not valid");
            break;
        case 0x21: first_column_ = column_ = a & 127, end_column_ = b & 127; break;
        case 0x22: first_page_ = page_ = a & 7, end_page_ = b & 7; break;
        case 0xa8: lines_ = std::max(16, (a & 63) + 1); break;
        case 0xd3: offset_ = a & 63; break;
        case 0xda: alternate_ = a & 0x10, swapped_ = a & 0x20; break;
        case 0x8d: pump_ = (a & 0x14) == 0x14; break;
        default: break;
        }
    }

    void show(bool as_text) {
        // A COM output shows a row of the memory; the rows of this panel are wired to COM0 to COM31.
        const bool lit_panel = on_ && pump_ && voltage(VCC) - voltage(GND) > 2.5;
        auto f = frame(kWide, kHigh, 0, 0, 255);
        const auto bright = static_cast<std::uint8_t>(80 + contrast_ * 175 / 255);
        std::string text;
        for (int y = 0; y < kHigh; y++) {
            int com = y;
            if (alternate_) // the pins of the COM outputs in another order: every second row comes from the other half
                com = y % 2 == 0 ? y / 2 : lines_ / 2 + y / 2;
            if (swapped_)
                com = (com + lines_ / 2) % lines_;
            const bool driven = com < lines_;
            // The glass lies turned on the module: the usual libraries send A1 and C8 to see the picture upright.
            const int line = upside_ ? com : lines_ - 1 - com;
            const int row = (line + start_line_ + offset_) & 63;
            for (int x = 0; x < kWide; x++) {
                const int column = mirror_ ? x : 127 - x;
                bool dot = ram_[(row >> 3) * kWide + column] >> (row & 7) & 1;
                dot = all_on_ || (dot != inverse_);
                f[static_cast<std::size_t>(6 + y * kWide + x)] = lit_panel && driven && dot ? bright : 0;
            }
        }
        if (as_text) { // half blocks: two rows of dots in one line
            for (int y = 0; y < kHigh; y += 2) {
                for (int x = 0; x < kWide; x++) {
                    const bool top = f[static_cast<std::size_t>(6 + y * kWide + x)], low = f[static_cast<std::size_t>(6 + (y + 1) * kWide + x)];
                    text += top && low ? "█" : top ? "▀" : low ? "▄" : " ";
                }
                text += '\n';
            }
            emit("text", std::span(reinterpret_cast<const std::uint8_t *>(text.data()), text.size()));
        } else {
            emit("frame", f);
        }
    }

    std::array<std::uint8_t, kWide * 8> ram_{};
    std::array<std::uint8_t, 6> arguments_{};
    int address_ = 0x3c, wanted_ = 0, got_ = 0, mode_ = 2;
    int column_ = 0, page_ = 0, first_column_ = 0, end_column_ = 127, first_page_ = 0, end_page_ = 7;
    int start_line_ = 0, offset_ = 0, lines_ = 64, contrast_ = 0x7f;
    std::uint8_t last_ = 0;
    // After reset: off, without the charge pump, and with the COM pins of a panel of 64 rows.
    bool pulled_ = true, control_ = true, once_ = false, data_ = false, on_ = false, pump_ = false, all_on_ = false, inverse_ = false;
    bool mirror_ = false, upside_ = false, alternate_ = true, swapped_ = false, scrolling_ = false;
};

} // namespace

THESEUS_MODULE("oled-128x32", Oled, kPins)
