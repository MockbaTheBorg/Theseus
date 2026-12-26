// The 8080A, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From Intel's 8080 Microcomputer Systems User's Manual (chapter 2) and the 8080A data sheets of the MCS-80 User's
// Manual (October 1977). The instructions and their machine cycles are in i8080_core.h.
//
// Two clocks drive it: a state begins at the rising edge of PHI1, and PHI2 follows. In each machine cycle:
//
//   T1   after PHI2 rises: the address (tDA), the status byte on the data bus (tDD), SYNC high (tDC)
//   T2   after PHI2 rises: SYNC low; a read lets the data bus go and raises DBIN (tDF), a write puts its data out.
//        READY is looked at as PHI2 falls: low adds wait states TW, with WAIT high from the next PHI1
//   T3   a read takes the data bus as PHI2 rises (tDS2) and drops DBIN; a write pulls WR low from PHI1 (tDC)
//        until PHI1 of the next state
//   T4, T5  without the bus, as some instructions need
//
// INT is looked at as PHI2 falls; an interrupt starts at the end of the instruction, if INTE is high. HLT ends
// in a machine cycle with WAIT high until an interrupt or RESET. RESET high for three clocks or more starts at 0.
// The grade gives the timing: 8080A (2 MHz), 8080A-1 (3.1 MHz) and 8080A-2 (2.6 MHz). The datasheet gives the
// delays as maximums: the other corners are estimates. Below 500 kHz the dynamic logic forgets: the clock
// period is checked against 2 us.
//
// HOLD is looked at with READY as PHI2 falls in T2 or TW, and in the halt state. In the state after T3, or the next
// in the halt state, HLDA rises after PHI2 and the address and data buses let go; the states without the bus go on.
// While HOLD is high no machine cycle begins. When it is low as PHI2 falls, HLDA drops and T1 comes next.
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "../disassemble/i8080.h"
#include "../i8080_core.h"
#include "theseus/module.h"

using namespace theseus;
using i8080::Cycle;

