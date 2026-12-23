// The Z80, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: Zilog Z80 CPU User Manual (UM0080), Zilog 1989 Z80 Family Data Book (Z84C00 AC characteristics),
// "The Undocumented Z80 Documented" by Sean Young, and the MEMPTR notes of boo_boo and Vladimir Kladov.
//
// The instructions are one coroutine. Each co_await asks for a machine cycle: an opcode fetch, a memory or I/O
// read or write, an interrupt acknowledge, or clocks without the bus. The coroutine goes on when the cycle has
// ended, at the rising edge that would begin the next one, with the byte that was read. The pins are driven by
// the cycle, clock by clock, as in the timing diagrams of the manual:
//
//   fetch    T1 T2 T3 T4         address and M1 at T1, MREQ and RD from the fall of T1, opcode taken at the rise
//                                of T3; T3 and T4 refresh with I and R on the address bus
//   read     T1 T2 T3            MREQ and RD from the fall of T1 to the fall of T3, where the byte is taken
//   write    T1 T2 T3            data from the fall of T1, WR from the fall of T2 to the fall of T3
//   I/O      T1 T2 TW* T3        IORQ with RD or WR from the rise of T2; one wait state of its own
//   INTA     T1 T2 TW* TW* T3 T4 M1 at T1, IORQ from the fall of the first TW*, vector taken at the rise of T3
//
// WAIT is looked at on the falling edge of T2, or of the last TW* of I/O and INTA cycles, and of every wait state
// it adds. INT and BUSRQ are looked at on the rising edge of the last clock of an instruction or a machine cycle;
// NMI is latched on its falling edge. During clocks without the bus the address bus keeps what it had.
//
// Left out: the special reset by a short RESET pulse during T2, the slip of LD A,I and LD A,R when an interrupt
// comes, the flags of interrupted block repeats, and instructions after the first byte of an IM 0 acknowledge,
// which come from memory.
#include <bit>
#include <coroutine>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../disassemble/z80.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin { A0 = 0, D0 = 16, CLK = 24, M1, MREQ, IORQ, RD, WR, RFSH, HALT, WAIT, INT, NMI, RESET, BUSRQ, BUSAK, VCC, GND };
const char *const kPins[] = {"A0",  "A1",   "A2",   "A3",   "A4",  "A5",    "A6",   "A7",    "A8",   "A9",
                             "A10", "A11",  "A12",  "A13",  "A14", "A15",   "D0",   "D1",    "D2",   "D3",
                             "D4",  "D5",   "D6",   "D7",   "CLK", "M1",    "MREQ", "IORQ",  "RD",   "WR",
                             "RFSH", "HALT", "WAIT", "INT", "NMI", "RESET", "BUSRQ", "BUSAK", "VCC", "GND"};

// Zilog 1989 Z80 Family Data Book, "AC Characteristics (Z84C00/CMOS Z80 CPU)", in nanoseconds. Delays are
// maximums; setup times and pulse widths are minimums.
struct Timing {
    const char *grade;
    double cycle, clk_high, clk_low;
    double addr, mreq_fall, mreq_rise, rd_fall_cf, rd_rise, m1, rfsh_fall, rfsh_rise, rd_fall_cr;
    double iorq_fall_cr, iorq_fall_cf, iorq_rise, wr_fall_cf, wr_fall_cr, wr_rise, halt, busak_fall, busak_rise;
    double data_z, ctrl_z, addr_z, data_out;
    double su_fetch, su_read, su_wait, su_int, su_busrq, su_reset;
};
const Timing kTimings[] = {
    {"4", 250, 110, 110, 110, 85, 85, 95, 85, 100, 130, 120, 85, 75, 85, 85, 80, 65, 80, 300, 100, 100, 90, 80, 90, 150,
     35, 50, 70, 80, 50, 60},
    {"6", 162, 65, 65, 90, 70, 70, 80, 70, 80, 110, 100, 70, 65, 70, 70, 70, 60, 70, 260, 90, 90, 80, 70, 80, 130, 30,
     40, 60, 70, 50, 60},
    {"8", 125, 55, 55, 80, 60, 60, 70, 60, 70, 95, 85, 60, 55, 60, 60, 60, 55, 60, 225, 80, 80, 70, 60, 70, 115, 30, 30,
     50, 55, 40, 45},
    {"10", 100, 42, 42, 65, 55, 55, 65, 55, 65, 80, 80, 55, 50, 55, 55, 55, 50, 55, 90, 75, 75, 65, 60, 65, 110, 25, 25,
     25, 50, 30, 40},
};

enum : std::uint8_t { CF = 1, NF = 2, PF = 4, XF = 8, HF = 16, YF = 32, ZF = 64, SF = 128 };

bool parity(unsigned v) { return !(std::popcount(v & 0xff) & 1); }
// Sign, zero, and the two bits that copy bits 5 and 3 of the result.
std::uint8_t szxy(std::uint8_t v) { return (v & (SF | YF | XF)) | (v ? 0 : ZF); }
std::uint8_t szxyp(std::uint8_t v) { return szxy(v) | (parity(v) ? PF : 0); }

// The coroutine of the instructions. It never ends; a reset makes a new one.
struct Program {
    struct promise_type {
        Program get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::terminate(); }
    };
    std::coroutine_handle<promise_type> handle;
};

