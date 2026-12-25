// The W65C02S, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the WDC W65C02S datasheet (April 8, 2022): the pin functions (section 3), the AC characteristics
// (Table 6-3) and the timing diagram (Figure 6-4). The instructions and their bus cycles are in w65c02_core.h.
//
// Each cycle lasts one clock and starts at the falling edge of PHI2. The address, RWB, SYNC, VPB and MLB change
// after it, at least tAH and at most tADS later. A read takes the data bus at the next falling edge, after tDSR of
// setup; a write drives it from tMDS after the rising edge to tDHW after the falling one. RDY, IRQB, NMIB and RESB
// are looked at on the falling edge, with tPCS of setup:
//
//   RDY    low: the cycle goes on, reads and writes alike, until a falling edge finds it high
//   IRQB   low: an interrupt before the next instruction, unless I is set
//   NMIB   a falling edge: an interrupt before the next instruction
//   RESB   low for two clocks or more, then high: the reset sequence of seven cycles, then the vector at FFFC
//
// SOB sets V on its falling edge, as seen at the rising edge of PHI2. BE low floats the address, the data bus and
// RWB at once, while the CPU goes on. WAI pulls RDY low until an interrupt comes; STP stops until a reset. PHI1O
// and PHI2O follow PHI2; their delay is not specified, and 10 ns is an estimate. The timing comes from the column
// of the supply: 5 V for 14 MHz, 3.3 V for 8 MHz, 2.5 V for 4 MHz, or 1.8 V for 2 MHz. The datasheet gives the
// delays as maximums: the other corners are estimates.
//
// Left out: the bus conflicts of BE, the current WAI draws when RDY is tied to VDD, and the one-instruction delay
// of an interrupt after a taken branch.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "../w65c02_core.h"
#include "theseus/module.h"

using namespace theseus;
using w65c02::Cycle;

namespace {

enum Pin { A0 = 0, D0 = 16, RWB = 24, SYNC, VPB, MLB, PHI2, PHI1O, PHI2O, RESB, IRQB, NMIB, RDY, SOB, BE, VDD, VSS, NC };
const char *const kPins[] = {"A0",  "A1",   "A2",    "A3",    "A4",   "A5",   "A6",   "A7",  "A8",  "A9",
                             "A10", "A11",  "A12",   "A13",   "A14",  "A15",  "D0",   "D1",  "D2",  "D3",
                             "D4",  "D5",   "D6",    "D7",    "RWB",  "SYNC", "VPB",  "MLB", "PHI2", "PHI1O",
                             "PHI2O", "RESB", "IRQB", "NMIB", "RDY",  "SOB",  "BE",   "VDD", "VSS", "NC"};

// Table 6-3, in nanoseconds, by the lowest supply of each column. Delays are maximums; the others are minimums.
struct Timing {
    double volts;
    double cycle, high, low;       // tCYC, tPWH, tPWL
    double address, hold, enable;  // tADS, tAH, tBVD
    double data_out, data_hold;    // tMDS, tDHW
    double data_setup, control;    // tDSR, tPCS
};
const Timing kTimings[] = {
    {4.75, 70, 35, 35, 30, 10, 25, 25, 10, 10, 10},      // 5 V, 14 MHz
    {2.85, 125, 62, 63, 40, 10, 30, 40, 10, 15, 15},     // 3.3 V and 3 V, 8 MHz
    {2.37, 250, 125, 125, 75, 10, 30, 70, 10, 30, 30},   // 2.5 V, 4 MHz
    {0, 500, 250, 250, 150, 10, 30, 140, 10, 60, 60},    // 1.8 V, 2 MHz
};
constexpr double kClockOut = 10; // PHI1O and PHI2O, an estimate

class W65c02s : public Module, public CpuDebug {
  public:
    explicit W65c02s(const Params &) {}

