// The MC68000, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From Motorola's M68000 8-/16-/32-Bit Microprocessors User's Manual (ninth edition): section 5 for the bus,
// section 10 for the timing. The instructions and their bus cycles are in m68k_core.h.
//
// The bus is asynchronous. Each cycle has eight states, two for each period of CLK; S0 begins as CLK rises:
//
//   S0   FC0 to FC2; R/W high for a read
//   S1   the address on A1 to A23
//   S2   AS low; for a read UDS and LDS as the address and size say, and for a write R/W low
//   S3   a write puts its data on D0 to D15
//   S4   a write takes UDS and LDS low
//   S5   as CLK falls, DTACK, BERR and VPA are looked at: with none low, wait states follow, a clock each,
//        until one is
//   S7   as CLK falls, a read takes the data; AS, UDS and LDS go high
//
// A byte is on D8 to D15 at an even address and on D0 to D7 at an odd one; a byte written is put on both
// halves. VPA, even with DTACK low, makes the cycle one of the 6800 bus: VMA goes low while E is low, and the cycle
// ends as E falls. E is CLK divided by ten, high for four clocks. The interrupt acknowledge cycle has FC0 to
// FC2 high and the level on A1 to A3: the vector comes on D0 to D7 with DTACK, VPA asks for the autovector,
// and BERR makes it spurious. IPL0 to IPL2 are looked at as CLK falls, and a level is taken when two of them
// agree. BERR without DTACK ends the cycle with a bus error. RESET and HALT low together reset the chip, which
// starts again when they rise; HALT alone stops it between two bus cycles. The RESET instruction pulls RESET
// low for 124 clocks, and a double bus fault pulls HALT low. The grade gives the timing: 8, 10 or 12.5 MHz. The
// manual gives the delays as maximums: the other corners are estimates.
//
// Left out: the bus arbitration of BR, BG and BGACK, which is reported when BR goes low, and the rerun of a
// cycle that ends with both HALT and BERR low.
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "../disassemble/m68k.h"
#include "../m68k_core.h"
#include "theseus/module.h"

using namespace theseus;
using m68k::Cycle;

namespace {

enum Pin {
    A1 = 0, D0 = 23, AS = 39, UDS, LDS, RW, FC0, VMA = 46, E, BG, // outputs
    RESET, HALT,                                                // open drain, and inputs
    CLK, DTACK, BERR, VPA, IPL0, BR = IPL0 + 3, BGACK,
};
const char *const kPins[] = {
    "A1",  "A2",  "A3",  "A4",  "A5",  "A6",  "A7",  "A8",   "A9",    "A10",  "A11",  "A12",  "A13",
    "A14", "A15", "A16", "A17", "A18", "A19", "A20", "A21",  "A22",   "A23",  "D0",   "D1",   "D2",
    "D3",  "D4",  "D5",  "D6",  "D7",  "D8",  "D9",  "D10",  "D11",   "D12",  "D13",  "D14",  "D15",
    "AS",  "UDS", "LDS", "R/W", "FC0", "FC1", "FC2", "VMA",  "E",     "BG",   "RESET", "HALT", "CLK",
    "DTACK", "BERR", "VPA", "IPL0", "IPL1", "IPL2", "BR", "BGACK", "VCC1", "VCC2", "GND1", "GND2"};

// Section 10 of the manual, in nanoseconds. Delays are maximums; the others are minimums.
struct Timing {
    const char *grade;
    double cycle;                // 1, tcyc
    double address, fc;          // 6, tCLAV; 6A, tCHFCV
    double strobe, release;      // 9, tCHSL; 12, tCLSH
    double rw, data;             // 18 and 20, tCHRH and tCHRL; 23, tCLDO
    double off;                  // 7, tCHADZ: the data of a write let go
    double setup, input;         // 27, tDICL; 47, tASI
    double e;                    // 34, tCHEL and tCHEH: CLK to E
};
const Timing kTimings[] = {
    {"8", 125, 70, 70, 60, 70, 70, 70, 80, 15, 20, 55},
    {"10", 100, 60, 60, 55, 60, 60, 55, 70, 15, 20, 45},
    {"12", 80, 55, 55, 55, 50, 55, 55, 60, 15, 20, 35},
};
constexpr double kLongest = 250; // tcyc max of every grade

// The program as the chip has seen it on the bus, by pages, for the debugger.
class Seen {
  public:
    std::int16_t at(std::uint32_t a) const {
        const auto &p = pages_[a >> 12 & 0xfff];
        return p ? (*p)[a & 0xfff] : -1;
    }
    void set(std::uint32_t a, std::uint8_t v) {
        auto &p = pages_[a >> 12 & 0xfff];
        if (!p) {
            p = std::make_unique<std::array<std::int16_t, 4096>>();
            p->fill(-1);
        }
        (*p)[a & 0xfff] = v;
    }

