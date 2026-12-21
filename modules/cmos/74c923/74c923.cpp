// MM74C923: scans a keyboard of 20 keys. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The inverter of the oscillator and the debouncer charge their capacitors through 10k, see module.json.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { Y1, X1 = 5, OE = 9, A, DA = 15, OSC, KBM, VCC, GND, ROW, OSCHIGH = ROW + 5, OSCLOW, KEYHIGH, KEYLOW, OSCDOWN, OSCUP, KEYDOWN, KEYUP };
const char *const kPins[] = {"Y1", "Y2", "Y3", "Y4", "Y5", "X1", "X2", "X3", "X4", "OE", "A", "B", "C", "D", "E", "DA",
                             "OSC", "KBM", "VCC", "GND", "ROW1", "ROW2", "ROW3", "ROW4", "ROW5", "OSCHIGH", "OSCLOW", "KEYHIGH", "KEYLOW",
                             "OSCDOWN", "OSCUP", "KEYDOWN", "KEYUP"};

class Encoder : public Module {
  public:
    explicit Encoder(const Params &) {}

    void start() override {
        delay_ = Delay{25, 60, 150}.at(corner());
        for (int pin : {OE, OSCHIGH, OSCLOW, KEYHIGH, KEYLOW})
            sensitive(pin);
        sensitive(ROW, 5, Edge::Both);
        drive(DA, false, 0);
        clock(false);
        press(false);
        scan();
        show();
    }

    void on_change() override {
        if (changed(OE))
            show();
        // Both Schmitt triggers invert.
        if (is_high(in(OSCHIGH)) && clock_)
            clock(false);
        else if (is_high(in(OSCLOW)) && !clock_) {
            clock(true);
            if (row_ < 0) {
                column_ = (column_ + 1) & 3;
                scan();
            }
        }
        look();
        if (is_high(in(KEYHIGH)) && row_ >= 0 && !ready_) {
            ready_ = true;
            code_ = row_ << 2 | column_;
            drive(DA, true, delay_);
            show();
        } else if (is_high(in(KEYLOW)) && row_ < 0 && ready_) {
            ready_ = false;
            drive(DA, false, delay_);
        }
    }

  private:
    void scan() {
        for (int i = 0; i < 4; i++)
            drive(X1 + i, i == column_ ? Level::Low : Level::Z, delay_);
        settled_ = now() + delay_;
    }
    // The scan stops at a column with a closed key. The first row that answers counts, until it is released.
    void look() {
        if (now() < settled_)
            return;
        const int before = row_;
        if (row_ >= 0 && bit(ROW + row_))
            row_ = -1;
        if (row_ < 0 && !ready_)
            for (int i = 4; i >= 0; i--)
                if (!bit(ROW + i))
                    row_ = i;
        if ((row_ < 0) != (before < 0))
            press(row_ >= 0);
    }
    void clock(bool v) {
        clock_ = v;
        drive(OSCUP, v, 0);
        drive(OSCDOWN, !v, 0);
    }
    void press(bool v) {
        drive(KEYUP, v, 0);
        drive(KEYDOWN, !v, 0);
    }
    void show() {
        for (int i = 0; i < 5; i++)
            drive(A + i, bit(OE) ? Level::Z : level(code_ >> i & 1), delay_);
    }

    Time delay_ = 0, settled_ = 0;
    int column_ = 0, row_ = -1, code_ = 0;
    bool clock_ = false, ready_ = false;
};

} // namespace

THESEUS_MODULE("74c923", Encoder, kPins)
