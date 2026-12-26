// The 8085A, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From Intel's MCS-80/85 Family User's Manual (January 1983): chapter 2 for the machine cycles, and the 8085A
// data sheet for the timing. The instructions and their machine cycles are in i8080_core.h.
//
// A crystal or a clock on X1 runs it: CLK is X1 divided by two, and a state begins as CLK falls. In each
// machine cycle:
//
//   T1   the address: A8 to A15, and the low half on AD0 to AD7, with IO/M, S0 and S1. ALE is high for the first
//        half of the state; its falling edge is for an external latch such as the 74LS373
//   T2   AD0 to AD7 let go for a read; RD, WR or INTA goes low. READY is looked at as CLK rises: low adds wait
//        states
//   T3   a read takes the data as CLK rises and RD goes high; WR goes high at the same time
//   T4 to T6  without the bus, as some instructions need
//
// The cycles without a strobe follow the manual: DAD's two are memory reads without ALE or RD, and the internal
// RESTART of TRAP and RST 5.5 to 7.5 is a fetch without RD. HLT lets the buses and IO/M, RD and WR float until
// an interrupt or RESET IN. TRAP, RST 5.5 to 7.5 and INTR are looked at as CLK falls; RST 7.5 and TRAP take
// rising edges. SID is read by RIM and SOD written by SIM. RESET IN low starts again at 0 once it rises, with
// RESET OUT high meanwhile. The grade gives the timing: 8085A (3 MHz) and 8085A-2 (5 MHz). The datasheet gives
// the delays as maximums: the other corners are estimates.
//
// Left out: HOLD, which is reported when it rises.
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

enum Pin {
    AD0 = 0, A8 = 8, ALE = 16, IOM, S0, S1, RD, WR, INTA, CLK, RESETOUT, SOD, HLDA, // outputs
    X1, X2, READY, HOLD, INTR, TRAP, RST75, RST65, RST55, SID, RESETIN,
};
const char *const kPins[] = {"AD0",   "AD1",    "AD2",      "AD3",   "AD4",     "AD5",    "AD6",    "AD7",
                             "A8",    "A9",     "A10",      "A11",   "A12",     "A13",    "A14",    "A15",
                             "ALE",   "IO/M",   "S0",       "S1",    "RD",      "WR",     "INTA",   "CLK",
                             "RESET_OUT", "SOD", "HLDA",    "X1",    "X2",      "READY",  "HOLD",   "INTR",
                             "TRAP",  "RST7.5", "RST6.5",   "RST5.5", "SID",    "RESET_IN", "VCC",  "VSS"};

// In nanoseconds. Delays are maximums; the others are minimums. The data sheet gives the bus from the clock
// period (its table 5); these are its values at the fastest clock of each grade.
struct Timing {
    const char *grade;
    double cycle;          // tCYC
    double clock;          // tXKR, tXKF: X1 to CLK
    double address, ale;   // address out after the state begins; ALE after the CLK edges
    double control, data;  // RD, WR, INTA after T2 begins; the data of a write (tWDL)
    double release, setup; // AD0 to AD7 let go after RD rises; data before CLK rises in T3, from tRD
    double ready, interrupt; // tRYS, tINS
};
const Timing kTimings[] = {
    {"8085a", 320, 120, 45, 30, 40, 40, 60, 140, 110, 160},
    {"8085a-2", 200, 100, 30, 20, 30, 20, 40, 120, 100, 150},
};
constexpr double kLongest = 2000; // tCYC max