class Z80 : public Module, public CpuDebug {
  public:
    explicit Z80(const Params &p) {
        const std::string grade = p.str("grade", "8");
        for (const Timing &t : kTimings)
            if (grade == t.grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("z80: unknown speed grade '" + grade + "'");
        const std::string producer = p.str("producer", "zilog");
        producer_ = producer == "zilog" ? 0 : producer == "nec" ? 1 : producer == "st" ? 2 : -1;
        if (producer_ < 0)
            throw std::runtime_error("z80: unknown producer '" + producer + "'");
        cmos_ = p.flag("cmos", true);
        if (const std::string bus = p.str("bus", "pins"); bus == "direct")
            known_.resize(0x10000);
        else if (bus != "pins")
            throw std::runtime_error("z80: unknown bus '" + bus + "'");
    }
    ~Z80() override {
        if (program_.handle)
            program_.handle.destroy();
    }

    void start() override {
        // The datasheet gives maximums only. Typical and minimum delays are estimates.
        const double scale = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        // Delays in picoseconds for this corner, from `addr` to `data_out`, which follow each other.
        ps_ = *t_;
        for (double *x = &ps_.addr; x <= &ps_.data_out; x++)
            *x = static_cast<double>(ns(*x * scale));
        cycle_min_ = ns(t_->cycle), high_min_ = ns(t_->clk_high), low_min_ = ns(t_->clk_low);
        scramble();
        for (int pin : {M1, MREQ, IORQ, RD, WR, RFSH, HALT, BUSAK})
            drive(pin, true, 0);
        sensitive(CLK);
        sensitive(NMI, Edge::Fall);
    }

    void on_change() override {
        if (changed(NMI))
            nmi_ = true;
        if (!changed(CLK))
            return;
        const Level clk = in(CLK);
        if (clk == Level::High) {
            if (rose_ >= 0)
                require(now() - rose_, cycle_min_, "clock-period", "clock is faster than this speed grade allows");
            if (fell_ >= 0)
                require(now() - fell_, low_min_, "clock-low", "clock low time is too short");
            rose_ = now();
            rise();
        } else if (clk == Level::Low && rose_ >= 0) {
            require(now() - rose_, high_min_, "clock-high", "clock high time is too short");
            fell_ = now();
            fall();
        }
    }

    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return at_; }
    std::uint64_t instructions() const override { return count_; }
    std::int64_t code(std::uint64_t a) const override { return a < 0x10000 ? seen_[a] : -1; }
    // Memory read and written by instructions, operands included, and the I/O ports by the low byte of their address.
    std::vector<std::string> spaces() const override { return {"memory", "I/O"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(z80_text([this](std::uint16_t x) { return int(seen_[x]); }, static_cast<std::uint16_t>(a)),
                            {"call", "rst", "ldir", "lddr", "cpir", "cpdr", "inir", "indr", "otir", "otdr"});
    }
    std::vector<RegisterView> registers() const override {
        return {{"PC", at_, 16},
                {"SP", sp_, 16},
                {"AF", word(a_, f_), 16},
                {"BC", word(b_, c_), 16},
                {"DE", word(d_, e_), 16},
                {"HL", word(h_, l_), 16},
                {"IX", ix_, 16},
                {"IY", iy_, 16},
                {"AF'", word(alt_[6], alt_[7]), 16},
                {"BC'", word(alt_[0], alt_[1]), 16},
                {"DE'", word(alt_[2], alt_[3]), 16},
                {"HL'", word(alt_[4], alt_[5]), 16},
                {"I", i_, 8},
                {"R", r_, 8},
                {"IFF1", iff1_, 1},
                {"IM", static_cast<std::uint64_t>(im_), 2}};
    }

  private:
    // ---------------------------------------------------------------- machine cycles

    enum class Kind : std::uint8_t {
        Fetch,  // opcode fetch
        Ack,    // interrupt acknowledge
        Read,
        Write,
        In,
        Out,
        Idle,   // clocks without the bus, a machine cycle of their own
        Extend, // clocks without the bus that lengthen the cycle before, so the bus cannot be given away
    };
    struct Cycle {
        Kind kind = Kind::Idle;
        std::uint16_t address = 0;
        std::uint8_t data = 0;
        std::uint8_t clocks = 1; // of Idle and Extend
        bool main = false;       // an opcode of the main table, which may be HALT
        bool quiet = false;      // a fetch whose byte is not used: HALT and NMI
        bool first = false;      // the first byte of an instruction
        const std::uint8_t *byte = nullptr; // where a read finds its byte without the pins
        bool hidden = false;     // the pins stay as they are
    };
    int phases(const Cycle &c) const {
        switch (c.kind) {
        case Kind::Fetch: return 4;
        case Kind::Ack: return 6;
        case Kind::Read:
        case Kind::Write: return 3;
        case Kind::In:
        case Kind::Out: return 4;
        default: return c.clocks;
        }
    }
    // The phase whose falling edge looks at WAIT, or -1.
    static int wait_point(Kind k) {
        return k == Kind::Fetch || k == Kind::Read || k == Kind::Write ? 1 : k == Kind::In || k == Kind::Out ? 2 : k == Kind::Ack ? 3 : -1;
    }

    struct Await {
        Z80 *z;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<>) const noexcept {}
        std::uint8_t await_resume() const noexcept { return z->data_; }
    };
    Await ask(Cycle c) {
        next_ = c;
        return {this};
    }
    Await fetch(bool main) {
        Cycle c{Kind::Fetch, pc_++};
        c.main = main;
        return ask(c);
    }
    Await read(std::uint16_t a) { return ask({Kind::Read, a}); }
    Await write(std::uint16_t a, std::uint8_t v) { return ask({Kind::Write, a, v}); }
    Await input(std::uint16_t a) { return ask({Kind::In, a}); }
    Await output(std::uint16_t a, std::uint8_t v) { return ask({Kind::Out, a, v}); }
    Await idle(int n) { return ask({Kind::Idle, 0, 0, static_cast<std::uint8_t>(n)}); }
    Await extend(int n) { return ask({Kind::Extend, 0, 0, static_cast<std::uint8_t>(n)}); }

    static Time delay(double picoseconds) { return static_cast<Time>(picoseconds); }
    void out(int pin, bool v, double picoseconds) {
        drive(pin, level(v), delay(picoseconds), Strength::Strong, DelayMode::Transport);
    }

    void rise() {
        // RESET counts after three clocks, and the CPU starts three clocks after it ends.
        if (!bit(RESET)) {
            if (!resetting_) {
                if (reset_count_ == 2)
                    resetting_ = true;
                else
                    reset_count_++;
            }
        } else if (resetting_) {
            if (reset_count_ > 0) {
                reset_count_--;
            } else {
                resetting_ = false;
                begin();
                int_ = !bit(INT);
                busrq_ = !bit(BUSRQ);
                return;
            }
        } else {
            reset_count_ = 0;
        }
        if (resetting_) {
            if (!floating_) { // address and data float, the control outputs go inactive
                for (int pin : {M1, MREQ, IORQ, RD, WR, RFSH, HALT, BUSAK})
                    out(pin, true, ps_.m1);
                fill_bus(A0, 16, Level::Z, delay(ps_.addr_z));
                fill_bus(D0, 8, Level::Z, delay(ps_.data_z));
                floating_ = true;
            }
            return;
        }
        if (!program_.handle) {
            if (++idle_clocks_ == 100)
                warn("no-reset", "running for 100 clocks without a RESET since power-up; a real Z80 would behave unpredictably");
            return;
        }

        if (released_) {
            if (busrq_) {
                int_ = !bit(INT);
                busrq_ = !bit(BUSRQ);
                return;
            }
            released_ = false;
            if (!known_.empty())
                forget();
            begin_cycle();
        } else if (hold_) {
            waiting_ = true; // another wait state
        } else if (phase_ + 1 < phases(cycle_)) {
            phase_++;
            waiting_ = false;
            rise_actions();
        } else {
            // The machine cycle is over: the instructions go on and say what comes next.
            const bool grant = busrq_;
            next_ = {};
            program_.handle.resume();
            if (grant && next_.kind != Kind::Extend) {
                cycle_ = next_;
                released_ = true;
                out(BUSAK, false, ps_.busak_fall);
                for (int pin : {MREQ, IORQ, RD, WR})
                    drive(pin, Level::Z, delay(ps_.ctrl_z), Strength::Strong, DelayMode::Transport);
                fill_bus(A0, 16, Level::Z, delay(ps_.addr_z));
                fill_bus(D0, 8, Level::Z, delay(ps_.data_z));
                data_out_ = false;
                floating_ = true;
                if (refreshing_) {
                    out(RFSH, true, ps_.rfsh_rise);
                    refreshing_ = false;
                }
            } else {
                cycle_ = next_;
                begin_cycle();
            }
        }
        int_ = !bit(INT);
        busrq_ = !bit(BUSRQ);
    }

