// The 68000 without its pins: the registers, and the instructions as the bus cycles they take.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From Motorola's M68000 8-/16-/32-Bit Microprocessors User's Manual (ninth edition): the instructions, their
// flags, the exceptions and their stack frames, and the clock periods of each instruction with its bus cycles.
//
//   read, write   a bus cycle of four clocks, a word or a byte; a long word is two of them, the high word first
//   prefetch      the 68000 keeps the next two words of the program: IR, the instruction, and IRC, the word after
//                 it. An instruction that takes an extension word takes IRC and reads the next word in its place
//   idle          clocks without the bus, in steps of two
//   acknowledge   the interrupt acknowledge cycle, which reads the vector number
//   stop          STOP waits without the bus for an interrupt; a double bus fault halts
//
// The owner of the core runs it: it does `cycle` on the bus, sets `ipl` as the interrupt pins are, and calls
// next() with the word read (a byte read gives the byte). A bus error ends the cycle with bus_error() instead.
#pragma once

#include <coroutine>
#include <cstdint>
#include <exception>
#include <type_traits>
#include <utility>

namespace theseus::m68k {

enum : std::uint16_t { CF = 1, VF = 2, ZF = 4, NF = 8, XF = 16, SF = 0x2000, TF = 0x8000 };

// The function codes on FC0 to FC2.
enum : std::uint8_t { USER_DATA = 1, USER_PROGRAM = 2, SUPER_DATA = 5, SUPER_PROGRAM = 6, CPU_SPACE = 7 };

struct Cycle {
    enum Kind : std::uint8_t {
        Read,        // a word, or a byte at `address`
        Write,
        Tas,         // TAS: the read of a read-modify-write cycle of a byte; the bus is kept for the write after
        TasWrite,    // the write that ends it: in the same bus cycle, so it takes no clocks of its own
        Acknowledge, // interrupt acknowledge: the vector number comes back, or 24 + level for an autovector
        Idle,        // `clocks` without the bus
        Reset,       // RESET: the RESET pin is low for `clocks`
        Stop,        // STOP: until an interrupt
        Halt,        // a double bus fault: until a reset
    };
    std::uint32_t address = 0; // 24 bits
    std::uint16_t data = 0;    // to write
    Kind kind = Read;
    bool byte = false;
    std::uint8_t fc = SUPER_PROGRAM;
    std::uint16_t clocks = 4; // of the cycle without wait states
    bool reads() const { return kind == Read || kind == Tas || kind == Acknowledge; }
    bool writes() const { return kind == Write || kind == TasWrite; }
    bool bus() const { return kind <= Acknowledge; }
};

// A coroutine that the instructions call, and that may wait for the bus any number of times.
namespace detail {
struct PromiseBase {
    std::coroutine_handle<> outer;
    std::exception_ptr error;
    std::suspend_always initial_suspend() noexcept { return {}; }
    struct Final {
        bool await_ready() noexcept { return false; }
        template <class P> std::coroutine_handle<> await_suspend(std::coroutine_handle<P> h) noexcept {
            if (auto o = h.promise().outer)
                return o;
            return std::noop_coroutine();
        }
        void await_resume() noexcept {}
    };
    Final final_suspend() noexcept { return {}; }
    void unhandled_exception() { error = std::current_exception(); }
};

template <class Promise> struct TaskBase {
    std::coroutine_handle<Promise> h;
    explicit TaskBase(std::coroutine_handle<Promise> handle) : h(handle) {}
    TaskBase(TaskBase &&o) noexcept : h(std::exchange(o.h, {})) {}
    TaskBase(const TaskBase &) = delete;
    ~TaskBase() {
        if (h)
            h.destroy();
    }
    bool await_ready() const noexcept { return false; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> outer) noexcept {
        h.promise().outer = outer;
        return h;
    }
    void rethrow() const {
        if (h.promise().error)
            std::rethrow_exception(h.promise().error);
    }
};
} // namespace detail

template <class T> struct Task;

namespace detail {
template <class T> struct Promise : PromiseBase {
    T value{};
    Task<T> get_return_object();
    void return_value(T v) { value = v; }
};
template <> struct Promise<void> : PromiseBase {
    Task<void> get_return_object();
    void return_void() {}
};
} // namespace detail

template <class T> struct [[nodiscard]] Task : detail::TaskBase<detail::Promise<T>> {
    using promise_type = detail::Promise<T>;
    using detail::TaskBase<promise_type>::TaskBase;
    T await_resume() {
        this->rethrow();
        if constexpr (!std::is_void_v<T>)
            return this->h.promise().value;
    }
};

template <class T> Task<T> detail::Promise<T>::get_return_object() {
    return Task<T>{std::coroutine_handle<Promise>::from_promise(*this)};
}
inline Task<void> detail::Promise<void>::get_return_object() {
    return Task<void>{std::coroutine_handle<Promise>::from_promise(*this)};
}

class Core {
  public:
    Core() = default;
    Core(const Core &) = delete;
    Core &operator=(const Core &) = delete;
    ~Core() { end(); }

    std::uint32_t d[8] = {}, a[8] = {}; // a[7] is the stack pointer of the mode the chip is in
    std::uint32_t other_sp = 0;         // the other one: USP in supervisor mode, SSP in user mode
    std::uint16_t sr = 0x2700;
    std::uint16_t ir = 0, irc = 0;      // the prefetch: the instruction, and the word after it
    std::uint32_t fetch = 0;            // where the next word of the program is read
    Cycle cycle;                        // the one asked for now
    std::uint32_t at = 0;               // address of the instruction now running
    std::uint64_t count = 0;
    int ipl = 0;                        // the level on IPL0 to IPL2, 0 to 7
    // Called as each instruction starts, before it changes anything: for a debugger, or a test. When it says
    // yes, the core waits for an idle cycle of no clocks and asks again, so that the instruction runs later.
    bool (*starting)(Core &, void *) = nullptr;
    void *context = nullptr;

    std::uint32_t pc() const { return fetch - 4; } // of the instruction in IR
    std::uint32_t usp() const { return supervisor() ? other_sp : a[7]; }
    std::uint32_t ssp() const { return supervisor() ? a[7] : other_sp; }
    bool supervisor() const { return sr & SF; }

    // Starts with the reset exception; without it, with the instruction in IR and the registers as they are.
    void begin(bool reset = true) {
        end();
        nmi_ = false;
        program_ = new Task<void>(run(reset));
        program_->h.resume();
    }
    void end() {
        delete program_;
        program_ = nullptr;
    }
    bool running() const { return program_ != nullptr; }
    void next(std::uint16_t word) {
        data_ = word;
        resume_.resume();
    }
    // The bus cycle asked for ended with BERR.
    void bus_error() {
        berr_ = true;
        resume_.resume();
    }
    // An interrupt is waiting.
    bool pending() const { return nmi_ || (ipl > (sr >> 8 & 7) && ipl < 7); }
    // Level 7 cannot be masked, and is taken on its edge: the owner calls this when IPL goes to 7.
    void edge7() { nmi_ = true; }

  private:
    struct Fault { // an address error, or a bus error
        std::uint32_t address;
        bool read, instruction, bus;
        std::uint8_t fc;
    };
    struct DoubleFault {};

    Task<void> *program_ = nullptr;
    std::coroutine_handle<> resume_;
    std::uint16_t data_ = 0;
    bool berr_ = false, nmi_ = false, faulting_ = false;

    // ---------------------------------------------------------------- the bus

    struct Await {
        Core *c;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> h) noexcept { c->resume_ = h; }
        std::uint16_t await_resume() const noexcept { return c->data_; }
    };
    Await ask(Cycle::Kind k, std::uint32_t address, bool byte, std::uint8_t fc, std::uint16_t data = 0,
              std::uint16_t clocks = 4) {
        cycle = Cycle{address & 0xffffff, data, k, byte, fc, clocks};
        return {this};
    }
    Await idle(int clocks) { return ask(Cycle::Idle, 0, false, 0, 0, static_cast<std::uint16_t>(clocks)); }

    std::uint8_t data_fc() const { return supervisor() ? SUPER_DATA : USER_DATA; }
    std::uint8_t program_fc() const { return supervisor() ? SUPER_PROGRAM : USER_PROGRAM; }

