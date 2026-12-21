// The serial input of the TDA1543 stereo DAC. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the Philips datasheet. Data is taken at each rising edge of BCK, most significant bit first, in two's
// complement, of any length: bits past the sixteenth are dropped, missing ones are zero. A change of WS seen at a
// rising edge marks the last bit of a word, which goes to the left input register if WS was low and to the right
// one if it was high. When a right word ends, both input registers move to the output registers together.
// The internal pins L0..L15 and R0..R15 switch the current sources of module.json, offset binary: code 8000H
// (the most negative) sinks nothing and 7FFFH sinks the full 2.3 mA.
#include "theseus/module.h"

using namespace theseus;

namespace {

#define BITS(c) #c "0", #c "1", #c "2", #c "3", #c "4", #c "5", #c "6", #c "7", #c "8", #c "9", #c "10", #c "11", #c "12", #c "13", #c "14", #c "15"
const char *const kPins[] = {"BCK", "WS", "DATA", "GND", "VDD", "AOL", "VREF", "AOR", BITS(L), BITS(R)};
enum { BCK, WS, DATA, L0 = 8, R0 = 24 };

class Dac : public Module {
  public:
    explicit Dac(const Params &) {}

    void start() override {
        sensitive(BCK, Edge::Rise);
        show(L0, 0);
        show(R0, 0);
    }

    void on_change() override {
        if (!changed(BCK) || !is_high(in(BCK)))
            return;
        const auto ws = sample(WS, 1, ns(32), "ws-setup", "WS was not stable before the rising edge of BCK");
        const auto data = sample(DATA, 1, ns(32), "data-setup", "DATA was not stable before the rising edge of BCK");
        if (count_ < 16)
            word_ |= static_cast<std::uint16_t>(data & 1) << (15 - count_);
        count_++;
        if (ws != ws_) { // the last bit of the word of the old WS
            (ws_ ? right_ : left_) = word_;
            if (ws_) {
                show(L0, left_);
                show(R0, right_);
            }
            ws_ = ws;
            word_ = 0;
            count_ = 0;
        }
    }

  private:
    void show(int first, std::uint16_t word) {
        drive_bus(first, 16, word ^ 0x8000u, ns(500)); // the settling time of the datasheet
    }

    std::uint64_t ws_ = 0;
    std::uint16_t word_ = 0, left_ = 0, right_ = 0;
    int count_ = 0;
};

} // namespace

THESEUS_MODULE("tda1543", Dac, kPins)
