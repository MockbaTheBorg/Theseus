// TI TIR1000: IrDA SIR encoder and decoder, after the timing diagrams of the datasheet.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Encoder: while U_TXD is low, each bit time of 16 clocks has a pulse on IR_TXD from the falling edge of the
// seventh clock to that of the tenth. Decoder: a falling edge on IR_RXD makes U_RXD low from the next rising
// clock edge for 16 clocks; a new edge in that time starts the 16 clocks again.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"16XCLK", "U_TXD", "U_RXD", "GND", "RESET", "IR_RXD", "IR_TXD", "VCC"};
enum { CLK, U_TXD, U_RXD, GND, RESET, IR_RXD, IR_TXD, VCC };

class Tir1000 : public Module {
  public:
    explicit Tir1000(const Params &) {}

    void start() override {
        for (const int pin : {CLK, U_TXD, RESET, IR_RXD})
            sensitive(pin);
        drive(U_RXD, true, 0);
        drive(IR_TXD, false, 0);
    }

    void on_change() override {
        const Time delay = Delay{10, 25, 50}.at(corner());
        if (bit(RESET, false)) {
            count_ = 0, low_ = 0, edge_ = false;
            drive(U_RXD, true, delay);
            drive(IR_TXD, false, delay);
            return;
        }
        if (changed(IR_RXD) && !bit(IR_RXD))
            edge_ = true;
        if (changed(U_TXD) && bit(U_TXD)) // a one sends no light, and clears the counter
            count_ = 0;
        if (changed(CLK)) {
            if (bit(CLK)) {
                if (edge_)
                    edge_ = false, low_ = 16;
                else if (low_ > 0)
                    low_--;
            } else {
                count_ = bit(U_TXD) ? 0 : count_ % 16 + 1;
            }
        }
        drive(U_RXD, low_ == 0, delay);
        drive(IR_TXD, count_ >= 7 && count_ < 10, delay);
    }

  private:
    int count_ = 0, low_ = 0;
    bool edge_ = false;
};

} // namespace

THESEUS_MODULE("tir1000", Tir1000, kPins)