  private:
    std::vector<std::unique_ptr<std::array<std::int16_t, 4096>>> pages_ =
        std::vector<std::unique_ptr<std::array<std::int16_t, 4096>>>(4096);
};

class Mc68000 : public Module, public CpuDebug {
  public:
    explicit Mc68000(const Params &p) {
        const std::string grade = p.str("grade", "8");
        for (const Timing &t : kTimings)
            if (grade == t.grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("mc68000: unknown grade '" + grade + "'");
        core_.context = this;
        core_.starting = [](m68k::Core &c, void *self) {
            return static_cast<Mc68000 *>(self)->stop_before(c.pc(), c.count);
        };
    }

    void start() override {
        const double scale = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        address_ = ns(t_->address * scale);
        fc_ = ns(t_->fc * scale);
        strobe_ = ns(t_->strobe * scale);
        release_ = ns(t_->release * scale);
        rw_ = ns(t_->rw * scale);
        data_ = ns(t_->data * scale);
        off_ = ns(t_->off * scale);
        e_delay_ = ns(t_->e * scale);
        // Unknown at power-up; the reset exception sets only the supervisor stack pointer, the PC and SR.
        for (std::uint32_t &r : core_.d)
            r = static_cast<std::uint32_t>(random());
        for (std::uint32_t &r : core_.a)
            r = static_cast<std::uint32_t>(random());
        core_.other_sp = static_cast<std::uint32_t>(random());
        fill_bus(A1, 23, Level::Z, 0);
        fill_bus(D0, 16, Level::Z, 0);
        for (int pin : {AS, UDS, LDS, RW, VMA, BG})
            out(pin, true, 0);
        fill_bus(FC0, 3, Level::Z, 0);
        out(E, false, 0);
        drive(RESET, Level::Z, 0);
        drive(HALT, Level::Z, 0);
        sensitive(CLK);
        sensitive(BR, Edge::Fall);
        for (int pin : {+DTACK, +BERR, +VPA, +IPL0, IPL0 + 1, IPL0 + 2, +RESET, +HALT, +BGACK}) { // read only at the
            sensitive(pin);                                                             // clock edges; attached,
            sensitive(pin, Edge::None);                                                 // so their nets are kept
        }
    }

    void on_change() override {
        if (changed(BR) && !bit(BR))
            warn("not-simulated", "bus arbitration is not simulated: the MC68000 keeps the bus");
        if (!changed(CLK))
            return;
        const bool high = bit(CLK);
        if (high == high_)
            return;
        high_ = high;
        if (high && rise_at_ >= 0) {
            require(now() - rise_at_, ns(t_->cycle), "clock-period", "CLK is faster than this grade allows");
            if (now() - rise_at_ > ns(kLongest))
                warn("clock-slow", "the clock period is longer than 250 ns");
        }
        if (high) {
            rise_at_ = now();
            e_clock();
            rise();
        } else
            fall();
    }

    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return core_.pc(); }
    std::uint64_t instructions() const override { return core_.count; }
    std::int64_t code(std::uint64_t a) const override { return a < 0x1000000 ? seen_.at(static_cast<std::uint32_t>(a)) : -1; }
    std::uint64_t code_size() const override { return 0x1000000; }
    std::vector<std::string> spaces() const override { return {"memory"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(m68k::text([this](std::uint32_t x) { return int(seen_.at(x)); }, static_cast<std::uint32_t>(a)),
                            {"jsr", "bsr", "trap", "trapv", "chk", "dbra", "dbt", "dbhi", "dbls", "dbcc", "dbcs",
                             "dbne", "dbeq", "dbvc", "dbvs", "dbpl", "dbmi", "dbge", "dblt", "dbgt", "dble", "stop"});
    }
    std::vector<RegisterView> registers() const override {
        std::vector<RegisterView> r;
        for (int i = 0; i < 8; i++)
            r.push_back({"D" + std::to_string(i), core_.d[i], 32});
        for (int i = 0; i < 7; i++)
            r.push_back({"A" + std::to_string(i), core_.a[i], 32});
        r.push_back({"USP", core_.usp(), 32});
        r.push_back({"SSP", core_.ssp(), 32});
        r.push_back({"PC", core_.pc(), 24});
        r.push_back({"SR", core_.sr, 16});
        return r;
    }

  private:
    enum State { Off, Bus, Idle, Waiting, Halted };

    void out(int pin, bool v, Time delay) { drive(pin, level(v), delay, Strength::Strong, DelayMode::Transport); }

    // E: low for six clocks, high for four, its edges after CLK rises.
    void e_clock() {
        e_count_ = (e_count_ + 1) % 10;
        if (e_count_ == 6 || e_count_ == 0) {
            e_high_ = e_count_ == 6;
            out(E, e_high_, e_delay_);
            if (!e_high_)
                e_fell_ = true;
        }
    }

    bool resetting() const { return !bit(RESET) && !bit(HALT) && !driving_reset_; }

    void rise() {
        if (resetting()) {
            if (state_ != Off) {
                state_ = Off;
                core_.end();
                float_all();
            }
            reset_clocks_++;
            return;
        }
        if (state_ == Off) {
            if (reset_clocks_ == 0) {
                if (!core_.running() && ++idle_clocks_ == 100)
                    warn("no-reset", "running for 100 clocks without RESET and HALT low since power-up; a real "
                                     "MC68000 would behave unpredictably");
                return;
            }
            if (reset_clocks_ < 10)
                warn("reset-short", "RESET and HALT were low together for less than ten clocks");
            reset_clocks_ = 0;
            core_.begin();
            begin_cycle();
            return;
        }
        phase_++;
        switch (state_) {
        case Bus: bus_rise(); break;
        case Idle:
            if (phase_ >= idle_end_)
                finish(0);
            break;
        case Waiting:
            if (core_.cycle.kind == Cycle::Halt)
                break;
            if (core_.pending()) // STOP ends with an interrupt
                finish(0);
            break;
        case Halted:
            if (bit(HALT))
                begin_cycle();
            break;
        default: break;
        }
    }

    void fall() {
        sample_interrupts();
        if (state_ == Off)
            return;
        phase_++;
        if (state_ == Bus)
            bus_fall();
    }

    void sample_interrupts() {
        const int level = 7 - static_cast<int>(bus(IPL0, 3) & 7);
        if (level == last_ipl_ && level != core_.ipl) {
            if (level == 7)
                core_.edge7();
            core_.ipl = level;
        }
        last_ipl_ = level;
    }

    // The next cycle the core asks for begins, as CLK rises.
    void begin_cycle() {
        const Cycle &c = core_.cycle;
        phase_ = 0;
        if (!bit(HALT) && !driving_halt_ && c.bus()) { // stopped between bus cycles
            state_ = Halted;
            return;
        }
        switch (c.kind) {
        case Cycle::Idle:
        case Cycle::Reset:
            state_ = Idle;
            idle_end_ = std::max(2 * c.clocks, 2);
            if (c.kind == Cycle::Reset) {
                drive(RESET, Level::Low, release_);
                driving_reset_ = true;
            }
            return;
        case Cycle::Stop: state_ = Waiting; return;
        case Cycle::Halt:
            state_ = Waiting;
            drive(HALT, Level::Low, release_);
            driving_halt_ = true;
            return;
        default: break;
        }
        state_ = Bus;
        ack_ = Ack::None;
        // S0: FC0 to FC2, and R/W high for a read. A write of TAS keeps the cycle of its read.
        if (c.kind != Cycle::TasWrite) {
            drive_bus(FC0, 3, c.fc, fc_);
            if (writing_data_) {
                fill_bus(D0, 16, Level::Z, off_);
                writing_data_ = false;
            }
            if (!c.writes() && rw_low_) {
                out(RW, true, rw_);
                rw_low_ = false;
            }
        }
        tas_wait_ = c.kind == Cycle::TasWrite ? 2 : 0; // S8 to S11: two clocks between the read and the write
    }

    bool upper() const { return !core_.cycle.byte || !(core_.cycle.address & 1); }
    bool lower() const { return !core_.cycle.byte || (core_.cycle.address & 1); }

    void bus_rise() {
        const Cycle &c = core_.cycle;
        if (tas_wait_) {
            if (--tas_wait_ == 0)
                phase_ = 0; // S0 of the write
            return;
        }
        switch (phase_) {
        case 2: // S2
            if (c.kind != Cycle::TasWrite)
                out(AS, false, strobe_);
            if (c.writes()) {
                out(RW, false, rw_);
                rw_low_ = true;
            } else {
                if (upper())
                    out(UDS, false, strobe_);
                if (lower())
                    out(LDS, false, strobe_);
            }
            break;
        case 4: // S4
            if (c.writes()) {
                if (upper())
                    out(UDS, false, strobe_);
                if (lower())
                    out(LDS, false, strobe_);
            }
            break;
        default: break;
        }
        if (ack_ == Ack::Vpa && !e_high_ && !vma_) { // the 6800 cycle: VMA low while E is low
            out(VMA, false, strobe_);
            vma_ = true;
            e_fell_ = false;
        }
    }

    void bus_fall() {
        const Cycle &c = core_.cycle;
        if (tas_wait_)
            return;
        switch (phase_) {
        case 1: // S1
            if (c.kind != Cycle::TasWrite)
                drive_bus(A1, 23, c.address >> 1, address_);
            break;
        case 3: // S3
            if (c.writes()) {
                const std::uint16_t v = c.byte ? static_cast<std::uint16_t>((c.data & 0xff) * 0x101) : c.data;
                drive_bus(D0, 16, v, data_);
                writing_data_ = true;
            }
            break;
        case 5: { // S5: DTACK, BERR, VPA
            if (ack_ == Ack::None) {
                for (int pin : {DTACK, BERR, VPA})
                    if (changed_at(pin) > 0 && !bit(pin))
                        require(now() - changed_at(pin), ns(t_->input), "input-setup",
                                "DTACK, BERR or VPA changed too close to CLK falling");
                if (!bit(VPA)) // VPA wins over DTACK, so a board may tie DTACK low
                    ack_ = Ack::Vpa;
                else if (!bit(DTACK))
                    ack_ = Ack::Dtack;
                else if (!bit(BERR))
                    ack_ = Ack::Berr;
            }
            if (ack_ == Ack::Vpa) { // the data is taken in the last clock of E high; the cycle ends after E falls
                if (vma_ && e_high_ && e_count_ == 9 && !latched_) {
                    latch();
                    latched_ = true;
                }
                if (!(latched_ && e_fell_)) {
                    phase_ = 3;
                    break;
                }
                phase_ = 7;
                end_cycle();
                break;
            }
            if (ack_ == Ack::None)
                phase_ = 3; // a wait state: S4 again at the next rise
            break;
        }
        case 7: end_cycle(); break; // S7
        default: break;
        }
    }

    // S7: a read takes the data; the strobes go high.
    void latch() {
        const Cycle &c = core_.cycle;
        word_ = 0;
        if (!c.reads() || ack_ == Ack::Berr)
            return;
        if (c.kind == Cycle::Acknowledge && ack_ == Ack::Vpa) {
            word_ = static_cast<std::uint16_t>(24 + ((c.address >> 1) & 7));
            return;
        }
        // A byte, and the vector of an interrupt, come on the half of the bus that its strobe selects; the other
        // half may float.
        const int first = c.byte && !(c.address & 1) ? D0 + 8 : D0;
        word_ = static_cast<std::uint16_t>(sample(first, c.byte ? 8 : 16, ns(t_->setup), "read-setup",
                                                  "data was not stable when the MC68000 read it"));
    }

    void end_cycle() {
        const Cycle c = core_.cycle;
        if (!latched_)
            latch();
        latched_ = false;
        const std::uint16_t word = word_;
        if (c.kind != Cycle::Tas)
            out(AS, true, release_);
        if (upper())
            out(UDS, true, release_);
        if (lower())
            out(LDS, true, release_);
        if (vma_) {
            out(VMA, true, release_);
            vma_ = false;
        }
        if (ack_ == Ack::Berr) {
            phase_ = 0;
            state_ = Idle; // the core goes on at the next rise
            berr_ = true;
            idle_end_ = 1;
            return;
        }
        note(c, word);
        state_ = Idle;
        idle_end_ = 1; // the next cycle begins at the next rise
        phase_ = 0;
        pending_word_ = true;
    }

    // What the debugger sees: the program as read, and the data reads and writes for the watchpoints.
    void note(const Cycle &c, std::uint16_t word) {
        if (c.kind == Cycle::Acknowledge)
            return;
        const std::uint16_t v = c.writes() ? c.data : word;
        if (c.byte)
            seen_.set(c.address, static_cast<std::uint8_t>(v));
        else {
            seen_.set(c.address, static_cast<std::uint8_t>(v >> 8));
            seen_.set(c.address + 1, static_cast<std::uint8_t>(v));
        }
        if ((c.fc & 3) == 1)
            touching(0, c.address, c.byte ? 1 : 2, c.writes(), c.byte ? v & 0xff : v);
    }

    // The cycle has ended: the core goes on.
    void finish(std::uint16_t word) {
        if (driving_reset_) {
            drive(RESET, Level::Z, release_);
            driving_reset_ = false;
        }
        if (pending_word_) {
            word = word_;
            pending_word_ = false;
        }
        if (berr_) {
            berr_ = false;
            core_.bus_error();
        } else
            core_.next(word);
        begin_cycle();
    }

    void float_all() {
        fill_bus(A1, 23, Level::Z, off_);
        if (writing_data_)
            fill_bus(D0, 16, Level::Z, off_);
        writing_data_ = false;
        for (int pin : {AS, UDS, LDS, RW, VMA})
            out(pin, true, release_);
        rw_low_ = vma_ = false;
        fill_bus(FC0, 3, Level::Z, off_);
        if (driving_halt_)
            drive(HALT, Level::Z, release_);
        if (driving_reset_)
            drive(RESET, Level::Z, release_);
        driving_halt_ = driving_reset_ = false;
        pending_word_ = berr_ = latched_ = false;
    }

    enum class Ack { None, Dtack, Berr, Vpa };

    m68k::Core core_;
    const Timing *t_ = nullptr;
    Time address_ = 0, fc_ = 0, strobe_ = 0, release_ = 0, rw_ = 0, data_ = 0, off_ = 0, e_delay_ = 0;
    Time rise_at_ = -1;
    bool high_ = false;
    State state_ = Off;
    int phase_ = 0, idle_end_ = 0, tas_wait_ = 0;
    int reset_clocks_ = 0, idle_clocks_ = 0;
    Ack ack_ = Ack::None;
    bool rw_low_ = false, writing_data_ = false, vma_ = false;
    bool driving_reset_ = false, driving_halt_ = false;
    bool pending_word_ = false, berr_ = false, latched_ = false;
    std::uint16_t word_ = 0; // the last read
    int e_count_ = 0;
    bool e_high_ = false, e_fell_ = false;
    int last_ipl_ = 0;
    Seen seen_;
};

} // namespace

THESEUS_MODULE("mc68000", Mc68000, kPins)
