// The 6507, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the MCS6500 microcomputer family hardware manual and the MCS6500 datasheet (MOS Technology, 1976): the
// pins of the 6507 (A0 to A12, no IRQ, NMI, SYNC or SO), the clocks, and the AC characteristics of the 1 MHz and
// 2 MHz parts. The instructions and their bus cycles are in m6502_core.h.
//
// PHI2 follows PHI0, a little later. Each cycle starts at the falling edge of PHI0: the address and RW change at
// most tADS later and stay at least tHA. A read takes the data bus at the next falling edge, after tDSU of setup;
// a write drives it from tMDS after the rising edge to tHW after the falling one. RDY is looked at on the falling
// edge, with tRS of setup: while it is low a read is done again, but a write goes on, so that the CPU stops at
// the first read after RDY went low. RES low for two clocks or more, then high, starts the reset sequence of
// seven cycles, then the vector at FFFC. A13 to A15 are inside the chip; the address it puts out drops them.
//
// The datasheet gives the delays as maximums: the other corners are estimates, and so is the delay of PHI2.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "../m6502_core.h"
#include "theseus/module.h"

using namespace theseus;
using m6502::Cycle;

namespace {

enum Pin { A0 = 0, D0 = 13, RW = 21, PHI0, PHI2, RES, RDY, VCC, VSS };
const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9",  "A10", "A11", "A12",
                             "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "RW", "PHI0", "PHI2", "RES", "RDY",
                             "VCC", "VSS"};

// In nanoseconds. Delays are maximums; the others are minimums.
struct Timing {
    double cycle, high, low;         // tCYC, and PHI0 high and low
    double address, hold;            // tADS, tHA
    double data_out, data_hold;      // tMDS, tHW
    double data_setup, ready_setup;  // tDSU, tRS
};
const Timing kOneMhz = {1000, 430, 430, 300, 30, 200, 10, 100, 200};
const Timing kTwoMhz = {500, 215, 215, 140, 30, 100, 10, 50, 100};
constexpr double kClockOut = 20; // PHI2 after PHI0, an estimate

class M6507 : public Module, public CpuDebug {
  public:
    explicit M6507(const Params &p) : t_(p.str("grade", "1MHz") == "2MHz" ? &kTwoMhz : &kOneMhz) {}

    void start() override {
        const double scale = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        address_ = ns(std::max(t_->hold, t_->address * scale));
        data_out_ = ns(std::max(t_->data_hold, t_->data_out * scale));
        data_hold_ = ns(kClockOut + t_->data_hold); // tHW counts from the fall of PHI2
        // Unknown at power-up; a reset sets only I.
        core_.a = static_cast<std::uint8_t>(random());
        core_.x = static_cast<std::uint8_t>(random());
        core_.y = static_cast<std::uint8_t>(random());
        core_.s = static_cast<std::uint8_t>(random());
        core_.p = static_cast<std::uint8_t>(random() | m6502::UF | m6502::BF);
        drive_bus(A0, 13, 0, 0); // driven from power-up, with whatever the chip begins with
        out(RW, true, 0);
        shown_ = true;
        drive(PHI2, bit(PHI0), 0);
        sensitive(PHI0);
    }

