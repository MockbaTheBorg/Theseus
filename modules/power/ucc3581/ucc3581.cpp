// The logic of the UCC3581 micropower PWM controller. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SLUS295B). The comparators of module.json tell the state of VDD, EN and the ramp at
// CT. CT charges from the copy of the current in RT1 and discharges through RT2. OUT is high while CT charges,
// as long as CT is below VC (or below DCMIN, the shortest pulse) and below SS, and ISEN has not passed 0.5 V in
// this cycle. A pulse that ends does not start again in the same cycle, and a cycle that starts with VC below
// the ramp is skipped. A rising edge at SYNC ends the charge at once. GT drives the startup MOSFET until VDD
// once passes 8.2 V; it stays low until VDD falls under the lockout.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"CT", "GT", "VDD", "OUT", "GND", "REF", "ISEN", "VC", "DCMIN", "SS", "EN", "RT1", "SYNC",
                             "RT2", "OK", "BOOT", "ENH", "PEAK", "VALLEY", "VCHI", "DMHI", "SSHI", "OC", "RUN",
                             "CHARGE", "DIS", "SOFT", "SSDIS", "HI", "LO", "PREON", "PREOFF"};
enum { SYNC = 12, OK = 14, BOOT, ENH, PEAK, VALLEY, VCHI, DMHI, SSHI, OC, RUN, CHARGE, DIS, SOFT, SSDIS, HI, LO, PREON, PREOFF };

class Controller : public Module {
  public:
    explicit Controller(const Params &) {}

    void start() override {
        for (int pin = OK; pin <= OC; pin++)
            sensitive(pin);
        sensitive(SYNC, Edge::Rise);
        show();
    }

    void on_change() override {
        const bool ok = is_high(in(OK));
        if (is_high(in(BOOT)))
            booted_ = true;
        else if (!ok)
            booted_ = false;
        const bool run = ok && is_high(in(ENH));
        if (!run)
            charging_ = true, skip_ = true;
        else if (charging_ && (is_high(in(PEAK)) || (changed(SYNC) && is_high(in(SYNC)))))
            charging_ = false;
        else if (!charging_ && is_low(in(VALLEY))) {
            charging_ = true;
            skip_ = !is_high(in(VCHI));
            over_ = false;
        }
        if (is_high(in(OC)))
            over_ = true;
        run_ = run;
        show();
    }

  private:
    void show() {
        const bool on = run_ && charging_ && !skip_ && !over_ && is_high(in(SSHI)) &&
                        (is_high(in(VCHI)) || is_high(in(DMHI)));
        if (on_ && !on)
            over_ = true; // the pulse has ended; the next one waits for the next cycle
        on_ = on;
        drive(RUN, run_, 0);
        drive(CHARGE, run_ && charging_, 0);
        drive(DIS, !run_ || !charging_, 0);
        drive(SOFT, run_, 0);
        drive(SSDIS, !run_, 0);
        drive(HI, on, ns(50));
        drive(LO, !on, ns(50));
        drive(PREON, !booted_, 0);
        drive(PREOFF, booted_, 0);
    }

    bool on_ = false, run_ = false, charging_ = true, skip_ = true, over_ = false, booted_ = false;
};

} // namespace

THESEUS_MODULE("ucc3581", Controller, kPins)