    // ---- direct reads
    //
    // The first read of an address goes over the pins, and the simulator tells which byte of which memory answered.
    // Later reads take that byte in the same clocks. All other cycles use the pins, and so do the opcodes that begin
    // with ED: the peripherals of the family wait for RETI on the bus. What is known is forgotten when something may
    // have selected other memories: I/O writes, writes that reach no RAM, switches and supplies. Because a circuit
    // may find other ways, it is also forgotten every 10 ms.

    struct Known {
        const std::uint8_t *byte = nullptr;
        std::uint32_t age = 0; // right while it is the same as age_
    };
    void forget() {
        if (++age_ == 0) {
            std::fill(known_.begin(), known_.end(), Known{});
            age_ = 1;
        }
        forget_at_ = now() + 10 * kMs;
    }
    void hide(Cycle &c) {
        const bool prefixed = std::exchange(prefixed_, false);
        if (c.kind == Kind::Fetch && c.quiet) { // HALT: the byte does not matter
            c.hidden = !nmi_;
            return;
        }
        if (c.kind != Kind::Fetch && c.kind != Kind::Read)
            return;
        if (now() >= forget_at_ || (version_ && *version_ != version_seen_))
            forget();
        const Known &k = known_[c.address];
        if (k.age != age_ || prefixed)
            return;
        if (c.kind == Kind::Fetch && *k.byte == 0xed) {
            prefixed_ = true;
            return;
        }
        c.byte = k.byte;
        c.data = *k.byte;
        c.hidden = true;
    }
    // As late as the pins would, because the write before may still be on its way.
    std::uint8_t stored(const Cycle &c) const { return *version_ == version_seen_ ? *c.byte : c.data; }
    // At the end of a read over the pins, when its byte has just been taken.
    void learn(const Cycle &c) {
        if (known_.empty())
            return;
        if (c.kind == Kind::Fetch && data_ == 0xed)
            prefixed_ = true;
        if (waited_) // a memory that asks for wait states gets them each time
            return;
        const StoredByte s = stored_byte(D0, false);
        if (!s.byte || *s.byte != data_)
            return;
        version_ = s.version;
        if (*version_ != version_seen_) {
            forget();
            version_seen_ = *version_;
        }
        known_[c.address] = {s.byte, age_};
    }

    void begin_cycle() {
        if (!known_.empty())
            hide(cycle_);
        waited_ = false;
        phase_ = 0;
        waiting_ = hold_ = false;
        if (floating_) { // after a reset or a bus request
            for (int pin : {MREQ, IORQ, RD, WR})
                drive(pin, Level::High, delay(ps_.ctrl_z), Strength::Strong, DelayMode::Transport);
            floating_ = false;
        }
        if (refreshing_) {
            out(RFSH, true, ps_.rfsh_rise);
            refreshing_ = false;
        }
        if (data_out_) {
            fill_bus(D0, 8, Level::Z, delay(ps_.data_z));
            data_out_ = false;
        }
        rise_actions();
    }

    void rise_actions() {
        const Cycle &c = cycle_;
        switch (c.kind) {
        case Kind::Fetch:
        case Kind::Ack: {
            const int refresh = c.kind == Kind::Fetch ? 2 : 4;
            if (c.hidden) {
                if (phase_ != refresh)
                    break;
                if (c.byte)
                    seen_[c.address] = data_ = stored(c);
                if (c.first) {
                    at_ = c.address;
                    starting(at_, ++count_);
                }
                r_ = (r_ & 0x80) | ((r_ + 1) & 0x7f);
            } else if (phase_ == 0) {
                drive_bus(A0, 16, c.address, delay(ps_.addr));
                out(M1, false, ps_.m1);
            } else if (phase_ == refresh) {
                if (c.kind == Kind::Ack)
                    data_ = static_cast<std::uint8_t>(sample(D0, 8, ns(t_->su_fetch), "intack-setup",
                                                             "interrupt vector was not stable when the CPU read it"));
                else if (!c.quiet)
                    data_ = static_cast<std::uint8_t>(
                        sample(D0, 8, ns(t_->su_fetch), "fetch-setup", "opcode was not stable when the CPU read it"));
                if (!c.quiet) {
                    seen_[c.address] = data_;
                    if (c.kind == Kind::Fetch)
                        learn(c);
                }
                if (c.first) { // the instruction before is complete, and this one has not begun
                    at_ = c.address;
                    starting(at_, ++count_);
                }
                out(M1, true, ps_.m1);
                out(RFSH, false, ps_.rfsh_fall);
                refreshing_ = true;
                drive_bus(A0, 16, word(i_, r_), delay(ps_.addr));
                r_ = (r_ & 0x80) | ((r_ + 1) & 0x7f);
                if (c.kind == Kind::Fetch) {
                    out(MREQ, true, ps_.mreq_rise);
                    out(RD, true, ps_.rd_rise);
                } else {
                    out(IORQ, true, ps_.iorq_rise);
                }
            }
            break;
        }
        case Kind::Read:
        case Kind::Write:
            if (phase_ == 0 && !c.hidden)
                drive_bus(A0, 16, c.address, delay(ps_.addr));
            break;
        case Kind::In:
        case Kind::Out:
            if (phase_ == 0) {
                drive_bus(A0, 16, c.address, delay(ps_.addr));
            } else if (phase_ == 1) {
                out(IORQ, false, ps_.iorq_fall_cr);
                if (c.kind == Kind::In)
                    out(RD, false, ps_.rd_fall_cr);
                else
                    out(WR, false, ps_.wr_fall_cr);
            }
            break;
        default:
            break;
        }
    }