    void on_change() override {
        const Level clock = in(PHI0);
        if (clock == Level::High) {
            if (rose_ >= 0)
                require(now() - rose_, ns(t_->cycle), "clock-period", "clock is faster than the grade allows");
            if (fell_ >= 0)
                require(now() - fell_, ns(t_->low), "clock-low", "clock low time is too short");
            rose_ = now();
            out(PHI2, true, ns(kClockOut));
            rise();
        } else if (clock == Level::Low) {
            if (rose_ >= 0)
                require(now() - rose_, ns(t_->high), "clock-high", "clock high time is too short");
            fell_ = now();
            out(PHI2, false, ns(kClockOut));
            fall();
        }
    }

    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return core_.at & 0x1fff; }
    std::uint64_t instructions() const override { return core_.count; }
    std::int64_t code(std::uint64_t a) const override { return seen_[a & 0x1fff]; }
    std::vector<std::string> spaces() const override { return {"memory"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(
            m6502::text([this](std::uint16_t x) { return int(seen_[x & 0x1fff]); }, static_cast<std::uint16_t>(a)),
            {"jsr"});
    }
    std::vector<RegisterView> registers() const override {
        return {{"PC", core_.at & 0x1fffu, 16}, {"A", core_.a, 8}, {"X", core_.x, 8},
                {"Y", core_.y, 8},    {"S", core_.s, 8}, {"P", core_.p, 8}};
    }

  private:
    void out(int pin, bool v, Time delay) { drive(pin, level(v), delay, Strength::Strong, DelayMode::Transport); }

    void rise() {
        const Cycle &c = core_.cycle;
        if (core_.running() && !resetting_ && c.write && !writing_) {
            writing_ = true;
            drive_bus(D0, 8, c.data, data_out_);
        }
    }

    void fall() {
        if (!bit(RES)) {
            if (!resetting_) { // what the CPU was doing ends here
                resetting_ = true;
                reset_clocks_ = 0;
                core_.end();
                release_data();
                set_outputs(core_.cycle.address, true);
            }
            reset_clocks_++;
            return;
        }
        if (resetting_) {
            resetting_ = false;
            if (reset_clocks_ < 2)
                warn("reset-short", "RES was low for less than two clocks");
            seen_reset_ = true;
            core_.begin();
            begin_cycle();
            return;
        }
        if (!core_.running()) {
            if (!seen_reset_ && ++idle_clocks_ == 100)
                warn("no-reset", "running for 100 clocks without a reset since power-up; a real 6507 would behave unpredictably");
            return;
        }

        const Cycle c = core_.cycle;
        if (!c.write) {
            if (changed_at(RDY) > 0)
                require(now() - changed_at(RDY), ns(t_->ready_setup), "rdy-setup", "RDY changed too close to the falling clock edge");
            if (!bit(RDY))
                return; // the read is done again
        }
        std::uint8_t byte = 0;
        const std::uint16_t address = c.address & 0x1fff;
        if (c.write) {
            if (c.use != Cycle::Dummy)
                seen_[address] = c.data;
            if (c.use == Cycle::Data)
                touching(0, address, 1, true, c.data);
        } else {
            byte = c.use == Cycle::Dummy // nothing comes of it
                       ? static_cast<std::uint8_t>(bus(D0, 8))
                       : static_cast<std::uint8_t>(sample(D0, 8, ns(t_->data_setup), "read-setup",
                                                          "memory data was not stable when the CPU read it"));
            if (c.use != Cycle::Dummy)
                seen_[address] = byte;
            if (c.use == Cycle::Data)
                touching(0, address, 1, false, byte);
        }
        release_data();
        core_.next(byte);
        begin_cycle();
    }

    // The outputs of the cycle the core asks for now.
    void begin_cycle() {
        const Cycle &c = core_.cycle;
        set_outputs(c.address, !c.write);
        if (c.sync && c.first) // the instruction before is complete, and this one has not begun
            starting(core_.at & 0x1fff, core_.count);
    }
    void set_outputs(std::uint16_t address, bool read) {
        address &= 0x1fff;
        if (address != shown_address_ || !shown_)
            drive_bus(A0, 13, address, address_);
        if (read != shown_read_ || !shown_)
            out(RW, read, address_);
        shown_address_ = address, shown_read_ = read, shown_ = true;
    }
    void release_data() {
        if (writing_)
            fill_bus(D0, 8, Level::Z, data_hold_);
        writing_ = false;
    }

    m6502::Core core_;
    const Timing *t_;
    Time address_ = 0, data_out_ = 0, data_hold_ = 0;
    Time rose_ = -1, fell_ = -1;

    bool resetting_ = false, seen_reset_ = false;
    int reset_clocks_ = 0, idle_clocks_ = 0;
    bool writing_ = false; // the data bus is driven
    std::uint16_t shown_address_ = 0;
    bool shown_read_ = true, shown_ = false;

    std::vector<std::int16_t> seen_ = std::vector<std::int16_t>(0x2000, -1); // memory as read or written
};

} // namespace

THESEUS_MODULE("6507", M6507, kPins)