    Task<std::uint16_t> bus(Cycle::Kind k, std::uint32_t address, bool byte, std::uint8_t fc, std::uint16_t data = 0) {
        if (!byte && (address & 1))
            throw Fault{address, k != Cycle::Write, (fc & 3) == 2, false, fc};
        berr_ = false;
        const std::uint16_t v = co_await ask(k, address, byte, fc, data, k == Cycle::Tas ? 10 : 4);
        if (berr_)
            throw Fault{address, k != Cycle::Write, (fc & 3) == 2, true, fc};
        co_return v;
    }
    // A byte, word or long word (size 1, 2 or 4) of data, or of the program.
    Task<std::uint32_t> read(std::uint32_t address, int size, bool program = false) {
        const std::uint8_t fc = program ? program_fc() : data_fc();
        if (size == 1)
            co_return (co_await bus(Cycle::Read, address, true, fc)) & 0xff;
        if (size == 2)
            co_return co_await bus(Cycle::Read, address, false, fc);
        const std::uint32_t high = co_await bus(Cycle::Read, address, false, fc);
        co_return high << 16 | co_await bus(Cycle::Read, address + 2, false, fc);
    }
    // A long word goes high word first, or low word first when the address goes down.
    Task<void> write(std::uint32_t address, int size, std::uint32_t v, bool low_first = false) {
        const std::uint8_t fc = data_fc();
        if (size == 1)
            co_await bus(Cycle::Write, address, true, fc, static_cast<std::uint16_t>(v & 0xff));
        else if (size == 2)
            co_await bus(Cycle::Write, address, false, fc, static_cast<std::uint16_t>(v));
        else if (low_first) {
            co_await bus(Cycle::Write, address + 2, false, fc, static_cast<std::uint16_t>(v));
            co_await bus(Cycle::Write, address, false, fc, static_cast<std::uint16_t>(v >> 16));
        } else {
            co_await bus(Cycle::Write, address, false, fc, static_cast<std::uint16_t>(v >> 16));
            co_await bus(Cycle::Write, address + 2, false, fc, static_cast<std::uint16_t>(v));
        }
    }
    Task<void> push(std::uint32_t v) {
        a[7] -= 4;
        co_await write(a[7], 4, v);
    }
    Task<std::uint32_t> pop(int size = 4) {
        const std::uint32_t v = co_await read(a[7], size);
        a[7] += size;
        co_return v;
    }

    // The prefetch: IRC takes the next word of the program.
    Task<void> prefetch() {
        irc = static_cast<std::uint16_t>(co_await read(fetch, 2, true));
        fetch += 2;
    }
    // An extension word: IRC, which the next word replaces.
    Task<std::uint16_t> ext() {
        const std::uint16_t w = irc;
        co_await prefetch();
        co_return w;
    }
    Task<std::uint32_t> ext_long() {
        const std::uint32_t high = co_await ext();
        co_return high << 16 | co_await ext();
    }
    // The last prefetch of an instruction: IR takes IRC, and IRC the word after it.
    Task<void> next_op() {
        ir = irc;
        co_await prefetch();
    }
    // A jump: the prefetch starts again at `to`, and the PC of the next instruction is `to`.
    Task<void> jump(std::uint32_t to) {
        fetch = to;
        co_await prefetch();
        co_await next_op();
    }

    // ---------------------------------------------------------------- registers and flags

    static std::uint32_t mask(int size) { return size == 1 ? 0xff : size == 2 ? 0xffff : 0xffffffff; }
    static std::uint32_t msb(int size) { return size == 1 ? 0x80 : size == 2 ? 0x8000 : 0x80000000; }
    static std::int32_t sext(std::uint32_t v, int size) {
        return size == 1 ? static_cast<std::int8_t>(v) : size == 2 ? static_cast<std::int16_t>(v)
                                                                    : static_cast<std::int32_t>(v);
    }
    void set_d(int r, int size, std::uint32_t v) { d[r] = (d[r] & ~mask(size)) | (v & mask(size)); }
    void set_flag(std::uint16_t f, bool on) { sr = on ? sr | f : sr & ~f; }
    bool flag(std::uint16_t f) const { return sr & f; }
    void set_sr(std::uint16_t v) {
        v &= 0xa71f;
        if ((v ^ sr) & SF)
            std::swap(a[7], other_sp);
        sr = v;
    }
    void set_ccr(std::uint16_t v) { sr = static_cast<std::uint16_t>((sr & 0xff00) | (v & 0x1f)); }
    void nz(std::uint32_t r, int size) {
        set_flag(ZF, (r & mask(size)) == 0);
        set_flag(NF, r & msb(size));
    }
    void logic(std::uint32_t r, int size) {
        nz(r, size);
        sr &= ~(VF | CF);
    }
    // d + s (+ X): the flags of ADD, or of ADDX, which only clears Z.
    std::uint32_t add(std::uint32_t s, std::uint32_t dst, int size, bool with_x = false) {
        const std::uint32_t m = mask(size), x = with_x && flag(XF);
        s &= m, dst &= m;
        const std::uint64_t full = std::uint64_t(dst) + s + x;
        const std::uint32_t r = static_cast<std::uint32_t>(full) & m;
        const bool carry = full > m;
        set_flag(VF, (~(s ^ dst) & (r ^ dst)) & msb(size));
        set_flag(CF, carry);
        set_flag(XF, carry);
        set_flag(NF, r & msb(size));
        if (with_x) {
            if (r)
                sr &= ~ZF;
        } else
            set_flag(ZF, r == 0);
        return r;
    }
    // d - s (- X): the flags of SUB, SUBX or CMP, which keeps X.
    std::uint32_t sub(std::uint32_t s, std::uint32_t dst, int size, bool with_x = false, bool keep_x = false) {
        const std::uint32_t m = mask(size), x = with_x && flag(XF);
        s &= m, dst &= m;
        const std::uint32_t r = (dst - s - x) & m;
        const bool borrow = std::uint64_t(s) + x > dst;
        set_flag(VF, ((s ^ dst) & (r ^ dst)) & msb(size));
        set_flag(CF, borrow);
        if (!keep_x)
            set_flag(XF, borrow);
        set_flag(NF, r & msb(size));
        if (with_x) {
            if (r)
                sr &= ~ZF;
        } else
            set_flag(ZF, r == 0);
        return r;
    }
    bool condition(int cc) const {
        const bool c = flag(CF), v = flag(VF), z = flag(ZF), n = flag(NF);
        switch (cc) {
        case 0: return true;
        case 1: return false;
        case 2: return !c && !z;    // HI
        case 3: return c || z;      // LS
        case 4: return !c;          // CC
        case 5: return c;           // CS
        case 6: return !z;          // NE
        case 7: return z;           // EQ
        case 8: return !v;          // VC
        case 9: return v;           // VS
        case 10: return !n;         // PL
        case 11: return n;          // MI
        case 12: return n == v;     // GE
        case 13: return n != v;     // LT
        case 14: return !z && n == v; // GT
        default: return z || n != v;  // LE
        }
    }

    // ---------------------------------------------------------------- effective addresses

    // An index word: the register, sign extended from a word or not, plus the 8-bit displacement.
    std::uint32_t index(std::uint16_t w) const {
        const int r = w >> 12 & 7;
        std::uint32_t x = (w & 0x8000) ? a[r] : d[r];
        if (!(w & 0x800))
            x = static_cast<std::uint32_t>(static_cast<std::int16_t>(x));
        return x + static_cast<std::uint32_t>(static_cast<std::int8_t>(w & 0xff));
    }
    static int step(int reg, int size) { return size == 1 && reg == 7 ? 2 : size; }