    void fall() {
        if (resetting_ || !program_.handle)
            return;
        if (released_) {
            if (!busrq_)
                out(BUSAK, true, ps_.busak_rise);
            return;
        }
        const Cycle &c = cycle_;
        if (c.hidden) {
            if (c.kind == Kind::Read && phase_ == 2) {
                seen_[c.address] = data_ = stored(c);
                touching(0, c.address, 1, false, data_);
            } else if (c.kind == Kind::Fetch && phase_ == 3) {
                halt_pin(c);
            }
            return;
        }
        if (phase_ == wait_point(c.kind)) {
            require(now() - changed_at(WAIT), ns(t_->su_wait), "wait-setup", "WAIT changed too close to the falling clock edge");
            hold_ = !bit(WAIT);
            waited_ |= hold_;
        }
        if (waiting_)
            return;
        switch (c.kind) {
        case Kind::Fetch:
            if (phase_ == 0) {
                out(MREQ, false, ps_.mreq_fall);
                out(RD, false, ps_.rd_fall_cf);
            } else if (phase_ == 2) {
                out(MREQ, false, ps_.mreq_fall); // refresh
            } else if (phase_ == 3) {
                out(MREQ, true, ps_.mreq_rise);
                halt_pin(c);
            }
            break;
        case Kind::Ack:
            if (phase_ == 2)
                out(IORQ, false, ps_.iorq_fall_cf);
            else if (phase_ == 4)
                out(MREQ, false, ps_.mreq_fall);
            else if (phase_ == 5)
                out(MREQ, true, ps_.mreq_rise);
            break;
        case Kind::Read:
            if (phase_ == 0) {
                out(MREQ, false, ps_.mreq_fall);
                out(RD, false, ps_.rd_fall_cf);
            } else if (phase_ == 2) {
                data_ = static_cast<std::uint8_t>(
                    sample(D0, 8, ns(t_->su_read), "read-setup", "memory data was not stable when the CPU read it"));
                seen_[c.address] = data_;
                learn(c);
                touching(0, c.address, 1, false, data_);
                out(MREQ, true, ps_.mreq_rise);
                out(RD, true, ps_.rd_rise);
            }
            break;
        case Kind::Write:
            if (phase_ == 0) {
                out(MREQ, false, ps_.mreq_fall);
                drive_bus(D0, 8, c.data, delay(ps_.data_out));
                data_out_ = true;
                seen_[c.address] = c.data;
                touching(0, c.address, 1, true, c.data);
            } else if (phase_ == 1) {
                out(WR, false, ps_.wr_fall_cf);
            } else if (phase_ == 2) {
                if (!known_.empty() && !stored_byte(D0, true).byte)
                    forget();
                out(MREQ, true, ps_.mreq_rise);
                out(WR, true, ps_.wr_rise);
            }
            break;
        case Kind::In:
            if (phase_ == 3) {
                data_ = static_cast<std::uint8_t>(
                    sample(D0, 8, ns(t_->su_read), "io-setup", "I/O data was not stable when the CPU read it"));
                touching(1, c.address & 0xff, 1, false, data_);
                out(IORQ, true, ps_.iorq_rise);
                out(RD, true, ps_.rd_rise);
            }
            break;
        case Kind::Out:
            if (phase_ == 0) {
                drive_bus(D0, 8, c.data, delay(ps_.data_out));
                data_out_ = true;
                touching(1, c.address & 0xff, 1, true, c.data);
            } else if (phase_ == 3) {
                if (!known_.empty())
                    forget();
                out(IORQ, true, ps_.iorq_rise);
                out(WR, true, ps_.wr_rise);
            }
            break;
        default:
            break;
        }
    }

    void halt_pin(const Cycle &c) {
        if (c.main && !c.quiet && data_ == 0x76)
            out(HALT, false, ps_.halt);
        else if (halted_ && (nmi_ || (int_ && iff1_)))
            out(HALT, true, ps_.halt);
    }

    // Contents at power-up. They are drawn when the power comes and again by the first reset, so that circuits run
    // as they did with the earlier model of the Z80.
    void scramble() {
        for (std::uint8_t *x : {&b_, &c_, &d_, &e_, &h_, &l_})
            *x = static_cast<std::uint8_t>(random());
        std::uint8_t xy[4];
        for (std::uint8_t &x : xy)
            x = static_cast<std::uint8_t>(random());
        ix_ = word(xy[0], xy[1]);
        iy_ = word(xy[2], xy[3]);
        for (int i = 0; i < 6; i++)
            alt_[i] = static_cast<std::uint8_t>(random());
    }

    // After RESET. Registers that it does not set are random at power-up and keep their values otherwise.
    void begin() {
        if (!started_) {
            scramble();
            started_ = true;
        }
        a_ = f_ = alt_[6] = alt_[7] = 0xff;
        i_ = r_ = 0;
        wz_ = 0;
        sp_ = 0xffff;
        pc_ = 0;
        iff1_ = iff2_ = false;
        im_ = 0;
        nmi_ = halted_ = ei_ = false;
        q_ = 0;
        refreshing_ = false;
        if (!known_.empty())
            forget();
        if (program_.handle)
            program_.handle.destroy();
        program_ = run();
        next_ = {};
        program_.handle.resume();
        cycle_ = next_;
        begin_cycle();
    }

    // ---------------------------------------------------------------- registers

    static std::uint16_t word(std::uint8_t h, std::uint8_t l) { return static_cast<std::uint16_t>(h << 8 | l); }
    static std::uint8_t hi(std::uint16_t w) { return static_cast<std::uint8_t>(w >> 8); }
    static std::uint8_t lo(std::uint16_t w) { return static_cast<std::uint8_t>(w); }

    // HL, IX or IY, as the prefix chose.
    std::uint16_t hl() const { return index_ == 0 ? word(h_, l_) : index_ == 1 ? ix_ : iy_; }
    void set_hl(std::uint16_t v) {
        if (index_ == 0)
            h_ = hi(v), l_ = lo(v);
        else
            (index_ == 1 ? ix_ : iy_) = v;
    }
    // Registers by the field of the opcode: B C D E H L - A. With a prefix H and L are halves of IX or IY,
    // unless `plain`.
    std::uint8_t get8(int r, bool plain = false) const {
        switch (r) {
        case 0: return b_;
        case 1: return c_;
        case 2: return d_;
        case 3: return e_;
        case 4: return plain || !index_ ? h_ : hi(index_ == 1 ? ix_ : iy_);
        case 5: return plain || !index_ ? l_ : lo(index_ == 1 ? ix_ : iy_);
        default: return a_;
        }
    }
    void set8(int r, std::uint8_t v, bool plain = false) {
        std::uint16_t &x = index_ == 1 ? ix_ : iy_;
        switch (r) {
        case 0: b_ = v; break;
        case 1: c_ = v; break;
        case 2: d_ = v; break;
        case 3: e_ = v; break;
        case 4:
            if (plain || !index_)
                h_ = v;
            else
                x = word(v, lo(x));
            break;
        case 5:
            if (plain || !index_)
                l_ = v;
            else
                x = word(hi(x), v);
            break;
        default: a_ = v;
        }
    }
    // BC DE HL SP, or with `af` BC DE HL AF.
    std::uint16_t get16(int p, bool af = false) const {
        switch (p) {
        case 0: return word(b_, c_);
        case 1: return word(d_, e_);
        case 2: return hl();
        default: return af ? word(a_, f_) : sp_;
        }
    }
    void set16(int p, std::uint16_t v, bool af = false) {
        switch (p) {
        case 0: b_ = hi(v), c_ = lo(v); break;
        case 1: d_ = hi(v), e_ = lo(v); break;
        case 2: set_hl(v); break;
        default:
            if (af)
                a_ = hi(v), f_ = lo(v);
            else
                sp_ = v;
        }
    }
    bool condition(int y) const {
        static const std::uint8_t kFlag[4] = {ZF, CF, PF, SF};
        return !(f_ & kFlag[y >> 1]) == !(y & 1);
    }
    // Every instruction that sets the flags goes through here; SCF and CCF look at what the one before did.
    void flags(std::uint8_t v) { f_ = q_ = v; }