    void start() override {
        double supply = voltage(VDD) - voltage(VSS);
        if (supply < 1) // not known, as on a bench without a supply: 5 V
            supply = 5;
        t_ = &kTimings[std::size(kTimings) - 1];
        for (const Timing &t : kTimings)
            if (supply >= t.volts - 0.01) {
                t_ = &t;
                break;
            }
        // The datasheet gives maximums only. Typical and minimum delays are estimates; the address and the data
        // that is written stay at least as long as the hold times.
        const double scale = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        address_ = ns(std::max(t_->hold, t_->address * scale));
        data_out_ = ns(std::max(t_->hold, t_->data_out * scale));
        data_hold_ = ns(t_->data_hold);
        enable_ = ns(t_->enable * scale);
        // Unknown at power-up; a reset sets only I and D.
        core_.a = static_cast<std::uint8_t>(random());
        core_.x = static_cast<std::uint8_t>(random());
        core_.y = static_cast<std::uint8_t>(random());
        core_.s = static_cast<std::uint8_t>(random());
        core_.p = static_cast<std::uint8_t>(random() | w65c02::UF | w65c02::BF);
        for (int pin : {RWB, VPB, MLB})
            drive(pin, true, 0);
        drive(SYNC, false, 0);
        const bool clock = bit(PHI2);
        drive(PHI2O, clock, 0);
        drive(PHI1O, !clock, 0);
        enabled_ = bit(BE);
        sob_ = bit(SOB);
        sensitive(PHI2);
        sensitive(BE);
    }