    // The address of a memory operand. -(An) waits two clocks first unless `quick`; the index modes wait two.
    Task<std::uint32_t> address(int mode, int reg, int size, bool quick = false) {
        switch (mode) {
        case 2: co_return a[reg];
        case 3: {
            const std::uint32_t v = a[reg];
            a[reg] += step(reg, size);
            co_return v;
        }
        case 4:
            if (!quick)
                co_await idle(2);
            a[reg] -= step(reg, size);
            co_return a[reg];
        case 5: co_return a[reg] + static_cast<std::uint32_t>(static_cast<std::int16_t>(co_await ext()));
        case 6: {
            co_await idle(2);
            co_return a[reg] + index(co_await ext());
        }
        default:
            switch (reg) {
            case 0: co_return static_cast<std::uint32_t>(static_cast<std::int16_t>(co_await ext()));
            case 1: co_return co_await ext_long();
            case 2: {
                const std::uint32_t base = fetch - 2;
                co_return base + static_cast<std::uint32_t>(static_cast<std::int16_t>(co_await ext()));
            }
            default: {
                const std::uint32_t base = fetch - 2;
                co_await idle(2);
                co_return base + index(co_await ext());
            }
            }
        }
    }

    // An operand where it is: a register, memory (its address goes to `where`), or the immediate data.
    Task<std::uint32_t> operand(int mode, int reg, int size, std::uint32_t &where, bool quick = false) {
        if (mode == 0)
            co_return d[reg] & mask(size);
        if (mode == 1)
            co_return a[reg] & mask(size);
        if (mode == 7 && reg == 4) {
            if (size == 4)
                co_return co_await ext_long();
            co_return (co_await ext()) & mask(size);
        }
        where = co_await address(mode, reg, size, quick);
        co_return co_await read(where, size);
    }
    Task<std::uint32_t> operand(int mode, int reg, int size) {
        std::uint32_t where = 0;
        co_return co_await operand(mode, reg, size, where);
    }
    // Writes a result back where operand() found it.
    Task<void> store(int mode, int reg, int size, std::uint32_t where, std::uint32_t v) {
        if (mode == 0)
            set_d(reg, size, v);
        else if (mode == 1)
            a[reg] = v;
        else
            co_await write(where, size, v);
    }

    // ---------------------------------------------------------------- exceptions

    // The six bytes of the program counter and the status register, then the vector.
    Task<void> exception(int vector, std::uint32_t pc, int pre_clocks = 4) {
        const std::uint16_t old = sr;
        set_sr(static_cast<std::uint16_t>((sr | SF) & ~TF));
        if (pre_clocks)
            co_await idle(pre_clocks);
        co_await frame(pc, old);
        co_await take_vector(vector);
    }
    Task<void> frame(std::uint32_t pc, std::uint16_t old) {
        const std::uint32_t sp = a[7];
        co_await write(sp - 2, 2, pc);
        co_await write(sp - 6, 2, old);
        co_await write(sp - 4, 2, pc >> 16);
        a[7] = sp - 6;
    }
    Task<void> take_vector(int vector) {
        const std::uint32_t to = co_await read(static_cast<std::uint32_t>(vector) * 4, 4);
        fetch = to;
        co_await prefetch();
        co_await idle(2);
        co_await next_op();
    }
    // Address and bus errors: the longer frame, with the access that failed.
    Task<void> fault(Fault f, std::uint32_t pc) {
        const std::uint16_t old = sr;
        set_sr(static_cast<std::uint16_t>((sr | SF) & ~TF));
        co_await idle(4);
        const std::uint32_t sp = a[7];
        const std::uint16_t info =
            static_cast<std::uint16_t>((ir & 0xffe0) | (f.read ? 16 : 0) | (f.instruction ? 8 : 0) | f.fc);
        co_await write(sp - 2, 2, pc);
        co_await write(sp - 6, 2, old);
        co_await write(sp - 4, 2, pc >> 16);
        co_await write(sp - 8, 2, ir);
        co_await write(sp - 10, 2, f.address);
        co_await write(sp - 14, 2, info);
        co_await write(sp - 12, 2, f.address >> 16);
        a[7] = sp - 14;
        co_await take_vector(f.bus ? 2 : 3);
    }

    // ---------------------------------------------------------------- the program

    Task<void> run(bool reset) {
        if (reset) {
            co_await reset_exception();
        }
        for (;;) {
            bool failed = false;
            Fault f{};
            try {
                co_await step();
            } catch (const Fault &e) {
                failed = true;
                f = e;
            }
            if (!failed)
                continue;
            if (faulting_) { // a fault while the last one was being taken
                cycle = Cycle{0, 0, Cycle::Halt};
                for (;;)
                    co_await Await{this};
            }
            faulting_ = true;
            try {
                co_await fault(f, fetch - 4);
            } catch (const Fault &) {
                failed = false;
            }
            if (!failed) {
                cycle = Cycle{0, 0, Cycle::Halt};
                for (;;)
                    co_await Await{this};
            }
            faulting_ = false;
        }
    }

    Task<void> reset_exception() {
        set_sr(0x2700);
        faulting_ = true;
        co_await idle(16);
        a[7] = co_await read(0, 4, true);
        fetch = co_await read(4, 4, true);
        co_await prefetch();
        co_await idle(2);
        co_await next_op();
        faulting_ = false;
    }

    // One instruction, or the interrupt that comes before it.
    Task<void> step() {
        if (pending()) {
            co_await interrupt();
            co_return;
        }
        while (starting && starting(*this, context))
            co_await idle(0);
        at = pc();
        count++;
        const bool trace = flag(TF);
        co_await execute();
        if (trace && !faulting_)
            co_await exception(9, pc(), 0);
    }

    Task<void> interrupt() {
        const int level = nmi_ ? 7 : ipl;
        nmi_ = false;
        const std::uint16_t old = sr;
        set_sr(static_cast<std::uint16_t>(((sr | SF) & ~TF & 0xf8ff) | level << 8));
        co_await idle(6);
        const std::uint32_t sp = a[7], pc = fetch - 4;
        co_await write(sp - 2, 2, pc);
        berr_ = false;
        int vector = co_await ask(Cycle::Acknowledge, 0xfffff1u | static_cast<std::uint32_t>(level) << 1, true,
                                  CPU_SPACE);
        if (berr_)
            vector = 24; // spurious
        vector &= 0xff;
        co_await idle(4);
        co_await write(sp - 6, 2, old);
        co_await write(sp - 4, 2, pc >> 16);
        a[7] = sp - 6;
        co_await take_vector(vector);
    }

    Task<void> privileged() { co_await exception(8, pc()); }
    Task<void> illegal(int vector = 4) { co_await exception(vector, pc()); }

    Task<void> execute() {
        const std::uint16_t op = ir;
        const int mode = op >> 3 & 7, reg = op & 7, dreg = op >> 9 & 7;
        switch (op >> 12) {
        case 0: co_await line0(op); break;
        case 1: co_await move(op, 1); break;
        case 2: co_await move(op, 4); break;
        case 3: co_await move(op, 2); break;
        case 4: co_await line4(op); break;
        case 5: co_await line5(op); break;
        case 6: co_await branch(op); break;
        case 7:
            if (op & 0x100) {
                co_await illegal();
                break;
            }
            d[dreg] = static_cast<std::uint32_t>(static_cast<std::int8_t>(op & 0xff));
            logic(d[dreg], 4);
            co_await next_op();
            break;
        case 8: co_await line8(op, mode, reg, dreg); break;
        case 9: co_await addsub(op, false); break;
        case 10: co_await illegal(10); break;
        case 11: co_await line11(op, mode, reg, dreg); break;
        case 12: co_await line12(op, mode, reg, dreg); break;
        case 13: co_await addsub(op, true); break;
        case 14: co_await shift(op); break;
        default: co_await illegal(11); break;
        }
    }

    // ---------------------------------------------------------------- MOVE and MOVEA