    // ---------------------------------------------------------------- arithmetic

    void alu(int op, std::uint8_t v) {
        const unsigned a = a_, carry = op == 1 || op == 3 ? f_ & CF : 0;
        switch (op) {
        case 0: // ADD, ADC
        case 1: {
            const unsigned r = a + v + carry;
            const auto res = static_cast<std::uint8_t>(r);
            flags(szxy(res) | ((a ^ v ^ r) & HF) | (((a ^ ~v) & (a ^ r) & 0x80) ? PF : 0) | (r > 0xff ? CF : 0));
            a_ = res;
            break;
        }
        case 2: // SUB, SBC, CP
        case 3:
        case 7: {
            const unsigned r = a - v - carry;
            const auto res = static_cast<std::uint8_t>(r);
            const std::uint8_t xy = op == 7 ? v : res; // CP copies bits 5 and 3 of the operand
            flags(((res ? 0 : ZF) | (res & SF) | (xy & (YF | XF)) | ((a ^ v ^ r) & HF) |
                   (((a ^ v) & (a ^ r) & 0x80) ? PF : 0) | NF | (r > 0xff ? CF : 0)));
            if (op != 7)
                a_ = res;
            break;
        }
        case 4: a_ &= v, flags(szxyp(a_) | HF); break;
        case 5: a_ ^= v, flags(szxyp(a_)); break;
        default: a_ |= v, flags(szxyp(a_)); break;
        }
    }
    std::uint8_t inc(std::uint8_t v) {
        const auto r = static_cast<std::uint8_t>(v + 1);
        flags((f_ & CF) | szxy(r) | ((v ^ r) & HF) | (r == 0x80 ? PF : 0));
        return r;
    }
    std::uint8_t dec(std::uint8_t v) {
        const auto r = static_cast<std::uint8_t>(v - 1);
        flags((f_ & CF) | szxy(r) | ((v ^ r) & HF) | (r == 0x7f ? PF : 0) | NF);
        return r;
    }
    // RLC RRC RL RR SLA SRA SLL SRL, setting all flags.
    std::uint8_t rotate(int op, std::uint8_t v) {
        unsigned r, carry;
        switch (op) {
        case 0: carry = v >> 7, r = v << 1 | carry; break;
        case 1: carry = v & 1, r = v >> 1 | carry << 7; break;
        case 2: carry = v >> 7, r = v << 1 | (f_ & CF); break;
        case 3: carry = v & 1, r = v >> 1 | (f_ & CF) << 7; break;
        case 4: carry = v >> 7, r = v << 1; break;
        case 5: carry = v & 1, r = (v >> 1) | (v & 0x80); break;
        case 6: carry = v >> 7, r = v << 1 | 1; break;
        default: carry = v & 1, r = v >> 1; break;
        }
        const auto res = static_cast<std::uint8_t>(r);
        flags(szxyp(res) | (carry ? CF : 0));
        return res;
    }
    void bit_test(int n, std::uint8_t v, std::uint8_t xy) {
        const std::uint8_t r = v & (1 << n);
        flags((f_ & CF) | HF | (r ? 0 : ZF | PF) | (r & SF) | (xy & (YF | XF)));
    }
    std::uint16_t add16(std::uint16_t x, std::uint16_t y) {
        const unsigned r = x + y;
        flags((f_ & (SF | ZF | PF)) | ((r >> 8) & (YF | XF)) | (((x ^ y ^ r) >> 8) & HF) | (r > 0xffff ? CF : 0));
        wz_ = static_cast<std::uint16_t>(x + 1);
        return static_cast<std::uint16_t>(r);
    }
    std::uint16_t adc16(std::uint16_t x, std::uint16_t y, bool subtract) {
        const unsigned carry = f_ & CF;
        const unsigned r = subtract ? x - y - carry : x + y + carry;
        const auto res = static_cast<std::uint16_t>(r);
        const bool overflow = subtract ? ((x ^ y) & (x ^ r) & 0x8000) : ((x ^ ~y) & (x ^ r) & 0x8000);
        flags(((res >> 8) & (SF | YF | XF)) | (res ? 0 : ZF) | (((x ^ y ^ r) >> 8) & HF) | (overflow ? PF : 0) |
              (subtract ? NF : 0) | (r > 0xffff ? CF : 0));
        wz_ = static_cast<std::uint16_t>(x + 1);
        return res;
    }
    void daa() {
        std::uint8_t fix = 0, carry = f_ & CF;
        if ((f_ & HF) || (a_ & 0x0f) > 9)
            fix = 6;
        if (carry || a_ > 0x99)
            fix |= 0x60, carry = CF;
        const std::uint8_t before = a_;
        a_ = f_ & NF ? a_ - fix : a_ + fix;
        flags(szxyp(a_) | (f_ & NF) | ((before ^ a_) & HF) | carry);
    }
    // RLCA RRCA RLA RRA DAA CPL SCF CCF
    void accumulator(int y, std::uint8_t last_q) {
        const std::uint8_t keep = f_ & (SF | ZF | PF);
        switch (y) {
        case 0: a_ = static_cast<std::uint8_t>(a_ << 1 | a_ >> 7), flags(keep | (a_ & (YF | XF | CF))); break;
        case 1: {
            const std::uint8_t c = a_ & 1;
            a_ = static_cast<std::uint8_t>(a_ >> 1 | a_ << 7);
            flags(keep | (a_ & (YF | XF)) | c);
            break;
        }
        case 2: {
            const std::uint8_t c = a_ >> 7;
            a_ = static_cast<std::uint8_t>(a_ << 1 | (f_ & CF));
            flags(keep | (a_ & (YF | XF)) | c);
            break;
        }
        case 3: {
            const std::uint8_t c = a_ & 1;
            a_ = static_cast<std::uint8_t>(a_ >> 1 | (f_ & CF) << 7);
            flags(keep | (a_ & (YF | XF)) | c);
            break;
        }
        case 4: daa(); break;
        case 5: a_ = ~a_, flags((f_ & (SF | ZF | PF | CF)) | HF | NF | (a_ & (YF | XF))); break;
        default: { // SCF, CCF. Bits 5 and 3 depend on whether the instruction before set the flags, and on the maker.
            std::uint8_t xy;
            if (producer_ == 1)
                xy = a_;
            else if (producer_ == 2)
                xy = (a_ & XF) | ((last_q ? a_ : (f_ | a_)) & YF);
            else
                xy = (last_q ^ f_) | a_;
            const std::uint8_t c = f_ & CF;
            flags(keep | (xy & (YF | XF)) | (y == 6 ? CF : (c ? HF : CF)));
        }
        }
    }

    // ---------------------------------------------------------------- instructions

#define FETCH(main) (co_await fetch(main))
#define READ(a) (co_await read(a))
#define WRITE(a, v) co_await write(a, v)
#define IDLE(n) co_await idle(n)
#define EXTEND(n) co_await extend(n)
#define IMMEDIATE() (co_await read(pc_++))
#define PUSH(v)                                                                                                        \
    do {                                                                                                               \
        const std::uint16_t pushed = v;                                                                                \
        WRITE(--sp_, hi(pushed));                                                                                      \
        WRITE(--sp_, lo(pushed));                                                                                      \
    } while (0)