namespace {

enum Pin { A0 = 0, D0 = 16, SYNC = 24, DBIN, WAIT, WR, HLDA, INTE, PHI1, PHI2, READY, HOLD, INT, RESET };
const char *const kPins[] = {"A0",  "A1",  "A2",   "A3",    "A4",   "A5",  "A6",   "A7",  "A8",  "A9",
                             "A10", "A11", "A12",  "A13",   "A14",  "A15", "D0",   "D1",  "D2",  "D3",
                             "D4",  "D5",  "D6",   "D7",    "SYNC", "DBIN", "WAIT", "WR", "HLDA", "INTE",
                             "PHI1", "PHI2", "READY", "HOLD", "INT", "RESET", "VCC", "VDD", "VBB", "VSS"};

// In nanoseconds. Delays are maximums; the others are minimums.
struct Timing {
    const char *grade;
    double cycle, phi1, phi2, d2, d3;   // tCY, tPHI1, tPHI2, tD2 (PHI2 to PHI1), tD3 (PHI1 to PHI2 leading edges)
    double address, data, control;     // tDA, tDD, tDC
    double dbin_min, dbin;             // tDF
    double setup1, setup2, ready, interrupt; // tDS1, tDS2, tRS, tIS
};
const Timing kTimings[] = {
    {"8080a", 480, 60, 220, 70, 80, 200, 220, 120, 25, 140, 30, 150, 120, 120},
    {"8080a-1", 320, 50, 145, 60, 60, 150, 180, 110, 25, 130, 10, 120, 90, 100},
    {"8080a-2", 380, 60, 175, 70, 70, 175, 200, 120, 25, 140, 20, 130, 90, 100},
};
constexpr double kLongest = 2000; // tCY max

class I8080a : public Module, public CpuDebug {
  public:
    explicit I8080a(const Params &p) : core_(i8080::Model::i8080) {
        const std::string grade = p.str("grade", "8080a");
        for (const Timing &t : kTimings)
            if (grade == t.grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("8080a: unknown grade '" + grade + "'");
    }

    void start() override {
        const double scale = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        address_ = ns(t_->address * scale);
        data_ = ns(t_->data * scale);
        control_ = ns(t_->control * scale);
        dbin_ = ns(std::max(t_->dbin_min, t_->dbin * scale));
        // Unknown at power-up; RESET clears only the program counter and INTE.
        for (std::uint8_t *r : {&core_.a, &core_.b, &core_.c, &core_.d, &core_.e, &core_.h, &core_.l, &core_.f})
            *r = static_cast<std::uint8_t>(random());
        core_.sp = static_cast<std::uint16_t>(random());
        for (int pin : {SYNC, DBIN, WAIT, HLDA, INTE})
            out(pin, false, 0);
        out(WR, true, 0);
        sensitive(PHI1);
        sensitive(PHI2);
        for (int pin : {READY, HOLD, INT, RESET}) { // read only at the clock edges; attached, so that their nets are kept
            sensitive(pin);
            sensitive(pin, Edge::None);
        }
    }

    void on_change() override {
        if (changed(PHI1)) {
            if (in(PHI1) == Level::High)
                phi1_rise();
            else if (in(PHI1) == Level::Low && phi1_at_ >= 0)
                require(now() - phi1_at_, ns(t_->phi1), "clock-phi1", "PHI1 is too short");
        }
        if (changed(PHI2)) {
            if (in(PHI2) == Level::High)
                phi2_rise();
            else if (in(PHI2) == Level::Low)
                phi2_fall();
        }
    }

    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return core_.at; }
    std::uint64_t instructions() const override { return core_.count; }
    std::int64_t code(std::uint64_t a) const override { return a < 0x10000 ? seen_[a] : -1; }
    std::vector<std::string> spaces() const override { return {"memory", "I/O"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(i8080::text([this](std::uint16_t x) { return int(seen_[x]); }, static_cast<std::uint16_t>(a),
                                        false),
                            {"call", "cnz", "cz", "cnc", "cc", "cpo", "cpe", "cp", "cm", "rst", "hlt"});
    }
    std::vector<RegisterView> registers() const override {
        return {{"PC", core_.at, 16}, {"A", core_.a, 8},      {"F", core_.flags(), 8}, {"BC", core_.bc(), 16},
                {"DE", core_.de(), 16}, {"HL", core_.hl(), 16}, {"SP", core_.sp, 16},   {"INTE", core_.inte, 1}};
    }

  private:
    enum State { Off, T1, T2, Tw, T3, Later, Halted, Hold };

    void out(int pin, bool v, Time delay) { drive(pin, level(v), delay, Strength::Strong, DelayMode::Transport); }
    void show(int pin, bool v, Time delay) {
        if (shown_[pin - SYNC] != v)
            out(pin, shown_[pin - SYNC] = v, delay);
    }

    void phi1_rise() {
        if (phi1_at_ >= 0) {
            require(now() - phi1_at_, ns(t_->cycle), "clock-period", "the clock is faster than this grade allows");
            if (now() - phi1_at_ > ns(kLongest) && state_ != Off)
                warn("clock-slow", "the clock period is longer than 2 us: the 8080A forgets what it holds");
        }
        if (phi2_fell_ >= 0)
            require(now() - phi2_fell_, ns(t_->d2), "clock-phase", "PHI1 rises too soon after PHI2 falls");
        phi1_at_ = now();
        if (bit(RESET)) {
            if (state_ != Off) {
                state_ = Off;
                holding_ = hold_req_ = hold_start_ = false;
                show(HLDA, false, control_);
                core_.end();
                release_data(data_);
                show(SYNC, false, control_);
                show(DBIN, false, dbin_);
                show(WR, true, control_);
                show(WAIT, false, control_);
                show(INTE, false, control_);
            }
            reset_clocks_++;
            return;
        }
        if (state_ == Off) {
            if (!core_.running() && reset_clocks_ == 0) {
                if (++idle_clocks_ == 100)
                    warn("no-reset", "running for 100 clocks without RESET since power-up; a real 8080A would behave "
                                     "unpredictably");
                return;
            }
            if (reset_clocks_ < 3)
                warn("reset-short", "RESET was high for less than three clocks");
            reset_clocks_ = 0;
            core_.begin();
            start_cycle();
        } else {
            const bool after = state_ == T3 || state_ == Halted;
            state_ = next_;
            if (after && hold_req_ && !holding_)
                holding_ = hold_start_ = true;
            if (holding_ && state_ == T1)
                state_ = Hold; // no machine cycle begins
        }
        const Cycle &c = core_.cycle;
        if (state_ != T3)
            show(WR, true, control_); // after T3 of a write
        switch (state_) {
        case Tw:
        case Halted: show(WAIT, true, control_); break;
        case T3:
            show(WAIT, false, control_);
            if (c.writes())
                show(WR, false, control_);
            break;
        default: break;
        }
        if (state_ == T1 && !c.bus())
            state_ = Later; // a cycle without the bus: only its states pass
    }

    void phi2_rise() {
        if (phi1_at_ >= 0)
            require(now() - phi1_at_, ns(t_->d3), "clock-phase", "PHI2 rises too soon after PHI1");
        phi2_at_ = now();
        if (state_ == Off)
            return;
        if (hold_start_) {
            hold_start_ = false;
            show(HLDA, true, control_);
            fill_bus(A0, 16, Level::Z, address_);
            address_known_ = false;
            release_data(data_);
        }
        const Cycle &c = core_.cycle;
        switch (state_) {
        case T1:
            if (c.address != address_shown_ || !address_known_)
                drive_bus(A0, 16, c.address, address_);
            address_shown_ = c.address, address_known_ = true;
            drive_bus(D0, 8, i8080::status(c), data_);
            driving_ = true;
            show(SYNC, true, control_);
            show(INTE, core_.inte, control_);
            break;
        case T2:
            show(SYNC, false, control_);
            if (c.reads()) {
                release_data(dbin_); // tDI: in input mode by the time DBIN is up
                show(DBIN, true, dbin_);
            } else if (c.writes()) {
                drive_bus(D0, 8, c.data, data_);
            } else {
                release_data(dbin_); // halt
            }
            break;
        case T3:
            if (c.reads()) {
                byte_ = static_cast<std::uint8_t>(
                    sample(D0, 8, ns(t_->setup2), "read-setup", "data was not stable when the 8080A read it"));
                show(DBIN, false, dbin_);
            }
            break;
        default: break;
        }
    }

    void phi2_fall() {
        if (phi2_at_ >= 0)
            require(now() - phi2_at_, ns(t_->phi2), "clock-phi2", "PHI2 is too short");
        if (phi2_at_ >= 0)
            phi2_fell_ = now();
        if (state_ == Off)
            return;
        if (changed_at(INT) > 0)
            require(now() - changed_at(INT), ns(t_->interrupt), "int-setup", "INT changed too close to PHI2 falling");
        core_.intr = bit(INT);
        const Cycle &c = core_.cycle;
        if (holding_ && !hold_start_ && !bit(HOLD) && (state_ == Hold || state_ == Halted)) {
            holding_ = hold_req_ = false;
            show(HLDA, false, control_);
        }
        switch (state_) {
        case Hold: next_ = holding_ ? Hold : T1; return;
        case T1: next_ = T2; return;
        case T2:
        case Tw:
            if (c.kind == Cycle::Halt) {
                next_ = Halted;
                break;
            }
            if (changed_at(READY) > 0)
                require(now() - changed_at(READY), ns(t_->ready), "ready-setup", "READY changed too close to PHI2 falling");
            next_ = bit(READY) ? T3 : Tw;
            hold_req_ = next_ == T3 && bit(HOLD);
            return;
        case Halted:
            if (core_.pending())
                break; // the interrupt acknowledge follows
            hold_req_ = bit(HOLD);
            next_ = Halted;
            return;
        case T3:
            if (left_ > 0) {
                next_ = Later;
                return;
            }
            break;
        default:
            if (--left_ > 0) {
                next_ = Later;
                return;
            }
        }
        end_cycle();
    }

    // The last state of the cycle has passed.
    void end_cycle() {
        const Cycle c = core_.cycle;
        if (c.kind == Cycle::Halt)
            show(WAIT, false, control_);
        if (c.bus() && c.kind != Cycle::Halt) {
            if (c.writes()) {
                if (c.memory())
                    seen_[c.address] = c.data;
                if (!c.code)
                    touching(c.memory() ? 0 : 1, c.memory() ? c.address : c.address & 0xff, 1, true, c.data);
            } else {
                if (c.memory())
                    seen_[c.address] = byte_;
                if (!c.code && c.kind != Cycle::Fetch && c.kind != Cycle::Acknowledge)
                    touching(c.memory() ? 0 : 1, c.memory() ? c.address : c.address & 0xff, 1, false, byte_);
            }
        }
        core_.next(byte_);
        start_cycle();
    }

    void start_cycle() {
        const Cycle &c = core_.cycle;
        next_ = T1;
        state_ = state_ == Off ? T1 : state_;
        left_ = c.bus() ? c.states - 3 : c.states;
        if (c.kind == Cycle::Fetch && c.first)
            starting(core_.at, core_.count);
    }

    void release_data(Time delay) {
        if (driving_)
            fill_bus(D0, 8, Level::Z, delay);
        driving_ = false;
    }

    i8080::Core core_;
    const Timing *t_ = nullptr;
    Time address_ = 0, data_ = 0, control_ = 0, dbin_ = 0;
    Time phi1_at_ = -1, phi2_at_ = -1, phi2_fell_ = -1;
    State state_ = Off, next_ = T1;
    int left_ = 0; // states of the cycle after T3, or of a cycle without the bus
    int reset_clocks_ = 0, idle_clocks_ = 0;
    std::uint8_t byte_ = 0;
    bool driving_ = false;
    std::uint16_t address_shown_ = 0;
    bool address_known_ = false;
    bool hold_req_ = false, holding_ = false, hold_start_ = false; // HOLD seen, granted, and HLDA yet to rise
    bool shown_[6] = {false, false, false, true, false, false}; // SYNC, DBIN, WAIT, WR, HLDA, INTE

    std::vector<std::int16_t> seen_ = std::vector<std::int16_t>(0x10000, -1); // memory as read or written
};

} // namespace

THESEUS_MODULE("8080a", I8080a, kPins)