    Task<void> move(std::uint16_t op, int size) {
        const int smode = op >> 3 & 7, sreg = op & 7, dmode = op >> 6 & 7, dreg = op >> 9 & 7;
        if ((dmode == 7 && dreg > 1) || (size == 1 && (smode == 1 || dmode == 1)) || (smode == 7 && sreg > 4)) {
            co_await illegal();
            co_return;
        }
        const std::uint32_t v = co_await operand(smode, sreg, size);
        if (dmode == 1) { // MOVEA: the word sign extended, no flags
            a[dreg] = static_cast<std::uint32_t>(sext(v, size));
            co_await next_op();
            co_return;
        }
        if (dmode == 0) {
            set_d(dreg, size, v);
            logic(v, size);
            co_await next_op();
            co_return;
        }
        switch (dmode) {
        case 4: { // -(An): the prefetch first, the long word low half first
            logic(v, size);
            co_await prefetch_only();
            if (size == 4) { // the register goes down a word at a time, as the words are written
                a[dreg] -= 2;
                co_await write(a[dreg], 2, v);
                a[dreg] -= 2;
                co_await write(a[dreg], 2, v >> 16);
            } else {
                a[dreg] -= step(dreg, size);
                co_await write(a[dreg], size, v);
            }
            ir = irc_next_;
            co_return;
        }
        case 3: { // (An)+: the register goes up after the write
            logic(v, size);
            co_await write(a[dreg], size, v);
            a[dreg] += step(dreg, size);
            co_await next_op();
            co_return;
        }
        case 7:
            if (dreg == 1 && smode >= 2 && !(smode == 7 && sreg == 4)) {
                // abs.L after a memory operand: the second word of the address comes after the write
                const std::uint32_t high = co_await ext();
                const std::uint32_t to = high << 16 | irc;
                logic(v, size);
                co_await write(to, size, v);
                co_await prefetch();
                co_await next_op();
                co_return;
            }
            [[fallthrough]];
        default: {
            const std::uint32_t to = co_await address(dmode, dreg, size, true);
            logic(v, size);
            co_await write(to, size, v);
            co_await next_op();
        }
        }
    }
    // The final prefetch of MOVE to -(An), which comes before its write.
    std::uint16_t irc_next_ = 0;
    Task<void> prefetch_only() {
        irc_next_ = irc;
        co_await prefetch();
    }

    // ---------------------------------------------------------------- line 0: immediates, bits, MOVEP

