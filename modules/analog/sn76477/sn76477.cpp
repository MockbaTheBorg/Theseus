// SN76477 complex sound generator: its logic. SPDX-License-Identifier: AGPL-3.0-or-later
//
// All resistors and capacitors are outside, and module.json has the currents and thresholds. The times that follow
// from them fit the formulas of the datasheet.
#include <algorithm>
#include <cmath>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { ENV1, ENV2, MIXA, MIXB, MIXC, INHIBIT, VCOSEL, NCLK, NRES, EXTVCO, PITCH, VREG = 26, GND,
       OSDONE, SLFHIGH, SLFLOW, VCOHIGH, VCOLEAST, VCOLOW, VCOFULL, NFHIGH, NFLOW,
       OSRUN, OSEND, SLFUP, SLFDOWN, VCOUP, VCODOWN, BYEXT, BYSLF, NFUP, NFDOWN, ADUP, ADDOWN, DUMP, HIGH, LOW };
const char *const kPins[] = {
    "ENV1", "ENV2", "MIXA", "MIXB", "MIXC", "INHIBIT", "VCOSEL", "NCLK", "NRES", "EXTVCO", "PITCH",
    "NFR", "NFC", "DECAY", "ADC", "ATTACK", "AMP", "FB", "OUT", "VCOC", "VCOR", "SLFR", "SLFC", "OSC", "OSR", "VCC", "VREG", "GND",
    "OSDONE", "SLFHIGH", "SLFLOW", "VCOHIGH", "VCOLEAST", "VCOLOW", "VCOFULL", "NFHIGH", "NFLOW",
    "OSRUN", "OSEND", "SLFUP", "SLFDOWN", "VCOUP", "VCODOWN", "BYEXT", "BYSLF", "NFUP", "NFDOWN", "ADUP", "ADDOWN", "DUMP", "HIGH", "LOW"};

class Sound : public Module {
  public:
    explicit Sound(const Params &) {}

    void start() override {
        for (int pin = ENV1; pin <= NCLK; pin++)
            sensitive(pin);
        for (int pin = OSDONE; pin <= NFLOW; pin++)
            sensitive(pin);
        inhibited_ = bit(INHIBIT, false);
        noise_clock_ = bit(NCLK, false);
        noise_ = static_cast<std::uint32_t>(random()) & 0x7fffffff;
        running_ = !inhibited_;
        update();
        schedule(kUs, Hiss);
    }

    void on_change() override {
        if (const bool v = bit(INHIBIT, false); v != inhibited_) {
            inhibited_ = v;
            running_ = !v; // the one-shot starts with the sound, and ends with it at the latest
        }
        if (is_high(in(OSDONE)))
            running_ = false;
        if (slf_ ? !is_high(in(SLFLOW)) : is_high(in(SLFHIGH)))
            slf_ = !slf_;
        if (!vco_ && is_high(in(VCOHIGH)) && is_high(in(VCOLEAST))) {
            vco_ = pulse_ = true;
            other_ = !other_;
            turned_ = now();
            // Less than the full half with a low voltage at PITCH. The way down takes as long as the last one did.
            const double limit = voltage(EXTVCO), pitch = voltage(PITCH);
            if (const double part = pitch / limit; limit > 0.05 && part < 1)
                schedule(static_cast<Time>(std::max(part, 0.36) * static_cast<double>(half_)), Narrow + (++serial_ << 2));
        } else if (vco_ && !is_high(in(VCOLOW))) {
            vco_ = pulse_ = false;
            serial_++;
            half_ = now() - turned_;
        }
        if (const bool v = bit(NCLK, false); v != noise_clock_) {
            noise_clock_ = v;
            if (v && !hissing_)
                step();
        }
        if (is_high(in(NFHIGH)))
            hiss_ = false;
        else if (!is_high(in(NFLOW)))
            hiss_ = true;
        update();
    }

    void on_event(std::uint32_t tag) override {
        if ((tag & 3) == Narrow) {
            if (tag >> 2 == (serial_ & 0x3fffffff))
                pulse_ = false;
        } else { // the clock of the noise, whose speed depends on the resistor
            const double v = voltage(NRES), ohms = 10e3 * v / (2.5 - v); // behind 10k inside
            hissing_ = v > 0 && v < 2.5 && ohms > 9.5e3 && ohms < 3.5e6;
            if (hissing_)
                step();
            schedule(hissing_ ? static_cast<Time>(1e12 / (339.1e6 * std::pow(ohms, -0.8849))) : kMs, Hiss);
        }
        update();
    }

  private:
    enum : std::uint32_t { Hiss = 1, Narrow = 2 };

    void step() { // a shift register with feedback
        const std::uint32_t next = (noise_ & 0x1000001f) == 0 ? 1 : (noise_ >> 28 ^ noise_) & 1;
        noise_ = noise_ >> 1 | next << 30;
        bit_ = next;
    }

    void set(int pin, bool v) {
        const std::uint64_t mask = std::uint64_t(1) << pin;
        if (first_ || !(driven_ & mask) == v) {
            driven_ = v ? driven_ | mask : driven_ & ~mask;
            drive(pin, v, ns(200));
        }
    }

    void update() {
        set(OSRUN, running_), set(OSEND, !running_);
        set(SLFUP, !slf_), set(SLFDOWN, slf_);
        set(VCOUP, !vco_), set(VCODOWN, vco_);
        set(BYSLF, bit(VCOSEL, false)), set(BYEXT, !bit(VCOSEL, false));
        set(NFUP, bit_), set(NFDOWN, !bit_);
        const bool one = bit(ENV1, false), two = bit(ENV2, false);
        const bool attack = one ? (two ? pulse_ && other_ : running_) : two || pulse_;
        set(DUMP, inhibited_);
        set(ADUP, attack && !inhibited_), set(ADDOWN, !attack);
        bool sound = false, some = !inhibited_ && !is_high(in(VCOFULL));
        switch (bit(MIXA, false) | bit(MIXB, false) << 1 | bit(MIXC, false) << 2) {
        case 0: sound = pulse_; break;
        case 1: sound = slf_; break;
        case 2: sound = hiss_; break;
        case 3: sound = pulse_ && hiss_; break;
        case 4: sound = slf_ && hiss_; break;
        case 5: sound = slf_ && pulse_ && hiss_; break;
        case 6: sound = slf_ && pulse_; break;
        }
        set(HIGH, some && sound), set(LOW, some && !sound);
        first_ = false;
    }

    std::uint64_t driven_ = 0;
    std::uint32_t noise_ = 0, serial_ = 0;
    Time turned_ = 0, half_ = kMs;
    bool first_ = true, inhibited_ = true, running_ = false, slf_ = false, vco_ = false, pulse_ = false, other_ = false,
         noise_clock_ = false, hissing_ = false, bit_ = false, hiss_ = false;
};

} // namespace

THESEUS_MODULE("sn76477", Sound, kPins)