    Program run() {
        for (;;) {
            const std::uint8_t last_q = q_;
            q_ = 0;
            index_ = 0;
            std::uint8_t op;
            // An instruction ends here: interrupts, or the next opcode.
            if (nmi_) {
                nmi_ = halted_ = false;
                iff2_ = iff1_;
                iff1_ = false;
                Cycle c{Kind::Fetch, pc_};
                c.quiet = true;
                co_await ask(c);
                EXTEND(1);
                PUSH(pc_);
                pc_ = wz_ = 0x66;
                continue;
            }
            if (int_ && iff1_ && !ei_) {
                halted_ = false;
                iff1_ = iff2_ = false;
                op = co_await ask({Kind::Ack, pc_});
                if (im_ == 1 || im_ == 2) {
                    EXTEND(1);
                    PUSH(pc_);
                    if (im_ == 1) {
                        pc_ = 0x38;
                    } else {
                        const std::uint16_t table = word(i_, op);
                        const std::uint8_t l = READ(table);
                        const std::uint8_t h = READ(static_cast<std::uint16_t>(table + 1));
                        pc_ = word(h, l);
                    }
                    wz_ = pc_;
                    continue;
                }
                // IM 0: the device gives the instruction, most often an RST.
            } else if (halted_) {
                Cycle c{Kind::Fetch, pc_};
                c.quiet = true;
                co_await ask(c);
                ei_ = false;
                continue;
            } else {
                Cycle c{Kind::Fetch, pc_++};
                c.main = c.first = true;
                op = co_await ask(c);
            }
            ei_ = false;
            while (op == 0xdd || op == 0xfd) {
                index_ = op == 0xdd ? 1 : 2;
                op = FETCH(true);
            }

            const int x = op >> 6, y = op >> 3 & 7, z = op & 7, p = y >> 1, q = y & 1;
            // (HL), or (IX+d) with its displacement and the five clocks that add it.
            std::uint16_t where = hl();
            auto displaced = [&](std::int8_t d) { return wz_ = static_cast<std::uint16_t>(where + d); };

            if (op == 0xcb && index_) { // DDCB d op, FDCB d op
                const auto d = static_cast<std::int8_t>(IMMEDIATE());
                const std::uint8_t op2 = IMMEDIATE();
                EXTEND(2);
                const std::uint16_t a = displaced(d);
                const std::uint8_t v = READ(a);
                EXTEND(1);
                const int x2 = op2 >> 6, y2 = op2 >> 3 & 7, z2 = op2 & 7;
                if (x2 == 1) {
                    bit_test(y2, v, hi(a));
                    continue;
                }
                const std::uint8_t r = x2 == 0 ? rotate(y2, v) : x2 == 2 ? v & ~(1 << y2) : v | (1 << y2);
                WRITE(a, r);
                if (z2 != 6) // undocumented: the result also goes to a register
                    set8(z2, r, true);
                continue;
            }
            if (op == 0xcb) {
                const std::uint8_t op2 = FETCH(false);
                const int x2 = op2 >> 6, y2 = op2 >> 3 & 7, z2 = op2 & 7;
                std::uint8_t v;
                if (z2 == 6) {
                    v = READ(where);
                    EXTEND(1);
                } else {
                    v = get8(z2);
                }
                if (x2 == 1) {
                    bit_test(y2, v, z2 == 6 ? hi(wz_) : v);
                    continue;
                }
                const std::uint8_t r = x2 == 0 ? rotate(y2, v) : x2 == 2 ? v & ~(1 << y2) : v | (1 << y2);
                if (z2 == 6)
                    WRITE(where, r);
                else
                    set8(z2, r);
                continue;
            }
            if (op == 0xed) { // a prefix before it does nothing
                index_ = 0;
                where = hl();
                const std::uint8_t op2 = FETCH(false);
                const int x2 = op2 >> 6, y2 = op2 >> 3 & 7, z2 = op2 & 7, p2 = y2 >> 1, q2 = y2 & 1;
                const std::uint16_t bc = word(b_, c_);
                if (x2 == 1) {
                    switch (z2) {
                    case 0: { // IN r,(C); IN F,(C)
                        const std::uint8_t v = co_await input(bc);
                        wz_ = static_cast<std::uint16_t>(bc + 1);
                        flags((f_ & CF) | szxyp(v));
                        if (y2 != 6)
                            set8(y2, v);
                        break;
                    }
                    case 1: // OUT (C),r; OUT (C),0
                        co_await output(bc, y2 == 6 ? (cmos_ ? 0xff : 0) : get8(y2));
                        wz_ = static_cast<std::uint16_t>(bc + 1);
                        break;
                    case 2: // SBC HL,rp; ADC HL,rp
                        IDLE(4);
                        IDLE(3);
                        set_hl(adc16(hl(), get16(p2), q2 == 0));
                        break;
                    case 3: { // LD (nn),rp; LD rp,(nn)
                        const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                        const std::uint16_t nn = word(h, l);
                        if (q2 == 0) {
                            WRITE(nn, lo(get16(p2)));
                            WRITE(static_cast<std::uint16_t>(nn + 1), hi(get16(p2)));
                        } else {
                            const std::uint8_t vl = READ(nn);
                            const std::uint8_t vh = READ(static_cast<std::uint16_t>(nn + 1));
                            set16(p2, word(vh, vl));
                        }
                        wz_ = static_cast<std::uint16_t>(nn + 1);
                        break;
                    }
                    case 4: { // NEG
                        const std::uint8_t v = a_;
                        a_ = 0;
                        alu(2, v);
                        break;
                    }
                    case 5: { // RETN, RETI
                        const std::uint8_t l = READ(sp_++);
                        const std::uint8_t h = READ(sp_++);
                        pc_ = wz_ = word(h, l);
                        iff1_ = iff2_;
                        break;
                    }
                    case 6: {
                        static const std::uint8_t kModes[8] = {0, 0, 1, 2, 0, 0, 1, 2};
                        im_ = kModes[y2];
                        break;
                    }
                    default:
                        switch (y2) {
                        case 0: EXTEND(1), i_ = a_; break;
                        case 1: EXTEND(1), r_ = a_; break;
                        case 2:
                        case 3:
                            EXTEND(1);
                            a_ = y2 == 2 ? i_ : r_;
                            flags((f_ & CF) | szxy(a_) | (iff2_ ? PF : 0));
                            break;
                        case 4: // RRD
                        case 5: { // RLD
                            const std::uint8_t v = READ(where);
                            IDLE(4);
                            std::uint8_t m;
                            if (y2 == 4) {
                                m = static_cast<std::uint8_t>(a_ << 4 | v >> 4);
                                a_ = (a_ & 0xf0) | (v & 0x0f);
                            } else {
                                m = static_cast<std::uint8_t>(v << 4 | (a_ & 0x0f));
                                a_ = (a_ & 0xf0) | v >> 4;
                            }
                            WRITE(where, m);
                            wz_ = static_cast<std::uint16_t>(where + 1);
                            flags((f_ & CF) | szxyp(a_));
                            break;
                        }
                        default: break;
                        }
                    }
                } else if (x2 == 2 && y2 >= 4 && z2 <= 3) {
                    const bool down = y2 & 1, repeat = y2 >= 6;
                    const int step = down ? -1 : 1;
                    switch (z2) {
                    case 0: { // LDI LDD LDIR LDDR
                        const std::uint8_t v = READ(where);
                        WRITE(word(d_, e_), v);
                        EXTEND(2);
                        set_hl(static_cast<std::uint16_t>(where + step));
                        set16(1, static_cast<std::uint16_t>(word(d_, e_) + step));
                        set16(0, static_cast<std::uint16_t>(bc - 1));
                        const std::uint8_t n = static_cast<std::uint8_t>(v + a_);
                        flags((f_ & (SF | ZF | CF)) | (n & XF) | ((n << 4) & YF) | (bc != 1 ? PF : 0));
                        if (repeat && bc != 1) {
                            IDLE(5);
                            pc_ -= 2;
                            wz_ = static_cast<std::uint16_t>(pc_ + 1);
                        }
                        break;
                    }
                    case 1: { // CPI CPD CPIR CPDR
                        const std::uint8_t v = READ(where);
                        IDLE(5);
                        const auto r = static_cast<std::uint8_t>(a_ - v);
                        const std::uint8_t h = (a_ ^ v ^ r) & HF;
                        const auto n = static_cast<std::uint8_t>(r - (h ? 1 : 0));
                        set_hl(static_cast<std::uint16_t>(where + step));
                        set16(0, static_cast<std::uint16_t>(bc - 1));
                        wz_ = static_cast<std::uint16_t>(wz_ + step);
                        flags((f_ & CF) | (r & SF) | (r ? 0 : ZF) | h | NF | (bc != 1 ? PF : 0) | (n & XF) | ((n << 4) & YF));
                        if (repeat && bc != 1 && r) {
                            IDLE(5);
                            pc_ -= 2;
                            wz_ = static_cast<std::uint16_t>(pc_ + 1);
                        }
                        break;
                    }
                    case 2: { // INI IND INIR INDR
                        EXTEND(1);
                        const std::uint8_t v = co_await input(bc);
                        wz_ = static_cast<std::uint16_t>(bc + step);
                        b_--;
                        WRITE(where, v);
                        set_hl(static_cast<std::uint16_t>(where + step));
                        const unsigned k = v + static_cast<std::uint8_t>(c_ + step);
                        flags(szxy(b_) | (v & 0x80 ? NF : 0) | (k > 0xff ? HF | CF : 0) | (parity((k & 7) ^ b_) ? PF : 0));
                        if (repeat && b_) {
                            IDLE(5);
                            pc_ -= 2;
                        }
                        break;
                    }
                    default: { // OUTI OUTD OTIR OTDR
                        EXTEND(1);
                        const std::uint8_t v = READ(where);
                        b_--;
                        const std::uint16_t port = word(b_, c_);
                        wz_ = static_cast<std::uint16_t>(port + step);
                        co_await output(port, v);
                        set_hl(static_cast<std::uint16_t>(where + step));
                        const unsigned k = v + l_;
                        flags(szxy(b_) | (v & 0x80 ? NF : 0) | (k > 0xff ? HF | CF : 0) | (parity((k & 7) ^ b_) ? PF : 0));
                        if (repeat && b_) {
                            IDLE(5);
                            pc_ -= 2;
                        }
                        break;
                    }
                    }
                }
                continue; // other ED opcodes do nothing
            }

            switch (x) {
            case 0:
                switch (z) {
                case 0:
                    if (y == 1) { // EX AF,AF'
                        std::swap(a_, alt_[6]);
                        std::swap(f_, alt_[7]);
                    } else if (y == 2) { // DJNZ
                        EXTEND(1);
                        const auto d = static_cast<std::int8_t>(IMMEDIATE());
                        if (--b_) {
                            IDLE(5);
                            pc_ = wz_ = static_cast<std::uint16_t>(pc_ + d);
                        }
                    } else if (y >= 3) { // JR, JR cc
                        const auto d = static_cast<std::int8_t>(IMMEDIATE());
                        if (y == 3 || condition(y - 4)) {
                            IDLE(5);
                            pc_ = wz_ = static_cast<std::uint16_t>(pc_ + d);
                        }
                    }
                    break;
                case 1:
                    if (q == 0) { // LD rp,nn
                        const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                        set16(p, word(h, l));
                    } else { // ADD HL,rp
                        IDLE(4);
                        IDLE(3);
                        set_hl(add16(hl(), get16(p)));
                    }
                    break;
                case 2: {
                    std::uint16_t a;
                    if (p < 2) {
                        a = get16(p);
                    } else {
                        const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                        a = word(h, l);
                    }
                    const auto a1 = static_cast<std::uint16_t>(a + 1);
                    if (p == 2) { // LD (nn),HL; LD HL,(nn)
                        if (q == 0) {
                            WRITE(a, lo(hl()));
                            WRITE(a1, hi(hl()));
                        } else {
                            const std::uint8_t l = READ(a);
                            const std::uint8_t h = READ(a1);
                            set_hl(word(h, l));
                        }
                        wz_ = a1;
                    } else if (q == 0) { // LD (BC),A; LD (DE),A; LD (nn),A
                        WRITE(a, a_);
                        wz_ = word(a_, lo(a1));
                    } else {
                        a_ = READ(a);
                        wz_ = a1;
                    }
                    break;
                }
                case 3: // INC rp, DEC rp
                    EXTEND(2);
                    set16(p, static_cast<std::uint16_t>(get16(p) + (q ? -1 : 1)));
                    break;
                case 4:
                case 5:
                    if (y == 6) {
                        if (index_) {
                            displaced(static_cast<std::int8_t>(IMMEDIATE()));
                            IDLE(5);
                            where = wz_;
                        }
                        const std::uint8_t v = READ(where);
                        EXTEND(1);
                        WRITE(where, z == 4 ? inc(v) : dec(v));
                    } else {
                        set8(y, z == 4 ? inc(get8(y)) : dec(get8(y)));
                    }
                    break;
                case 6:
                    if (y == 6) {
                        if (index_) {
                            displaced(static_cast<std::int8_t>(IMMEDIATE()));
                            where = wz_;
                            const std::uint8_t n = IMMEDIATE();
                            EXTEND(2);
                            WRITE(where, n);
                        } else {
                            const std::uint8_t n = IMMEDIATE();
                            WRITE(where, n);
                        }
                    } else {
                        set8(y, IMMEDIATE());
                    }
                    break;
                default: accumulator(y, last_q); break;
                }
                break;
            case 1:
                if (op == 0x76) {
                    halted_ = true;
                } else if (y == 6 || z == 6) { // LD (HL),r; LD r,(HL)
                    if (index_) {
                        displaced(static_cast<std::int8_t>(IMMEDIATE()));
                        IDLE(5);
                        where = wz_;
                    }
                    if (y == 6)
                        WRITE(where, get8(z, true));
                    else
                        set8(y, READ(where), true);
                } else {
                    set8(y, get8(z));
                }
                break;
            case 2:
                if (z == 6) {
                    if (index_) {
                        displaced(static_cast<std::int8_t>(IMMEDIATE()));
                        IDLE(5);
                        where = wz_;
                    }
                    alu(y, READ(where));
                } else {
                    alu(y, get8(z));
                }
                break;
            default:
                switch (z) {
                case 0: // RET cc
                    EXTEND(1);
                    if (condition(y)) {
                        const std::uint8_t l = READ(sp_++);
                        const std::uint8_t h = READ(sp_++);
                        pc_ = wz_ = word(h, l);
                    }
                    break;
                case 1:
                    if (q == 0) { // POP
                        const std::uint8_t l = READ(sp_++);
                        const std::uint8_t h = READ(sp_++);
                        set16(p, word(h, l), true);
                    } else if (p == 0) { // RET
                        const std::uint8_t l = READ(sp_++);
                        const std::uint8_t h = READ(sp_++);
                        pc_ = wz_ = word(h, l);
                    } else if (p == 1) { // EXX
                        std::swap(b_, alt_[0]), std::swap(c_, alt_[1]), std::swap(d_, alt_[2]);
                        std::swap(e_, alt_[3]), std::swap(h_, alt_[4]), std::swap(l_, alt_[5]);
                    } else if (p == 2) { // JP (HL)
                        pc_ = hl();
                    } else { // LD SP,HL
                        EXTEND(2);
                        sp_ = hl();
                    }
                    break;
                case 2: { // JP cc,nn
                    const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                    wz_ = word(h, l);
                    if (condition(y))
                        pc_ = wz_;
                    break;
                }
                case 3:
                    switch (y) {
                    case 0: { // JP nn
                        const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                        pc_ = wz_ = word(h, l);
                        break;
                    }
                    case 2: { // OUT (n),A
                        const std::uint8_t n = IMMEDIATE();
                        co_await output(word(a_, n), a_);
                        wz_ = word(a_, static_cast<std::uint8_t>(n + 1));
                        break;
                    }
                    case 3: { // IN A,(n)
                        const std::uint8_t n = IMMEDIATE();
                        const std::uint16_t port = word(a_, n);
                        wz_ = static_cast<std::uint16_t>(port + 1);
                        a_ = co_await input(port);
                        break;
                    }
                    case 4: { // EX (SP),HL
                        const std::uint8_t l = READ(sp_);
                        const std::uint8_t h = READ(static_cast<std::uint16_t>(sp_ + 1));
                        EXTEND(1);
                        const std::uint16_t old = hl();
                        WRITE(static_cast<std::uint16_t>(sp_ + 1), hi(old));
                        WRITE(sp_, lo(old));
                        EXTEND(2);
                        set_hl(wz_ = word(h, l));
                        break;
                    }
                    case 5: // EX DE,HL, never IX or IY
                        std::swap(d_, h_), std::swap(e_, l_);
                        break;
                    case 6: iff1_ = iff2_ = false; break;
                    case 7: iff1_ = iff2_ = ei_ = true; break;
                    default: break; // CB is above
                    }
                    break;
                case 4: { // CALL cc,nn
                    const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                    wz_ = word(h, l);
                    if (condition(y)) {
                        EXTEND(1);
                        PUSH(pc_);
                        pc_ = wz_;
                    }
                    break;
                }
                case 5:
                    if (q == 0) { // PUSH
                        EXTEND(1);
                        PUSH(get16(p, true));
                    } else { // CALL nn; the prefixes are above
                        const std::uint8_t l = IMMEDIATE(), h = IMMEDIATE();
                        wz_ = word(h, l);
                        EXTEND(1);
                        PUSH(pc_);
                        pc_ = wz_;
                    }
                    break;
                case 6: alu(y, IMMEDIATE()); break;
                default: // RST
                    EXTEND(1);
                    PUSH(pc_);
                    pc_ = wz_ = static_cast<std::uint16_t>(y * 8);
                }
            }
        }
    }

#undef FETCH
#undef READ
#undef WRITE
#undef IDLE
#undef EXTEND
#undef IMMEDIATE
#undef PUSH