    Task<void> line0(std::uint16_t op) {
        const int mode = op >> 3 & 7, reg = op & 7;
        if (op & 0x100) {
            if (mode == 1)
                co_await movep(op);
            else
                co_await bit_op(op, d[op >> 9 & 7], true);
            co_return;
        }
        const int kind = op >> 9 & 7;
        if (kind == 4) { // static bit number
            const std::uint32_t n = co_await ext();
            co_await bit_op(op, n, false);
            co_return;
        }
        const int sz = op >> 6 & 3;
        if (sz == 3 || kind == 7) {
            co_await illegal();
            co_return;
        }
        const int size = sz == 0 ? 1 : sz == 1 ? 2 : 4;
        // To CCR and SR: ORI, ANDI and EORI with mode 7, register 4.
        if (mode == 7 && reg == 4 && (kind == 0 || kind == 1 || kind == 5) && size < 4) {
            if (size == 2 && !supervisor()) {
                co_await privileged();
                co_return;
            }
            const std::uint16_t v = co_await ext();
            co_await idle(8);
            const std::uint16_t cur = sr;
            std::uint16_t r = kind == 0 ? cur | v : kind == 1 ? cur & v : cur ^ v;
            if (size == 1)
                set_ccr(r);
            else
                set_sr(r);
            co_await prefetch_reread();
            co_return;
        }
        if (mode == 1 || (mode == 7 && reg > (kind == 6 ? 3 : 1))) {
            co_await illegal();
            co_return;
        }
        const std::uint32_t imm = size == 4 ? co_await ext_long() : (co_await ext()) & mask(size);
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, size, where);
        std::uint32_t r = 0;
        switch (kind) {
        case 0: r = v | imm, logic(r, size); break;
        case 1: r = v & imm, logic(r, size); break;
        case 2: r = sub(imm, v, size); break;
        case 3: r = add(imm, v, size); break;
        case 5: r = v ^ imm, logic(r, size); break;
        default: // CMPI
            sub(imm, v, size, false, true);
            co_await next_op();
            if (mode == 0 && size == 4)
                co_await idle(2);
            co_return;
        }
        if (mode == 0) {
            set_d(reg, size, r);
            co_await next_op();
            if (size == 4)
                co_await idle(4);
            co_return;
        }
        co_await next_op_then_write(where, size, r);
    }
    // ANDI, ORI and EORI to SR and CCR read the program again after the change.
    Task<void> prefetch_reread() {
        fetch -= 2;
        co_await prefetch();
        co_await next_op();
    }
    // The usual end of an instruction that writes memory: the prefetch, then the write.
    Task<void> next_op_then_write(std::uint32_t where, int size, std::uint32_t v) {
        co_await prefetch_only();
        co_await write(where, size, v, true);
        ir = irc_next_;
    }

    // BTST, BCHG, BCLR and BSET: a long word in a register, a byte in memory.
    Task<void> bit_op(std::uint16_t op, std::uint32_t n, bool dynamic) {
        const int mode = op >> 3 & 7, reg = op & 7, kind = op >> 6 & 3;
        if (mode == 1 || (mode == 7 && (kind ? reg > 1 : reg > (dynamic ? 4 : 3)))) {
            co_await illegal();
            co_return;
        }
        if (mode == 0) {
            const int bit = static_cast<int>(n & 31);
            const std::uint32_t m = 1u << bit;
            set_flag(ZF, !(d[reg] & m));
            switch (kind) {
            case 0:
                co_await next_op();
                co_await idle(2);
                co_return;
            case 1: d[reg] ^= m; break;
            case 2: d[reg] &= ~m; break;
            default: d[reg] |= m; break;
            }
            co_await next_op();
            co_await idle(kind == 2 ? (bit < 16 ? 4 : 6) : (bit < 16 ? 2 : 4));
            co_return;
        }
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, 1, where);
        const std::uint32_t m = 1u << (n & 7);
        set_flag(ZF, !(v & m));
        if (kind == 0) {
            co_await next_op();
            if (mode == 7 && reg == 4)
                co_await idle(2);
            co_return;
        }
        const std::uint32_t r = kind == 1 ? v ^ m : kind == 2 ? v & ~m : v | m;
        co_await next_op_then_write(where, 1, r);
    }

    Task<void> movep(std::uint16_t op) {
        const int dreg = op >> 9 & 7, reg = op & 7;
        const bool to_memory = op & 0x80;
        const int size = (op & 0x40) ? 4 : 2;
        std::uint32_t where = a[reg] + static_cast<std::uint32_t>(static_cast<std::int16_t>(co_await ext()));
        if (to_memory) {
            for (int i = size - 1; i >= 0; i--, where += 2)
                co_await write(where, 1, d[dreg] >> (8 * i));
        } else {
            std::uint32_t v = 0;
            for (int i = 0; i < size; i++, where += 2)
                v = v << 8 | co_await read(where, 1);
            set_d(dreg, size, v);
        }
        co_await next_op();
    }

    // ---------------------------------------------------------------- line 4: miscellaneous

    Task<void> line4(std::uint16_t op) {
        const int mode = op >> 3 & 7, reg = op & 7, dreg = op >> 9 & 7;
        if (op & 0x100) { // CHK and LEA
            if ((op & 0x1c0) == 0x1c0) {
                if (mode < 2 || mode == 3 || mode == 4 || (mode == 7 && reg > 3)) {
                    co_await illegal();
                    co_return;
                }
                co_await lea(mode, reg, dreg);
            } else if ((op & 0x1c0) == 0x180) {
                if (mode == 1 || (mode == 7 && reg > 4)) {
                    co_await illegal();
                    co_return;
                }
                co_await chk(mode, reg, dreg);
            } else
                co_await illegal();
            co_return;
        }
        const int sz = op >> 6 & 3;
        const int size = sz == 0 ? 1 : sz == 1 ? 2 : 4;
        switch (op >> 8 & 15) {
        case 0: // NEGX, MOVE from SR
            if (sz == 3)
                co_await move_from_sr(mode, reg);
            else
                co_await unary(op, size, 0);
            co_return;
        case 2:
            if (sz == 3)
                co_await illegal();
            else
                co_await unary(op, size, 1); // CLR
            co_return;
        case 4:
            if (sz == 3)
                co_await move_to_sr(mode, reg, false);
            else
                co_await unary(op, size, 2); // NEG
            co_return;
        case 6:
            if (sz == 3)
                co_await move_to_sr(mode, reg, true);
            else
                co_await unary(op, size, 3); // NOT
            co_return;
        case 8:
            if (sz == 0)
                co_await nbcd(mode, reg);
            else if (sz == 1)
                co_await (mode == 0 ? swap(reg) : pea(mode, reg));
            else if (mode == 0)
                co_await ext_op(reg, sz == 3);
            else
                co_await movem_out(op, mode, reg);
            co_return;
        case 10:
            if (sz == 3) {
                if (op == 0x4afc)
                    co_await illegal();
                else
                    co_await tas(mode, reg);
            } else
                co_await tst(mode, reg, size);
            co_return;
        case 12:
            if (sz >= 2)
                co_await movem_in(op, mode, reg);
            else
                co_await illegal();
            co_return;
        case 14: co_await line4e(op, mode, reg); co_return;
        default: co_await illegal(); co_return;
        }
    }

    // NEGX, CLR, NEG, NOT.
    Task<void> unary(std::uint16_t op, int size, int kind) {
        const int mode = op >> 3 & 7, reg = op & 7;
        if (mode == 1 || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, size, where);
        std::uint32_t r = 0;
        switch (kind) {
        case 0: r = sub(v, 0, size, true); break;
        case 1:
            r = 0;
            sr = static_cast<std::uint16_t>((sr & ~(NF | VF | CF)) | ZF);
            break;
        case 2: r = sub(v, 0, size); break;
        default: r = ~v, logic(r, size); break;
        }
        if (mode == 0) {
            set_d(reg, size, r);
            co_await next_op();
            if (size == 4)
                co_await idle(2);
            co_return;
        }
        co_await next_op_then_write(where, size, r);
    }

    Task<void> move_from_sr(int mode, int reg) {
        if (mode == 1 || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        if (mode == 0) {
            set_d(reg, 2, sr);
            co_await next_op();
            co_await idle(2);
            co_return;
        }
        std::uint32_t where = 0;
        co_await operand(mode, reg, 2, where);
        co_await next_op_then_write(where, 2, sr);
    }

    Task<void> move_to_sr(int mode, int reg, bool whole) {
        if (mode == 1 || (mode == 7 && reg > 4)) {
            co_await illegal();
            co_return;
        }
        if (whole && !supervisor()) {
            co_await privileged();
            co_return;
        }
        const std::uint32_t v = co_await operand(mode, reg, 2);
        co_await idle(4);
        if (whole)
            set_sr(static_cast<std::uint16_t>(v));
        else
            set_ccr(static_cast<std::uint16_t>(v));
        co_await prefetch_reread();
    }

    Task<void> nbcd(int mode, int reg) {
        if (mode == 1 || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, 1, where);
        const std::uint32_t r = bcd_sub(v, 0);
        if (mode == 0) {
            set_d(reg, 1, r);
            co_await next_op();
            co_await idle(2);
            co_return;
        }
        co_await next_op_then_write(where, 1, r);
    }

    Task<void> swap(int reg) {
        d[reg] = d[reg] >> 16 | d[reg] << 16;
        logic(d[reg], 4);
        co_await next_op();
    }

    Task<void> ext_op(int reg, bool to_long) {
        if (to_long)
            d[reg] = static_cast<std::uint32_t>(static_cast<std::int16_t>(d[reg]));
        else
            set_d(reg, 2, static_cast<std::uint32_t>(static_cast<std::int8_t>(d[reg])));
        logic(d[reg], to_long ? 4 : 2);
        co_await next_op();
    }

    Task<void> lea(int mode, int reg, int dreg) {
        a[dreg] = co_await control_address(mode, reg);
        co_await next_op();
    }
    Task<void> pea(int mode, int reg) {
        if (mode < 2 || mode == 3 || mode == 4 || (mode == 7 && reg > 3)) {
            co_await illegal();
            co_return;
        }
        const std::uint32_t v = co_await control_address(mode, reg);
        if (mode == 7 && reg < 2) { // the absolute addresses: the prefetch comes last
            co_await push(v);
            co_await next_op();
            co_return;
        }
        co_await prefetch_only();
        co_await push(v);
        ir = irc_next_;
    }
    // The address of LEA, PEA, JMP and JSR: the index modes wait two clocks more.
    Task<std::uint32_t> control_address(int mode, int reg) {
        const std::uint32_t v = co_await address(mode, reg, 4);
        if (mode == 6 || (mode == 7 && reg == 3))
            co_await idle(2);
        co_return v;
    }

    Task<void> tst(int mode, int reg, int size) {
        if (mode == 1 || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        logic(co_await operand(mode, reg, size), size);
        co_await next_op();
    }

    Task<void> tas(int mode, int reg) {
        if (mode == 1 || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        if (mode == 0) {
            logic(d[reg], 1);
            d[reg] |= 0x80;
            co_await next_op();
            co_return;
        }
        const std::uint32_t where = co_await address(mode, reg, 1);
        const std::uint32_t v = (co_await bus(Cycle::Tas, where, true, data_fc(), 0)) & 0xff;
        logic(v, 1);
        co_await ask(Cycle::TasWrite, where, true, data_fc(), static_cast<std::uint16_t>(v | 0x80), 0);
        co_await next_op();
    }

    // CHK: the upper bound is tested first, then the sign.
    Task<void> chk(int mode, int reg, int dreg) {
        const std::int16_t bound = static_cast<std::int16_t>(co_await operand(mode, reg, 2));
        const std::int16_t v = static_cast<std::int16_t>(d[dreg]);
        sr &= ~(ZF | VF | CF);
        set_flag(ZF, v == 0);
        co_await next_op();
        if (v > bound) {
            set_flag(NF, v < 0);
            co_await idle(4);
        } else if (v < 0) {
            set_flag(NF, true);
            co_await idle(6);
        } else {
            co_await idle(6);
            co_return;
        }
        co_await exception(6, pc(), 0);
    }

    // MOVEM registers to memory. -(An) stores from A7 down to D0, its mask reversed.
    Task<void> movem_out(std::uint16_t op, int mode, int reg) {
        if (mode < 2 || mode == 3 || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        const int size = (op & 0x40) ? 4 : 2;
        const std::uint16_t list = co_await ext();
        if (mode == 4) {
            std::uint32_t where = a[reg];
            for (int i = 0; i < 16; i++)
                if (list & (1 << i)) {
                    const int r = 15 - i;
                    const std::uint32_t v = r < 8 ? d[r] : a[r - 8];
                    where -= size;
                    co_await write(where, size, v, true);
                }
            a[reg] = where;
        } else {
            std::uint32_t where = co_await address(mode, reg, size);
            for (int r = 0; r < 16; r++)
                if (list & (1 << r)) {
                    co_await write(where, size, r < 8 ? d[r] : a[r - 8]);
                    where += size;
                }
        }
        co_await next_op();
    }

    // MOVEM memory to registers: words are sign extended, and one more word is read at the end.
    Task<void> movem_in(std::uint16_t op, int mode, int reg) {
        if (mode < 2 || mode == 4 || (mode == 7 && reg > 3)) {
            co_await illegal();
            co_return;
        }
        const int size = (op & 0x40) ? 4 : 2;
        const std::uint16_t list = co_await ext();
        std::uint32_t where = mode == 3 ? a[reg] : co_await address(mode, reg, size);
        if (mode == 3 && (where & 1) && list)
            a[reg] += 2; // as the chip leaves it after the address error
        for (int r = 0; r < 16; r++)
            if (list & (1 << r)) {
                const std::uint32_t v = static_cast<std::uint32_t>(sext(co_await read(where, size), size));
                if (r < 8)
                    d[r] = v;
                else
                    a[r - 8] = v;
                where += size;
            }
        co_await read(where, 2);
        if (mode == 3)
            a[reg] = where;
        co_await next_op();
    }

    // 4E00 to 4EFF: TRAP, LINK, UNLK, MOVE USP, RESET, NOP, STOP, RTE, RTS, TRAPV, RTR, JSR, JMP.
    Task<void> line4e(std::uint16_t op, int mode, int reg) {
        if ((op & 0xc0) == 0x80 || (op & 0xc0) == 0xc0) { // JSR, JMP
            if (mode < 2 || mode == 3 || mode == 4 || (mode == 7 && reg > 3)) {
                co_await illegal();
                co_return;
            }
            const bool jsr = !(op & 0x40);
            co_await jump_to(mode, reg, jsr);
            co_return;
        }
        switch (op & 0xf8) {
        case 0x40:
        case 0x48:
            co_await exception(32 + (op & 15), pc() + 2);
            co_return;
        case 0x50: { // LINK
            const std::uint32_t disp = static_cast<std::uint32_t>(static_cast<std::int16_t>(co_await ext()));
            const std::uint32_t old = reg == 7 ? a[7] - 4 : a[reg];
            co_await push(old);
            a[reg] = a[7];
            a[7] += disp;
            co_await next_op();
            co_return;
        }
        case 0x58: { // UNLK
            const std::uint32_t v = co_await read(a[reg], 4);
            a[7] = a[reg] + 4;
            a[reg] = v;
            co_await next_op();
            co_return;
        }
        case 0x60:
        case 0x68: // MOVE USP
            if (!supervisor()) {
                co_await privileged();
                co_return;
            }
            if (op & 8)
                a[reg] = other_sp;
            else
                other_sp = a[reg];
            co_await next_op();
            co_return;
        default: break;
        }
        switch (op) {
        case 0x4e70: // RESET
            if (!supervisor()) {
                co_await privileged();
                co_return;
            }
            co_await idle(4);
            co_await ask(Cycle::Reset, 0, false, 0, 0, 124);
            co_await next_op();
            co_return;
        case 0x4e71: co_await next_op(); co_return;
        case 0x4e72: { // STOP
            if (!supervisor()) {
                co_await privileged();
                co_return;
            }
            const std::uint16_t v = irc;
            set_sr(v);
            fetch += 2; // past the immediate word, which is not read again
            if (!(sr & SF)) {
                co_await privileged();
                co_return;
            }
            while (!pending() && !flag(TF)) {
                cycle = Cycle{0, 0, Cycle::Stop};
                co_await Await{this};
            }
            fetch -= 2;
            co_await prefetch();
            ir = irc;
            co_return;
        }
        case 0x4e73: { // RTE
            if (!supervisor()) {
                co_await privileged();
                co_return;
            }
            const std::uint32_t high = co_await read(a[7] + 2, 2);
            const std::uint16_t s = static_cast<std::uint16_t>(co_await read(a[7], 2));
            const std::uint32_t to = high << 16 | co_await read(a[7] + 4, 2);
            a[7] += 6;
            set_sr(s);
            co_await jump(to);
            co_return;
        }
        case 0x4e75: { // RTS
            const std::uint32_t to = co_await pop();
            co_await jump(to);
            co_return;
        }
        case 0x4e76: // TRAPV
            if (flag(VF)) {
                co_await prefetch();
                co_await exception(7, at + 2, 0);
                co_return;
            }
            co_await next_op();
            co_return;
        case 0x4e77: { // RTR
            const std::uint32_t high = co_await read(a[7] + 2, 2);
            const std::uint16_t c = static_cast<std::uint16_t>(co_await read(a[7], 2));
            const std::uint32_t to = high << 16 | co_await read(a[7] + 4, 2);
            a[7] += 6;
            set_ccr(c);
            co_await jump(to);
            co_return;
        }
        default: co_await illegal(); co_return;
        }
    }

    // JMP and JSR take their extension words without the prefetch: the jump starts it again.
    Task<void> jump_to(int mode, int reg, bool jsr) {
        std::uint32_t to = 0;
        switch (mode) {
        case 2: to = a[reg]; break;
        case 5:
            co_await idle(2);
            to = a[reg] + static_cast<std::uint32_t>(static_cast<std::int16_t>(irc));
            break;
        case 6:
            co_await idle(6);
            to = a[reg] + index(irc);
            break;
        default:
            switch (reg) {
            case 0:
                co_await idle(2);
                to = static_cast<std::uint32_t>(static_cast<std::int16_t>(irc));
                break;
            case 1: {
                const std::uint32_t high = co_await ext();
                to = high << 16 | irc;
                break;
            }
            case 2:
                co_await idle(2);
                to = fetch - 2 + static_cast<std::uint32_t>(static_cast<std::int16_t>(irc));
                break;
            default:
                co_await idle(6);
                to = fetch - 2 + index(irc);
                break;
            }
        }
        const std::uint32_t back = at + (mode == 2 ? 2 : mode == 7 && reg == 1 ? 6 : 4);
        fetch = to;
        co_await prefetch();
        if (jsr)
            co_await push(back);
        co_await next_op();
    }

    // ---------------------------------------------------------------- line 5: ADDQ, SUBQ, Scc, DBcc

    Task<void> line5(std::uint16_t op) {
        const int mode = op >> 3 & 7, reg = op & 7, sz = op >> 6 & 3;
        if (sz == 3) {
            const int cc = op >> 8 & 15;
            if (mode == 1) { // DBcc
                if (condition(cc)) {
                    co_await idle(4);
                    co_await ext();
                    co_await next_op();
                    co_return;
                }
                const std::uint32_t base = fetch - 2;
                const std::uint32_t disp = static_cast<std::uint32_t>(static_cast<std::int16_t>(irc));
                const std::uint16_t n = static_cast<std::uint16_t>(d[reg] - 1);
                set_d(reg, 2, n);
                co_await idle(2);
                if (n != 0xffff) {
                    co_await jump(base + disp);
                    co_return;
                }
                co_await ext();
                co_await next_op();
                co_return;
            }
            if (mode == 7 && reg > 1) {
                co_await illegal();
                co_return;
            }
            const std::uint32_t v = condition(cc) ? 0xff : 0;
            if (mode == 0) {
                set_d(reg, 1, v);
                co_await next_op();
                if (v)
                    co_await idle(2);
                co_return;
            }
            std::uint32_t where = 0;
            co_await operand(mode, reg, 1, where);
            co_await next_op_then_write(where, 1, v);
            co_return;
        }
        const int size = sz == 0 ? 1 : sz == 1 ? 2 : 4;
        if ((mode == 1 && size == 1) || (mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        std::uint32_t q = op >> 9 & 7;
        if (!q)
            q = 8;
        const bool subtract = op & 0x100;
        if (mode == 1) { // the whole register, no flags
            a[reg] = subtract ? a[reg] - q : a[reg] + q;
            co_await next_op();
            co_await idle(size == 4 ? 2 : 4);
            co_return;
        }
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, size, where);
        const std::uint32_t r = subtract ? sub(q, v, size) : add(q, v, size);
        if (mode == 0) {
            set_d(reg, size, r);
            co_await next_op();
            if (size == 4)
                co_await idle(4);
            co_return;
        }
        co_await next_op_then_write(where, size, r);
    }

    // ---------------------------------------------------------------- line 6: Bcc, BRA, BSR

    Task<void> branch(std::uint16_t op) {
        const int cc = op >> 8 & 15;
        const std::uint32_t base = fetch - 2;
        std::uint32_t disp = static_cast<std::uint32_t>(static_cast<std::int8_t>(op & 0xff));
        const bool word = (op & 0xff) == 0;
        if (word)
            disp = static_cast<std::uint32_t>(static_cast<std::int16_t>(irc));
        if (cc == 1) { // BSR
            co_await idle(2);
            co_await push(word ? base + 2 : base);
            co_await jump(base + disp);
            co_return;
        }
        if (condition(cc)) {
            co_await idle(2);
            co_await jump(base + disp);
            co_return;
        }
        co_await idle(4);
        if (word)
            co_await ext();
        co_await next_op();
    }

    // ---------------------------------------------------------------- line 8: OR, DIVU, DIVS, SBCD

    Task<void> line8(std::uint16_t op, int mode, int reg, int dreg) {
        const int opmode = op >> 6 & 7;
        if (opmode == 3 || opmode == 7) {
            co_await divide(mode, reg, dreg, opmode == 7);
            co_return;
        }
        if (opmode == 4 && mode < 2) {
            co_await bcd(op, false);
            co_return;
        }
        co_await logic_op(op, mode, reg, dreg, 0);
    }

    // OR, AND, EOR: with Dn as destination (opmode 0 to 2) or as source.
    Task<void> logic_op(std::uint16_t op, int mode, int reg, int dreg, int kind) {
        const int opmode = op >> 6 & 7, size = 1 << (opmode & 3);
        const bool to_memory = opmode & 4;
        if ((mode == 1 && kind != 2) || (to_memory && kind != 2 && (mode < 2 || (mode == 7 && reg > 1))) ||
            (kind == 2 && (mode == 1 || (mode == 7 && reg > 1))) || (mode == 7 && reg > 4)) {
            co_await illegal();
            co_return;
        }
        auto apply = [&](std::uint32_t x, std::uint32_t y) { return kind == 0 ? x | y : kind == 1 ? x & y : x ^ y; };
        if (!to_memory) {
            const std::uint32_t v = co_await operand(mode, reg, size);
            const std::uint32_t r = apply(d[dreg], v);
            set_d(dreg, size, r);
            logic(r, size);
            co_await next_op();
            if (size == 4)
                co_await idle(mode == 0 || (mode == 7 && reg == 4) ? 4 : 2);
            co_return;
        }
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, size, where);
        const std::uint32_t r = apply(v, d[dreg]);
        logic(r, size);
        if (mode == 0) { // EOR Dn,Dn
            set_d(reg, size, r);
            co_await next_op();
            if (size == 4)
                co_await idle(4);
            co_return;
        }
        co_await next_op_then_write(where, size, r);
    }

    Task<void> divide(int mode, int reg, int dreg, bool is_signed) {
        if (mode == 1 || (mode == 7 && reg > 4)) {
            co_await illegal();
            co_return;
        }
        const std::uint32_t divisor = co_await operand(mode, reg, 2);
        const std::uint32_t dividend = d[dreg];
        if (divisor == 0) {
            sr &= ~(NF | ZF | VF | CF);
            co_await idle(4);
            co_await exception(5, pc() + 2, 0);
            co_return;
        }
        int clocks = 0;
        if (!is_signed) {
            const std::uint32_t q = dividend / divisor;
            clocks = divu_clocks(dividend, static_cast<std::uint16_t>(divisor));
            if (q > 0xffff) {
                sr = static_cast<std::uint16_t>((sr & ~CF) | VF);
            } else {
                d[dreg] = (dividend % divisor) << 16 | q;
                set_flag(NF, q & 0x8000);
                set_flag(ZF, q == 0);
                sr &= ~(VF | CF);
            }
        } else {
            const std::int32_t s = static_cast<std::int32_t>(dividend);
            const std::int32_t v = static_cast<std::int16_t>(divisor);
            clocks = divs_clocks(s, static_cast<std::int16_t>(v));
            const std::int64_t q = std::int64_t(s) / v, rem = std::int64_t(s) % v;
            if (q > 32767 || q < -32768) {
                sr = static_cast<std::uint16_t>((sr & ~CF) | VF);
            } else {
                d[dreg] = static_cast<std::uint32_t>((rem & 0xffff) << 16 | (q & 0xffff));
                set_flag(NF, q < 0);
                set_flag(ZF, q == 0);
                sr &= ~(VF | CF);
            }
        }
        co_await idle(clocks);
        co_await next_op();
    }
    // The clocks of the divisions after the opcode and the operand: they depend on the numbers, as the
    // microcode subtracts bit by bit.
    static int divu_clocks(std::uint32_t dividend, std::uint16_t divisor) {
        const std::uint32_t high = std::uint32_t(divisor) << 16;
        if (dividend >= high)
            return 6;
        int clocks = 72;
        for (int i = 0; i < 15; i++) {
            const bool top = dividend & 0x80000000;
            dividend <<= 1;
            if (top)
                dividend -= high;
            else {
                clocks += 4;
                if (dividend >= high) {
                    dividend -= high;
                    clocks -= 2;
                }
            }
        }
        return clocks;
    }
    static int divs_clocks(std::int32_t dividend, std::int16_t divisor) {
        const bool negative = dividend < 0, other = (dividend < 0) != (divisor < 0);
        const std::uint32_t num = negative ? 0u - std::uint32_t(dividend) : std::uint32_t(dividend);
        const std::uint32_t den = divisor < 0 ? 0u - std::uint32_t(std::int32_t(divisor)) : std::uint32_t(divisor);
        const std::uint32_t q = num / den;
        if ((num >> 16) >= den || q > (other ? 0x8000u : 0x7fffu))
            return negative ? 14 : 12;
        int clocks = 116 + (negative ? 4 : 0) + (other ? 2 : 0);
        for (int bit = 1; bit < 16; bit++)
            if (!(q >> bit & 1))
                clocks += 2;
        return clocks;
    }

    // ABCD and SBCD, registers or -(An) to -(An).
    Task<void> bcd(std::uint16_t op, bool add_op) {
        const int rx = op & 7, ry = op >> 9 & 7;
        if (!(op & 8)) {
            const std::uint32_t r = add_op ? bcd_add(d[rx], d[ry]) : bcd_sub(d[rx], d[ry]);
            set_d(ry, 1, r);
            co_await next_op();
            co_await idle(2);
            co_return;
        }
        co_await idle(2);
        a[rx] -= step(rx, 1);
        const std::uint32_t s = co_await read(a[rx], 1);
        a[ry] -= step(ry, 1);
        const std::uint32_t t = co_await read(a[ry], 1);
        const std::uint32_t r = add_op ? bcd_add(s, t) : bcd_sub(s, t);
        co_await next_op_then_write(a[ry], 1, r);
    }
    // Decimal arithmetic: the binary sum or difference, then the decimal correction of each digit that
    // carried. Bytes that are not decimal come out as the chip gives them, as do N and V.
    std::uint32_t bcd_add(std::uint32_t s, std::uint32_t t) {
        s &= 0xff, t &= 0xff;
        const std::uint32_t sum = s + t + flag(XF);
        const std::uint32_t binary = ((s & t) | (~sum & (s | t))) & 0x88;       // the carries out of each digit
        const std::uint32_t decimal = (((sum + 0x66) ^ sum) & 0x110) >> 1;     // the digits over 9
        const std::uint32_t carries = binary | decimal;
        const std::uint32_t r = sum + carries - (carries >> 2);                // 6 for each digit that carried
        const bool carry = (binary | (sum & ~r)) & 0x80;
        set_flag(CF, carry);
        set_flag(XF, carry);
        set_flag(VF, ~sum & r & 0x80);
        set_flag(NF, r & 0x80);
        if (r & 0xff)
            sr &= ~ZF;
        return r & 0xff;
    }
    std::uint32_t bcd_sub(std::uint32_t s, std::uint32_t t) { // t - s - X
        s &= 0xff, t &= 0xff;
        const std::uint32_t diff = t - s - flag(XF);
        const std::uint32_t borrows = ((~t & s) | (diff & (~t | s))) & 0x88;
        const std::uint32_t r = diff - (borrows - (borrows >> 2));
        const bool borrow = (borrows | (~diff & r)) & 0x80;
        set_flag(CF, borrow);
        set_flag(XF, borrow);
        set_flag(VF, diff & ~r & 0x80);
        set_flag(NF, r & 0x80);
        if (r & 0xff)
            sr &= ~ZF;
        return r & 0xff;
    }

    // ---------------------------------------------------------------- lines 9 and D: SUB, ADD and their kin

    Task<void> addsub(std::uint16_t op, bool is_add) {
        const int mode = op >> 3 & 7, reg = op & 7, dreg = op >> 9 & 7, opmode = op >> 6 & 7;
        if (opmode == 3 || opmode == 7) { // ADDA, SUBA: the whole address register, no flags
            const int size = opmode == 3 ? 2 : 4;
            if (mode == 7 && reg > 4) {
                co_await illegal();
                co_return;
            }
            const std::uint32_t v = static_cast<std::uint32_t>(sext(co_await operand(mode, reg, size), size));
            a[dreg] = is_add ? a[dreg] + v : a[dreg] - v;
            co_await next_op();
            co_await idle(size == 2 || mode == 0 || mode == 1 || (mode == 7 && reg == 4) ? 4 : 2);
            co_return;
        }
        const int size = 1 << (opmode & 3);
        if ((opmode & 4) && mode < 2) { // ADDX, SUBX
            co_await extended(op, size, is_add);
            co_return;
        }
        if ((mode == 1 && size == 1) || (mode == 7 && reg > 4) || ((opmode & 4) && mode == 7 && reg > 1)) {
            co_await illegal();
            co_return;
        }
        if (!(opmode & 4)) {
            const std::uint32_t v = co_await operand(mode, reg, size);
            const std::uint32_t r = is_add ? add(v, d[dreg], size) : sub(v, d[dreg], size);
            set_d(dreg, size, r);
            co_await next_op();
            if (size == 4)
                co_await idle(mode == 0 || mode == 1 || (mode == 7 && reg == 4) ? 4 : 2);
            co_return;
        }
        std::uint32_t where = 0;
        const std::uint32_t v = co_await operand(mode, reg, size, where);
        const std::uint32_t r = is_add ? add(d[dreg], v, size) : sub(d[dreg], v, size);
        co_await next_op_then_write(where, size, r);
    }

    Task<void> extended(std::uint16_t op, int size, bool is_add) {
        const int rx = op & 7, ry = op >> 9 & 7;
        if (!(op & 8)) {
            const std::uint32_t r = is_add ? add(d[rx], d[ry], size, true) : sub(d[rx], d[ry], size, true);
            set_d(ry, size, r);
            co_await next_op();
            if (size == 4)
                co_await idle(4);
            co_return;
        }
        co_await idle(2);
        const std::uint32_t s = co_await read_down(rx, size);
        const std::uint32_t t = co_await read_down(ry, size);
        const std::uint32_t r = is_add ? add(s, t, size, true) : sub(s, t, size, true);
        if (size < 4) {
            co_await next_op_then_write(a[ry], size, r);
            co_return;
        }
        co_await write(a[ry] + 2, 2, r);
        co_await prefetch_only();
        co_await write(a[ry], 2, r >> 16);
        ir = irc_next_;
    }
    // -(An) of ADDX and SUBX: a long word comes low word first, the register going down a word at a time.
    Task<std::uint32_t> read_down(int reg, int size) {
        if (size < 4) {
            a[reg] -= step(reg, size);
            co_return co_await read(a[reg], size);
        }
        a[reg] -= 2;
        const std::uint32_t low = co_await read(a[reg], 2);
        a[reg] -= 2;
        co_return (co_await read(a[reg], 2)) << 16 | low;
    }

    // ---------------------------------------------------------------- line B: CMP, CMPA, CMPM, EOR

    Task<void> line11(std::uint16_t op, int mode, int reg, int dreg) {
        const int opmode = op >> 6 & 7;
        if (opmode == 3 || opmode == 7) { // CMPA
            const int size = opmode == 3 ? 2 : 4;
            if (mode == 7 && reg > 4) {
                co_await illegal();
                co_return;
            }
            const std::uint32_t v = static_cast<std::uint32_t>(sext(co_await operand(mode, reg, size), size));
            sub(v, a[dreg], 4, false, true);
            co_await next_op();
            co_await idle(2);
            co_return;
        }
        const int size = 1 << (opmode & 3);
        if (opmode < 3) { // CMP
            if ((mode == 1 && size == 1) || (mode == 7 && reg > 4)) {
                co_await illegal();
                co_return;
            }
            const std::uint32_t v = co_await operand(mode, reg, size);
            sub(v, d[dreg], size, false, true);
            co_await next_op();
            if (size == 4)
                co_await idle(2);
            co_return;
        }
        if (mode == 1) { // CMPM (Ay)+,(Ax)+: each register goes up before its read
            a[reg] += step(reg, size);
            const std::uint32_t s = co_await read(a[reg] - step(reg, size), size);
            a[dreg] += step(dreg, size);
            const std::uint32_t t = co_await read(a[dreg] - step(dreg, size), size);
            sub(s, t, size, false, true);
            co_await next_op();
            co_return;
        }
        co_await logic_op(op, mode, reg, dreg, 2);
    }

    // ---------------------------------------------------------------- line C: AND, MULU, MULS, ABCD, EXG

    Task<void> line12(std::uint16_t op, int mode, int reg, int dreg) {
        const int opmode = op >> 6 & 7;
        if (opmode == 3 || opmode == 7) {
            if (mode == 1 || (mode == 7 && reg > 4)) {
                co_await illegal();
                co_return;
            }
            const std::uint32_t v = co_await operand(mode, reg, 2);
            int clocks = 34;
            if (opmode == 3) {
                d[dreg] = (d[dreg] & 0xffff) * v;
                for (std::uint32_t b = v; b; b >>= 1)
                    clocks += (b & 1) * 2;
            } else {
                d[dreg] = static_cast<std::uint32_t>(std::int32_t(static_cast<std::int16_t>(d[dreg])) *
                                                     static_cast<std::int16_t>(v));
                for (std::uint32_t b = ((v << 1) ^ v) & 0xffff; b; b >>= 1)
                    clocks += (b & 1) * 2;
            }
            logic(d[dreg], 4);
            co_await next_op();
            co_await idle(clocks);
            co_return;
        }
        if (opmode == 4 && mode < 2) {
            co_await bcd(op, true);
            co_return;
        }
        if ((opmode == 5 && mode < 2) || (opmode == 6 && mode == 1)) { // EXG
            std::uint32_t *x = nullptr, *y = nullptr;
            if (opmode == 5 && mode == 0)
                x = &d[dreg], y = &d[reg];
            else if (opmode == 5)
                x = &a[dreg], y = &a[reg];
            else
                x = &d[dreg], y = &a[reg];
            std::swap(*x, *y);
            co_await next_op();
            co_await idle(2);
            co_return;
        }
        co_await logic_op(op, mode, reg, dreg, 1);
    }

    // ---------------------------------------------------------------- line E: shifts and rotates

    Task<void> shift(std::uint16_t op) {
        const int sz = op >> 6 & 3;
        if (sz == 3) { // one bit of a word in memory
            const int mode = op >> 3 & 7, reg = op & 7, kind = op >> 9 & 3;
            if ((op & 0x800) || mode < 2 || (mode == 7 && reg > 1)) {
                co_await illegal();
                co_return;
            }
            std::uint32_t where = 0;
            const std::uint32_t v = co_await operand(mode, reg, 2, where);
            const std::uint32_t r = shift_value(kind, op & 0x100, v, 1, 2);
            co_await next_op_then_write(where, 2, r);
            co_return;
        }
        const int size = sz == 0 ? 1 : sz == 1 ? 2 : 4, reg = op & 7, kind = op >> 3 & 3;
        int n = op >> 9 & 7;
        if (op & 0x20)
            n = static_cast<int>(d[n] & 63);
        else if (!n)
            n = 8;
        const std::uint32_t r = shift_value(kind, op & 0x100, d[reg], n, size);
        set_d(reg, size, r);
        co_await next_op();
        co_await idle((size == 4 ? 4 : 2) + 2 * n);
    }

    // ASx, LSx, ROXx, ROx by n bits, to the left when `left`.
    std::uint32_t shift_value(int kind, bool left, std::uint32_t v, int n, int size) {
        const std::uint32_t m = mask(size), top = msb(size);
        v &= m;
        bool c = false, x = flag(XF), overflow = false;
        if (n == 0) {
            c = kind == 2 ? x : false;
            nz(v, size);
            set_flag(VF, false);
            set_flag(CF, c);
            return v;
        }
        for (int i = 0; i < n; i++) {
            if (left) {
                c = v & top;
                const bool before = v & top;
                std::uint32_t in = 0;
                if (kind == 2)
                    in = x;
                else if (kind == 3)
                    in = c;
                v = ((v << 1) | in) & m;
                if (kind == 0 && before != bool(v & top))
                    overflow = true;
            } else {
                c = v & 1;
                std::uint32_t in = 0;
                if (kind == 0)
                    in = v & top;
                else if (kind == 2)
                    in = x ? top : 0;
                else if (kind == 3)
                    in = c ? top : 0;
                v = (v >> 1) | in;
            }
            if (kind == 2)
                x = c;
        }
        nz(v, size);
        set_flag(VF, overflow);
        set_flag(CF, c);
        if (kind != 3)
            set_flag(XF, kind == 2 ? x : c);
        return v;
    }
};

} // namespace theseus::m68k
