// BCD to seven-segment latches, decoders and drivers of the CD4000 series: the CD4511 (for LEDs, outputs that
// source current) and the CD4543 (for LCDs, with a phase input). 10 to 15 show nothing. The pins are A to D, the
// latch input, the blanking input, the third control (LT on the CD4511, PH on the CD4543), a to g, VDD and VSS.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/cmos.h"

namespace theseus {

class Segments4000 : public Cd4000 {
  public:
    enum { A, LATCH = 4, BLANK, THIRD, SA, VDD = 14, VSS };
    struct Times {
        bool lcd;  // CD4543: LD high lets the data in, BI high blanks, PH inverts the outputs, 6 and 9 have tails
        Delay data, control;
    };
    explicit Segments4000(const Times &t) : t_(t) {}

    void start() override {
        measure_supply(VDD, VSS);
        sensitive(A, 7, Edge::Both);
        held_ = static_cast<unsigned>(bus(A, 4));
        update(0);
    }

    void on_change() override {
        const bool open = t_.lcd ? bit(LATCH) : !bit(LATCH);
        if (open)
            held_ = static_cast<unsigned>(bus(A, 4));
        const bool data = !changed(LATCH) && !changed(BLANK) && !changed(THIRD);
        update(at(data ? t_.data : t_.control));
    }

  private:
    void update(Time delay) {
        // Segments a to g, bit 0 to bit 6.
        static constexpr unsigned char shapes[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7c, 0x07, 0x7f, 0x67};
        unsigned lit = held_ < 10 ? shapes[held_] : 0;
        if (t_.lcd && held_ == 6)
            lit |= 0x01;
        if (t_.lcd && held_ == 9)
            lit |= 0x08;
        if (t_.lcd) {
            if (bit(BLANK))
                lit = 0;
            if (bit(THIRD))
                lit ^= 0x7f;
        } else if (!bit(THIRD)) {
            lit = 0x7f; // the lamp test wins over the blanking
        } else if (!bit(BLANK)) {
            lit = 0;
        }
        for (int i = 0; i < 7; i++)
            if ((lit ^ shown_) >> i & 1 || delay == 0)
                drive(SA + i, (lit >> i & 1) != 0, delay);
        shown_ = lit;
    }

    Times t_;
    unsigned held_ = 0, shown_ = 0;
};

inline constexpr const char *kSegments4511Pins[] = {"A", "B", "C", "D", "LE", "BI", "LT", "a", "b", "c", "d", "e", "f", "g", "VDD", "VSS"};
inline constexpr const char *kSegments4543Pins[] = {"A", "B", "C", "D", "LD", "BI", "PH", "a", "b", "c", "d", "e", "f", "g", "VDD", "VSS"};

} // namespace theseus