    void on_change() override {
        if (changed(BE) && bit(BE) != enabled_)
            enable(bit(BE));
        if (!changed(PHI2))
            return;
        const Level clock = in(PHI2);
        if (clock == Level::High) {
            if (rose_ >= 0)
                require(now() - rose_, ns(t_->cycle), "clock-period", "clock is faster than the supply allows");
            if (fell_ >= 0)
                require(now() - fell_, ns(t_->low), "clock-low", "clock low time is too short");
            rose_ = now();
            out(PHI2O, true, ns(kClockOut));
            out(PHI1O, false, ns(kClockOut));
            rise();
        } else if (clock == Level::Low) {
            if (rose_ >= 0)
                require(now() - rose_, ns(t_->high), "clock-high", "clock high time is too short");
            fell_ = now();
            out(PHI2O, false, ns(kClockOut));
            out(PHI1O, true, ns(kClockOut));
            fall();
        }
    }

    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return core_.at; }
    std::uint64_t instructions() const override { return core_.count; }
    std::int64_t code(std::uint64_t a) const override { return a < 0x10000 ? seen_[a] : -1; }
    std::vector<std::string> spaces() const override { return {"memory"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(w65c02::text([this](std::uint16_t x) { return int(seen_[x]); }, static_cast<std::uint16_t>(a)),
                            {"jsr", "wai"});
    }
    std::vector<RegisterView> registers() const override {
        return {{"PC", core_.at, 16}, {"A", core_.a, 8}, {"X", core_.x, 8},
                {"Y", core_.y, 8},    {"S", core_.s, 8}, {"P", core_.p, 8}};
    }

  private:
    void out(int pin, bool v, Time delay) { drive(pin, level(v), delay, Strength::Strong, DelayMode::Transport); }
    // tPCS of the control inputs, for changes after power-up.
    void setup(int pin, const char *code, const char *message) {
        if (changed_at(pin) > 0)
            require(now() - changed_at(pin), ns(t_->control), code, message);
    }

    void rise() {
        const bool sob = bit(SOB);
        if (sob_ && !sob)
            core_.p |= w65c02::VF;
        sob_ = sob;
        const Cycle &c = core_.cycle;
        if (core_.running() && !resetting_ && c.write && !writing_) {
            writing_ = true;
            if (enabled_)
                drive_bus(D0, 8, c.data, data_out_);
        }
    }

    void fall() {
        setup(RESB, "reset-setup", "RESB changed too close to the falling clock edge");
        if (!bit(RESB)) {
            if (!resetting_) { // what the CPU was doing ends here
                resetting_ = true;
                reset_clocks_ = 0;
                core_.end();
                release_data();
                set_outputs(core_.cycle.address, true, false, false, false);
                release_rdy();
            }
            reset_clocks_++;
            return;
        }
        if (resetting_) {
            resetting_ = false;
            if (reset_clocks_ < 2)
                warn("reset-short", "RESB was low for less than two clocks");
            core_.irq = core_.nmi = false;
            nmi_low_ = !bit(NMIB);
            seen_reset_ = true;
            core_.begin();
            begin_cycle();
            return;
        }
        if (!core_.running()) {
            if (!seen_reset_ && ++idle_clocks_ == 100)
                warn("no-reset", "running for 100 clocks without a reset since power-up; a real W65C02S would behave unpredictably");
            return;
        }

        const Cycle c = core_.cycle;
        // NMIB is caught on every edge, even while the CPU waits.
        setup(NMIB, "nmi-setup", "NMIB changed too close to the falling clock edge");
        const bool nmi_low = !bit(NMIB);
        core_.nmi |= nmi_low && !nmi_low_;
        nmi_low_ = nmi_low;
        if (c.stop)
            return;
        if (!c.wait) {
            setup(RDY, "rdy-setup", "RDY changed too close to the falling clock edge");
            if (!bit(RDY))
                return;
        }
        std::uint8_t byte = 0;
        if (c.write) {
            seen_[c.address] = c.data;
            if (c.use == Cycle::Data)
                touching(0, c.address, 1, true, c.data);
        } else {
            byte = static_cast<std::uint8_t>(
                sample(D0, 8, ns(t_->data_setup), "read-setup", "memory data was not stable when the CPU read it"));
            if (c.use != Cycle::Dummy)
                seen_[c.address] = byte;
            if (c.use == Cycle::Data)
                touching(0, c.address, 1, false, byte);
        }
        setup(IRQB, "irq-setup", "IRQB changed too close to the falling clock edge");
        core_.irq = !bit(IRQB);
        release_data();
        core_.next(byte);
        begin_cycle();
    }

    // The outputs of the cycle the core asks for now.
    void begin_cycle() {
        const Cycle &c = core_.cycle;
        set_outputs(c.address, !c.write, c.sync, c.vector, c.lock);
        if (c.wait && !pulling_) {
            drive(RDY, Level::Low, address_, Strength::Strong, DelayMode::Transport);
            pulling_ = true;
        } else if (!c.wait) {
            release_rdy();
        }
        if (c.sync && c.first) // the instruction before is complete, and this one has not begun
            starting(core_.at, core_.count);
    }
    void set_outputs(std::uint16_t address, bool read, bool sync, bool vector, bool lock) {
        if (enabled_) {
            if (address != shown_address_ || !shown_)
                drive_bus(A0, 16, address, address_);
            if (read != shown_read_ || !shown_)
                out(RWB, read, address_);
        }
        shown_address_ = address, shown_read_ = read, shown_ = enabled_;
        if (sync != sync_)
            out(SYNC, sync_ = sync, address_);
        if (vector != vector_)
            out(VPB, !(vector_ = vector), address_);
        if (lock != lock_)
            out(MLB, !(lock_ = lock), address_);
    }
    void release_data() {
        if (writing_ && enabled_)
            fill_bus(D0, 8, Level::Z, data_hold_);
        writing_ = false;
    }
    void release_rdy() {
        if (pulling_)
            drive(RDY, Level::Z, address_, Strength::Strong, DelayMode::Transport);
        pulling_ = false;
    }
    // BE: the buffers of the address, the data and RWB.
    void enable(bool on) {
        enabled_ = on;
        if (!on) {
            fill_bus(A0, 16, Level::Z, enable_);
            fill_bus(D0, 8, Level::Z, enable_);
            drive(RWB, Level::Z, enable_, Strength::Strong, DelayMode::Transport);
            shown_ = false;
            return;
        }
        if (!seen_reset_ && !resetting_)
            return; // nothing was shown yet
        drive_bus(A0, 16, shown_address_, enable_);
        out(RWB, shown_read_, enable_);
        shown_ = true;
        if (writing_)
            drive_bus(D0, 8, core_.cycle.data, enable_);
    }

    w65c02::Core core_;
    const Timing *t_ = kTimings;
    Time address_ = 0, data_out_ = 0, data_hold_ = 0, enable_ = 0;
    Time rose_ = -1, fell_ = -1;

    bool resetting_ = false, seen_reset_ = false;
    int reset_clocks_ = 0, idle_clocks_ = 0;
    bool nmi_low_ = false; // NMIB was low at the last edge
    bool sob_ = true;
    bool enabled_ = true;  // BE
    bool writing_ = false; // the data bus is driven
    bool pulling_ = false; // RDY is pulled low by WAI
    std::uint16_t shown_address_ = 0;
    bool shown_read_ = true, shown_ = false;
    bool sync_ = false, vector_ = false, lock_ = false;

    std::vector<std::int16_t> seen_ = std::vector<std::int16_t>(0x10000, -1); // memory as read or written
};

} // namespace

THESEUS_MODULE("w65c02s", W65c02s, kPins)