    const Timing *t_ = nullptr; // of the speed grade, in nanoseconds
    Timing ps_{};                // its delays for the corner, in picoseconds
    Time cycle_min_ = 0, high_min_ = 0, low_min_ = 0;
    int producer_ = 0; // Zilog, NEC, ST: bits 5 and 3 after SCF and CCF
    bool cmos_ = true; // OUT (C),0 puts out FF

    // Registers
    std::uint8_t a_ = 0xff, f_ = 0xff, b_ = 0, c_ = 0, d_ = 0, e_ = 0, h_ = 0, l_ = 0, i_ = 0, r_ = 0;
    std::uint8_t alt_[8] = {}; // B' C' D' E' H' L' A' F'
    std::uint16_t ix_ = 0, iy_ = 0, sp_ = 0xffff, pc_ = 0, wz_ = 0;
    bool iff1_ = false, iff2_ = false, halted_ = false, ei_ = false;
    int im_ = 0;
    int index_ = 0;       // 0 HL, 1 IX, 2 IY
    std::uint8_t q_ = 0;  // the flags, if the instruction set them

    // The bus
    Program program_;
    Cycle cycle_, next_;
    int phase_ = 0;              // of cycle_, from 0
    bool waiting_ = false;       // in a wait state
    bool hold_ = false;          // WAIT was low: another wait state follows
    std::uint8_t data_ = 0;      // the byte read last
    bool refreshing_ = false;    // RFSH is low until the next cycle
    bool data_out_ = false;      // the data bus is driven by a write
    bool released_ = false;      // BUSAK: someone else has the bus
    bool floating_ = false;      // the bus floats after a reset
    bool nmi_ = false, int_ = false, busrq_ = false;
    bool resetting_ = false, started_ = false;
    int reset_count_ = 0;
    int idle_clocks_ = 0;
    Time rose_ = -1, fell_ = -1;

    // Direct reads
    std::vector<Known> known_;   // by address; empty: every cycle uses the pins
    std::uint32_t age_ = 1;
    Time forget_at_ = 0;
    const std::uint64_t *version_ = nullptr;
    std::uint64_t version_seen_ = 0;
    bool prefixed_ = false; // the opcode before was ED
    bool waited_ = false;   // this cycle had wait states

    // For the debugger
    std::uint16_t at_ = 0;
    std::uint64_t count_ = 0;
    std::vector<std::int16_t> seen_ = std::vector<std::int16_t>(0x10000, -1); // memory as read or written
};

} // namespace

THESEUS_MODULE("z80", Z80, kPins)
