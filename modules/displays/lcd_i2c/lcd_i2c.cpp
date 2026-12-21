// Character LCD with a backpack: a PCF8574 drives the HD44780 in four-bit mode. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: NXP PCF8574 datasheet rev. 5; the usual backpack wiring: P0 RS, P1 R/W, P2 E, P3 backlight through a
// transistor, P4 to P7 to D4 to D7. A trimmer on the backpack sets the contrast.
#include <cstdlib>

#include "../../serial/i2c_target.h"
#include "../hd44780.h"

using namespace theseus;

namespace {

enum { GND, VCC, SDA, SCL };
const char *const kPins[] = {"GND", "VCC", "SDA", "SCL"};

class Backpack : public I2cTarget<Hd44780> {
  public:
    explicit Backpack(const Params &p) : I2cTarget(SCL, SDA, kStandardMode, p) {
        address_ = static_cast<int>(std::strtol(p.str("address", "0x27").c_str(), nullptr, 0));
        contrast_ = p.num("contrast", 90);
        jumper_ = p.flag("jumper", true);
        pulled_ = p.flag("pullups", true);
    }

    void start() override {
        start_controller();
        start_bus(pulled_);
    }
    void on_change() override { bus_changed(); }
    void on_event(std::uint32_t) override { // the outputs of the PCF8574 change
        const std::uint8_t was = std::exchange(port_, next_);
        inputs({static_cast<bool>(port_ & 1), static_cast<bool>(port_ & 2), static_cast<bool>(port_ & 4),
                static_cast<std::uint8_t>(port_ & 0xf0), false},
               ((was ^ port_) & 3) != 0, ((was ^ port_) & 0xf0) != 0);
    }
    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel == "look") {
            const double vcc = voltage(VCC) - voltage(GND);
            // The trimmer sets VO between VCC and GND; at 100 the whole supply lies across the glass.
            const std::uint8_t light = jumper_ && port_ & 8 ? backlight(vcc - 0.1, 2.9, 100) : 0;
            show(!b.empty(), vcc * contrast_ / 100, light);
        } else if (channel == "set") {
            const std::string text(b.begin(), b.end());
            double v;
            if (text.starts_with("contrast=") && parse_number(text.substr(9), v))
                contrast_ = std::clamp(v, 0.0, 100.0);
        }
    }

  private:
    bool addressed(std::uint8_t a, bool) override { return a == address_; }
    bool received(std::uint8_t v) override {
        next_ = v;
        schedule(4 * kUs, 0); // valid 4 us after the acknowledge
        return true;
    }
    // Quasi-bidirectional: a pin written high is pulled up weakly, and reads what drives it.
    std::uint8_t to_send() override {
        const std::uint8_t lcd = driving_ >= 0 ? static_cast<std::uint8_t>(driving_ << 4 | 0x0f) : 0xff;
        return static_cast<std::uint8_t>(port_ & lcd);
    }
    void put(int value, int bits, Time) override { driving_ = bits < 0 ? -1 : bits == 4 ? value : value >> 4; }

    int address_ = 0x27, driving_ = -1; // what the controller drives on D4 to D7, or -1
    double contrast_ = 90;
    bool jumper_ = true, pulled_ = true;
    std::uint8_t port_ = 0xff, next_ = 0xff; // the PCF8574 starts with all pins high
};

} // namespace

THESEUS_MODULE("lcd-i2c", Backpack, kPins)
