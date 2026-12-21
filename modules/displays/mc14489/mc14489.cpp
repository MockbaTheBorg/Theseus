// MC14489B: drives five digits or 25 lamps. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { DIN, CLK, EN, DOUT, SEG, BANK = SEG + 8, RX = BANK + 5, VDD, VSS, HALF, MORE = HALF + 8, SINK = MORE + 8 };
const char *const kPins[] = {"DIN", "CLK", "EN", "DOUT", "a", "b", "c", "d", "e", "f", "g", "h",
                             "BANK1", "BANK2", "BANK3", "BANK4", "BANK5", "RX", "VDD", "VSS",
                             "HA", "HB", "HC", "HD", "HE", "HF", "HG", "HH",
                             "MA", "MB", "MC", "MD", "ME", "MF", "MG", "MH", "S1", "S2", "S3", "S4", "S5"};

// Segments a to g from bit 0. The second half is the "special" alphabet:  c H h J L n o P r U u y - = and a degree sign.
const std::uint8_t kHex[] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f, 0x77, 0x7c, 0x39, 0x5e, 0x79, 0x71};
const std::uint8_t kSpecial[] = {0x00, 0x58, 0x76, 0x74, 0x1e, 0x38, 0x54, 0x5c, 0x73, 0x50, 0x3e, 0x1c, 0x6e, 0x40, 0x48, 0x63};

class Display : public Module {
  public:
    explicit Display(const Params &) {}

    void start() override {
        for (int pin : {CLK, EN})
            sensitive(pin);
        clk_ = bit(CLK), en_ = bit(EN);
        drive(DOUT, false, 0);
        slot_ = Delay{1e9 / 1900 / 5, 1e9 / 1000 / 5, 1e9 / 700 / 5}.at(corner()); // a refresh of about 1 kHz
        dark();
        schedule(slot_);
    }

    void on_change() override {
        const bool clk = bit(CLK), en = bit(EN);
        if (en != en_) {
            if (clk)
                warn("enable", "ENABLE changed while CLOCK was high: the chip loses its place");
            if (en) {
                load();
                drive(DOUT, false, 0);
            } else {
                count_ = 0;
            }
        }
        if (!en && clk != clk_) {
            require(now() - edge_, ns(125), "clock", "CLOCK is faster than 4 MHz");
            edge_ = now();
            if (clk) {
                shift_ = shift_ << 1 | sample(DIN, 1, ns(40), "data-setup", "DATA IN was not stable before CLOCK");
                count_++;
            } else {
                drive(DOUT, shift_ >> 23 & 1, Delay{25, 50, 80}.at(corner()));
            }
        }
        clk_ = clk, en_ = en;
    }

    void on_event(std::uint32_t tag) override {
        if (tag) { // the gap between two banks is over
            light();
            return;
        }
        bank_ = (bank_ + 1) % 5;
        dark();
        schedule(2 * kUs, 1);
        schedule(slot_);
    }

  private:
    // The number of clocks tells which register is meant, also for chips in a chain.
    void load() {
        if (count_ == 0)
            return;
        if (count_ & 7)
            warn("length", "the transfer was not made of whole bytes");
        if (count_ % 32 < 16)
            config_ = static_cast<std::uint8_t>(shift_);
        else
            display_ = shift_ & 0xffffff;
        dark();
        schedule(2 * kUs, 1);
    }
    void dark() {
        for (int i = 0; i < 8; i++)
            drive(HALF + i, false, 0), drive(MORE + i, false, 0);
        for (int i = 0; i < 5; i++)
            drive(SINK + i, i == bank_ && config_ & 1, 0);
    }
    void light() {
        if (!(config_ & 1))
            return;
        const unsigned nibble = display_ >> (4 * bank_) & 15, point = display_ >> 20 & 7;
        const bool special = config_ >> (bank_ < 3 ? 6 : 7) & 1;
        unsigned on = !(config_ >> (bank_ + 1) & 1) ? kHex[nibble] : special ? kSpecial[nibble] : nibble;
        if (point == 7 || (point == 6 && bank_ < 2) || (point < 6 && point == static_cast<unsigned>(bank_) + 1))
            on |= 0x80;
        for (int i = 0; i < 8; i++) {
            drive(HALF + i, on >> i & 1, 0);
            drive(MORE + i, (on >> i & 1) && display_ >> 23, 0);
        }
    }

    std::uint32_t shift_ = 0, display_ = 0;
    std::uint8_t config_ = 0;
    int count_ = 0, bank_ = 0;
    Time slot_ = 0, edge_ = -kSec;
    bool clk_ = false, en_ = true;
};

} // namespace

THESEUS_MODULE("mc14489", Display, kPins)
