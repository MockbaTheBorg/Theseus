// Character LCD module with 16 pins and the HD44780 controller. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../hd44780.h"

using namespace theseus;

namespace {

enum { D = 0, RS = 8, RW, E, VDD, VSS, VO, LEDA, LEDK };
const char *const kPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "RS", "R/W", "E", "VDD", "VSS", "VO", "LEDA", "LEDK"};

class CharacterLcd : public Hd44780 {
  public:
    explicit CharacterLcd(const Params &p) : Hd44780(p) {}

    void start() override {
        start_controller();
        sensitive(E, Edge::Both);
        sensitive(RS, 2, Edge::Both);
        sensitive(D, 8, Edge::Both);
    }

    void on_change() override {
        bool data = false;
        for (int i = 0; i < 8; i++)
            data |= changed(D + i);
        inputs({bit(RS), bit(RW), bit(E, false), static_cast<std::uint8_t>(bus(D, 8)), in(E) == Level::Z}, changed(RS) || changed(RW), data);
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t> b) override {
        if (channel == "look")
            show(!b.empty(), voltage(VDD) - voltage(VO), backlight(voltage(LEDA) - voltage(LEDK), 2.9, 100));
    }

  private:
    void put(int value, int bits, Time delay) override {
        if (bits < 0)
            fill_bus(D, 8, Level::Z, delay);
        else if (bits == 4)
            drive_bus(D + 4, 4, static_cast<std::uint32_t>(value), delay);
        else
            drive_bus(D, 8, static_cast<std::uint32_t>(value), delay);
    }
};

} // namespace

THESEUS_MODULE("lcd-character", CharacterLcd, kPins)
