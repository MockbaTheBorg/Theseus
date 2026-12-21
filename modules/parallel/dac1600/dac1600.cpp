// General Instrument DAC1600: two 10-bit pulse width outputs, switches and lamps. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The datasheet does not tell what the registers hold after power-up, so they are random. The voltage at which CC
// turns round is an estimate.
#include <algorithm>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { IO = 0, FA1 = 10, CS = 13, IS, MI, CM1, UP1 = 19, DN1, SW1, SW2, SW3, SW4, SW5, SW6, SD, CC, LD1, LD2, LD3, MB1, MB2, MO, VO, SP, SINK = SP + 4 };
const char *const kPins[] = {"IO1", "IO2", "IO3", "IO4", "IO5", "IO6", "IO7", "IO8", "IO9", "IO10", "FA1", "FA2", "FA3",
                             "CS", "IS", "MI", "CM1", "CM2", "CM3", "UP1", "DN1", "SW1", "SW2", "SW3", "SW4", "SW5", "SW6",
                             "SD", "CC", "LD1", "LD2", "LD3", "MB1", "MB2", "MO", "VO", "SP", "VCC", "VDD", "GND", "SINK"};

class Converter : public Module {
  public:
    explicit Converter(const Params &) {}

    void start() override {
        valve_ = random() & 1023, point_ = random() & 1023, lamps_ = random() & 7, mode_ = 1;
        sensitive(FA1, CC - FA1 + 1, Edge::Both);
        fill_bus(IO, 10, Level::Z, 0);
        drive(CC, Level::Z, 0);
        cc_ = bit(CC, false), is_ = bit(IS), cs_ = !bit(CS);
        lit_ = ~outputs();
        show();
        pulses();
    }

    void on_change() override {
        const bool cc = bit(CC, false), strobe = bit(IS), cs = !bit(CS);
        if (cc != cc_) {
            cc_ = cc;
            if (cc)
                tick();
            if (is_analog(CC)) // the resistor charges the capacitor, the chip empties it
                drive(CC, cc ? Level::Low : Level::Z, ns(30));
        }
        if (cs != cs_)
            selected_ = now(); // asynchronous inputs wait for up to 10 us
        const int at = static_cast<int>(bus(FA1, 3));
        if (cs && cs_ && is_ && !strobe && at < 4)
            load(at, static_cast<unsigned>(sample(IO, 10, ns(50), "data-setup", "data was not stable before the end of IS")));
        cs_ = cs, is_ = strobe;

        if (!cs || now() - selected_ > 10 * kUs)
            for (int i = 0; i < 3; i++)
                if (bit(CM1 + i, false))
                    mode_ = 8 >> i;
        const bool read = cs && at >= 4;
        if (read) {
            const unsigned v = contents(at - 4);
            if (!reading_ || v != shown_)
                drive_bus(IO, 10, shown_ = v, Delay{150, 300, 500}.at(corner()));
        } else if (reading_) {
            fill_bus(IO, 10, Level::Z, Delay{50, 100, 200}.at(corner()));
        }
        reading_ = read;
        show();
    }

  private:
    void tick() {
        clocks_++;
        pulses();
        const bool up = bit(UP1, false), down = bit(DN1, false);
        if (!bit(MI, false) || up == down) {
            pressed_ = clocks_;
        } else if (!cs_ || now() - selected_ > 10 * kUs) {
            // 16, 64 and then 128 steps per second, with 1 MHz at CC.
            const std::uint64_t held = clocks_ - pressed_;
            const int shift = held < 2'000'000 ? 16 : held < 4'000'000 ? 14 : 13;
            if (!(held & ((1u << shift) - 1)))
                valve_ = up != bit(SW3) ? std::max(valve_, 1) - 1 : std::min(valve_ + 1, 1023);
        }
        if (!(clocks_ & 0x3ffff)) // MO blinks at 2 Hz
            show();
    }
    void pulses() { // a larger number gives a shorter pulse
        const int at = static_cast<int>(clocks_ & 1023);
        const bool vo = at < 1023 - valve_, sp = at < 1023 - point_;
        if (vo != vo_ || !clocks_)
            drive(SINK, !(vo_ = vo), ns(100)); // a resistor inside pulls it up to VDD
        if (sp != sp_ || !clocks_)
            drive(SP, sp_ = sp, ns(100));
    }
    void load(int at, unsigned v) {
        switch (at) {
        case 0:
            mode_ = v >> 1 & 15;
            break;
        case 1:
            if (bit(MI, false))
                warn("manual", "the valve register cannot be loaded while MI is high");
            else
                valve_ = static_cast<int>(v);
            break;
        case 2:
            point_ = static_cast<int>(v);
            break;
        case 3:
            lamps_ = v & 7;
        }
    }
    unsigned contents(int at) const {
        switch (at) {
        case 0:
            return 0x380u | unsigned(bit(UP1, false)) << 6 | unsigned(bit(DN1, false)) << 5 | mode_ << 1 |
                   unsigned(bit(MI, false));
        case 1:
            return static_cast<unsigned>(valve_);
        case 2:
            return static_cast<unsigned>(point_);
        default: {
            unsigned v = lamps_;
            for (int i = 0; i < 6; i++)
                v |= unsigned(bit(SW1 + i, i < 3)) << (8 - i);
            return v;
        }
        }
    }
    unsigned outputs() const {
        const bool manual = bit(MI, false);
        const unsigned mode = mode_ & 8 ? 3 : mode_ & 4 ? 2 : mode_ & 2 ? 1 : 0;
        return lamps_ | mode << 3 | unsigned(manual || (bit(SD) && clocks_ >> 18 & 1)) << 5;
    }
    void show() {
        const unsigned now = outputs();
        for (int i = 0; i < 6; i++)
            if ((now ^ lit_) >> i & 1)
                drive(LD1 + i, now >> i & 1, ns(200));
        lit_ = now;
    }

    std::uint64_t clocks_ = 0, pressed_ = 0;
    int valve_ = 0, point_ = 0;
    unsigned lamps_ = 0, mode_ = 1, shown_ = 0, lit_ = 0;
    Time selected_ = -kSec;
    bool cc_ = false, is_ = false, cs_ = false, reading_ = false, vo_ = false, sp_ = false;
};

} // namespace

THESEUS_MODULE("dac1600", Converter, kPins)