class I8085a : public Module, public CpuDebug {
  public:
    explicit I8085a(const Params &p) : core_(i8080::Model::i8085) {
        const std::string grade = p.str("grade", "8085a");
        for (const Timing &t : kTimings)
            if (grade == t.grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("8085a: unknown grade '" + grade + "'");
    }

    void start() override {
        const double scale = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        clock_ = ns(t_->clock * scale);
        address_ = ns(t_->address * scale);
        ale_ = ns(t_->ale * scale);
        control_ = ns(t_->control * scale);
        data_ = ns(t_->data * scale);
        release_ = ns(t_->release * scale);
        // Unknown at power-up; RESET clears only the program counter, INTE and the interrupt masks.
        for (std::uint8_t *r : {&core_.a, &core_.b, &core_.c, &core_.d, &core_.e, &core_.h, &core_.l, &core_.f})
            *r = static_cast<std::uint8_t>(random());
        core_.sp = static_cast<std::uint16_t>(random());
        float_bus();
        for (int pin : {ALE, CLK, SOD, HLDA})
            out(pin, false, 0);
        out(INTA, true, 0);
        out(RESETOUT, true, 0);
        sensitive(X1, Edge::Rise);
        sensitive(TRAP, Edge::Rise);
        sensitive(RST75, Edge::Rise);
        sensitive(HOLD, Edge::Rise);
        for (int pin : {READY, INTR, RST65, RST55, SID, RESETIN}) { // read only at the clock edges; attached, so
            sensitive(pin);                                         // that their nets are kept
            sensitive(pin, Edge::None);
        }
    }

    void on_change() override {
        if (changed(HOLD) && bit(HOLD))
            warn("not-simulated", "HOLD is not simulated: the 8085A goes on with its bus");
        if (changed(TRAP) && bit(TRAP))
            trap_edge_ = true;
        if (changed(RST75) && bit(RST75))
            core_.rst75 = true;
        if (changed(X1) && bit(X1)) {
            if (x1_at_ >= 0 && now() - x1_at_ < ns(t_->cycle / 2))
                warn("clock-period", "X1 is faster than this grade allows", now() - x1_at_, ns(t_->cycle / 2));
            x1_at_ = now();
            high_ = !high_;
            out(CLK, high_, clock_);
            if (high_)
                clk_rise();
            else
                clk_fall();
        }
    }

    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return core_.at; }
    std::uint64_t instructions() const override { return core_.count; }
    std::int64_t code(std::uint64_t a) const override { return a < 0x10000 ? seen_[a] : -1; }
    std::vector<std::string> spaces() const override { return {"memory", "I/O"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(i8080::text([this](std::uint16_t x) { return int(seen_[x]); }, static_cast<std::uint16_t>(a),
                                        true),
                            {"call", "cnz", "cz", "cnc", "cc", "cpo", "cpe", "cp", "cm", "rst", "hlt"});
    }
    std::vector<RegisterView> registers() const override {
        return {{"PC", core_.at, 16},        {"A", core_.a, 8},      {"F", core_.flags(), 8},
                {"BC", core_.bc(), 16},      {"DE", core_.de(), 16}, {"HL", core_.hl(), 16},
                {"SP", core_.sp, 16},        {"INTE", core_.inte, 1}, {"MASKS", core_.masks, 3}};
    }

  private:
    enum State { Off, T1, T2, Tw, T3, Later, Halted };

    void out(int pin, bool v, Time delay) { drive(pin, level(v), delay, Strength::Strong, DelayMode::Transport); }
    void show(int pin, bool v, Time delay) {
        if (shown_[pin - ALE] != v || floating_[pin - ALE])
            out(pin, shown_[pin - ALE] = v, delay);
        floating_[pin - ALE] = false;
    }
    void let_go(int pin, Time delay) {
        if (!floating_[pin - ALE])
            drive(pin, Level::Z, delay, Strength::Strong, DelayMode::Transport);
        floating_[pin - ALE] = true;
    }
    void float_bus() {
        fill_bus(AD0, 16, Level::Z, address_);
        driving_ = false, address_known_ = false;
        for (int pin : {IOM, RD, WR})
            let_go(pin, control_);
    }

    // A state begins.
    void clk_fall() {
        if (bit(RESETIN) == false) {
            if (state_ != Off) {
                state_ = Off;
                core_.end();
                float_bus();
                show(ALE, false, ale_);
                show(INTA, true, control_);
                show(RESETOUT, true, clock_);
                show(SOD, false, control_);
            }
            reset_clocks_++;
            return;
        }
        sample_inputs();
        if (state_ == Off) {
            if (!core_.running() && reset_clocks_ == 0) {
                if (++idle_clocks_ == 100)
                    warn("no-reset", "running for 100 clocks without RESET IN since power-up; a real 8085A would "
                                     "behave unpredictably");
                return;
            }
            if (reset_clocks_ < 3)
                warn("reset-short", "RESET IN was low for less than three clocks");
            reset_clocks_ = 0;
            show(RESETOUT, false, clock_);
            core_.begin();
            begin_cycle();
            return;
        }
        const Cycle &c = core_.cycle;
        switch (state_) {
        case T1:
            if (c.kind == Cycle::Halt) {
                state_ = Halted;
                float_bus();
                return;
            }
            state_ = T2;
            break;
        case T2:
        case Tw: state_ = waits() ? Tw : T3; break;
        case T3:
            if (left_ > 0) {
                state_ = Later;
                break;
            }
            end_cycle();
            return;
        case Halted:
            if (core_.pending())
                end_cycle();
            return;
        default:
            if (--left_ > 0)
                break;
            end_cycle();
            return;
        }
        if (state_ == T2) {
            if (c.bus()) { // the strobe; a read lets the bus go, a write puts its data out
                if (c.reads()) {
                    if (driving_)
                        fill_bus(AD0, 8, Level::Z, 0);
                    driving_ = false;
                } else {
                    drive_bus(AD0, 8, c.data, data_);
                }
                show(c.kind == Cycle::Acknowledge ? INTA : c.reads() ? RD : WR, false, control_);
            }
        }
    }

    // The middle of a state.
    void clk_rise() {
        if (state_ == Off)
            return;
        const Cycle &c = core_.cycle;
        switch (state_) {
        case T1: show(ALE, false, ale_); break;
        case T2:
        case Tw:
            if (c.bus() && changed_at(READY) > 0)
                require(now() - changed_at(READY), ns(t_->ready), "ready-setup", "READY changed too close to CLK rising");
            ready_ = bit(READY);
            break;
        case T3:
            if (!c.bus())
                break;
            if (c.reads())
                byte_ = static_cast<std::uint8_t>(
                    sample(AD0, 8, ns(t_->setup), "read-setup", "data was not stable when the 8085A read it"));
            show(c.kind == Cycle::Acknowledge ? INTA : c.reads() ? RD : WR, true, control_);
            break;
        default: break;
        }
    }

    bool waits() const { return core_.cycle.bus() && !ready_; }

    void sample_inputs() {
        // The interrupt inputs are asynchronous: one that changed within the setup time is taken at the next fall.
        const auto settled = [&](int pin) { return now() - changed_at(pin) >= ns(t_->interrupt); };
        if (settled(INTR))
            core_.intr = bit(INTR);
        if (settled(RST65))
            core_.rst65 = bit(RST65);
        if (settled(RST55))
            core_.rst55 = bit(RST55);
        if (settled(TRAP))
            core_.trap = trap_edge_ && bit(TRAP);
        core_.sid = bit(SID);
        if (clk_at_ >= 0 && now() - clk_at_ > ns(kLongest))
            warn("clock-slow", "the clock period is longer than 2 us");
        clk_at_ = now();
    }

    // The last state of the cycle has passed.
    void end_cycle() {
        const Cycle c = core_.cycle;
        if (c.bus()) {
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
        const bool trap = core_.trap;
        core_.next(byte_);
        if (trap && !core_.trap)
            trap_edge_ = false; // taken
        if (core_.sod != sod_)
            out(SOD, sod_ = core_.sod, control_);
        begin_cycle();
    }

    void begin_cycle() {
        const Cycle &c = core_.cycle;
        state_ = c.kind == Cycle::Internal ? Later : T1;
        left_ = c.kind == Cycle::Internal ? c.states - 1 : c.kind == Cycle::Halt ? 0 : c.states - 3;
        ready_ = true;
        if (c.kind == Cycle::Fetch && c.first)
            starting(core_.at, core_.count);
        if (c.kind == Cycle::Internal || c.kind == Cycle::Halt) {
            if (c.kind == Cycle::Halt) { // S0 and S1 low
                show(S0, false, address_);
                show(S1, false, address_);
            }
            return;
        }
        // IO/M, S1, S0 as the manual's figure 2-10
        bool io = false, s1 = true, s0 = false;
        switch (c.kind) {
        case Cycle::Fetch: s0 = true; break;
        case Cycle::Write:
        case Cycle::StackWrite: s1 = false, s0 = true; break;
        case Cycle::Input: io = true; break;
        case Cycle::Output: io = true, s1 = false, s0 = true; break;
        case Cycle::Acknowledge:
        case Cycle::Restart: io = true, s0 = true; break;
        default: break;
        }
        show(IOM, io, address_);
        show(RD, true, control_); // after a halt or a reset, which let them float
        show(WR, true, control_);
        show(S1, s1, address_);
        show(S0, s0, address_);
        if (!address_known_ || (c.address >> 8) != (address_shown_ >> 8))
            drive_bus(A8, 8, c.address >> 8, address_);
        address_shown_ = c.address, address_known_ = true;
        if (c.kind == Cycle::Idle) { // DAD: no ALE, and AD0 to AD7 as they were
            if (driving_)
                fill_bus(AD0, 8, Level::Z, release_);
            driving_ = false;
            return;
        }
        drive_bus(AD0, 8, c.address & 0xff, address_);
        driving_ = true;
        out(ALE, shown_[0] = true, ale_);
    }

    i8080::Core core_;
    const Timing *t_ = nullptr;
    Time clock_ = 0, address_ = 0, ale_ = 0, control_ = 0, data_ = 0, release_ = 0;
    Time x1_at_ = -1, clk_at_ = -1;
    bool high_ = true; // CLK; the first X1 edge takes it low
    State state_ = Off;
    int left_ = 0; // states of the cycle after T3, or of a cycle without the bus
    int reset_clocks_ = 0, idle_clocks_ = 0;
    bool ready_ = true, trap_edge_ = false, sod_ = false;
    std::uint8_t byte_ = 0;
    bool driving_ = false;
    std::uint16_t address_shown_ = 0;
    bool address_known_ = false;
    // ALE, IO/M, S0, S1, RD, WR, INTA, CLK, RESET OUT, SOD, HLDA
    bool shown_[11] = {false, false, false, false, true, true, true, false, true, false, false};
    bool floating_[11] = {};

    std::vector<std::int16_t> seen_ = std::vector<std::int16_t>(0x10000, -1); // memory as read or written
};

} // namespace

THESEUS_MODULE("8085a", I8085a, kPins)
