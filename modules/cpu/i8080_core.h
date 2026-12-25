// The 8080A and the 8085A without their pins: the registers, and the instructions as the machine cycles they take.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From Intel's 8080 Microcomputer Systems User's Manual and the MCS-80/85 Family User's Manual: the states of each
// instruction, the machine cycles they are made of, and the status that each cycle shows.
//
//   fetch      M1, four states; some instructions add one (8080) or two (8085) states without the bus
//   read       memory, stack and input reads, three states each; writes the same
//   idle       the second and third machine cycles of DAD, and the restart of an 8085 interrupt, use no bus
//   halt       HLT ends with a machine cycle that lasts until an interrupt or a reset
//   interrupt  the opcode comes from the bus in an acknowledge cycle, and the program counter stays; the bytes of
//              a CALL come in acknowledge cycles too. TRAP and RST 5.5 to 7.5 of the 8085 need no bus
//
// Where the two differ (the states of jumps, calls and returns, the flags of ANA, the 8085's RIM and SIM and its
// ten instructions that Intel left out of its manual), `model` decides. The owner of the core runs it: it does
// `cycle` on the bus, sets the interrupt inputs as the last state finds them, and calls next() with the byte read.
#pragma once

#include <coroutine>
#include <cstdint>
#include <exception>

namespace theseus::i8080 {

enum : std::uint8_t { CF = 1, VF = 2, PF = 4, AF = 16, KF = 32, ZF = 64, SF = 128 }; // V and K: 8085 only

enum class Model : std::uint8_t { i8080, i8085 };

// One machine cycle, or some states without one.
struct Cycle {
    enum Kind : std::uint8_t {
        Fetch,       // M1: the opcode
        Read,        // memory
        Write,       // memory
        StackRead,   // memory, at SP
        StackWrite,  // memory, at SP
        Input,       // I/O: the port is on both halves of the address
        Output,      // I/O
        Acknowledge, // INTA: the opcode, or an operand, of the instruction of an interrupt
        Restart,     // 8085: the fetch of TRAP and RST 5.5 to 7.5, without the bus
        Halt,        // until an interrupt
        Idle,        // a machine cycle without the bus: DAD
        Internal,    // states that end the fetch: T4 and T5 of the 8080, T5 and T6 of the 8085
    };
    std::uint16_t address = 0;
    std::uint8_t data = 0; // to write
    Kind kind = Fetch;
    std::uint8_t states = 3;
    bool first = false; // the fetch begins an instruction
    bool code = false;  // the byte is part of an instruction: opcode or operand
    bool halted = false; // the 8080 shows HLTA in an interrupt acknowledge that ends a halt

    bool reads() const { return kind <= Read || kind == StackRead || kind == Input || kind == Acknowledge; }
    bool writes() const { return kind == Write || kind == StackWrite || kind == Output; }
    bool bus() const { return kind < Restart; } // a cycle with an address and a strobe
    bool memory() const { return kind <= StackWrite; }
};

// 8080 status byte, given out at the start of each machine cycle.
enum : std::uint8_t { INTA = 1, WO = 2, STACK = 4, HLTA = 8, OUT = 16, M1 = 32, INP = 64, MEMR = 128 };

inline std::uint8_t status(const Cycle &c) {
    switch (c.kind) {
    case Cycle::Fetch: return MEMR | M1 | WO;
    case Cycle::Read: return MEMR | WO;
    case Cycle::Write: return 0;
    case Cycle::StackRead: return MEMR | STACK | WO;
    case Cycle::StackWrite: return STACK;
    case Cycle::Input: return INP | WO;
    case Cycle::Output: return OUT;
    case Cycle::Acknowledge: return INTA | WO | (c.first ? M1 : 0) | (c.halted ? HLTA : 0);
    case Cycle::Halt: return HLTA | WO | MEMR;
    default: return WO;
    }
}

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

class Core {
  public:
    explicit Core(Model m) : model(m) {}
    Core(const Core &) = delete;
    Core &operator=(const Core &) = delete;
    ~Core() { end(); }

    const Model model;
    std::uint8_t a = 0, f = 2, b = 0, c = 0, d = 0, e = 0, h = 0, l = 0;
    std::uint16_t sp = 0, pc = 0;
    bool inte = false;    // interrupts enabled: the INTE pin of the 8080
    Cycle cycle;          // the one asked for now
    std::uint16_t at = 0; // address of the instruction now running
    std::uint64_t count = 0;

    // Inputs, as the last state of an instruction finds them.
    bool intr = false;               // INT, INTR
    bool trap = false;               // 8085: TRAP has risen, and stays high; cleared when taken
    bool rst75 = false;              // 8085: RST 7.5 has risen; cleared when taken, or by SIM
    bool rst65 = false, rst55 = false; // 8085: their levels
    bool sid = false;                // 8085: the serial input
    // 8085 outputs and state.
    bool sod = false;
    std::uint8_t masks = 7; // RST 7.5, 6.5, 5.5 masked

    // Starts at 0, as after RESET; without it, at PC with nothing else changed.
    void begin(bool reset = true) {
        end();
        program_ = run(reset);
        program_.handle.resume();
    }
    void end() {
        if (program_.handle)
            program_.handle.destroy();
        program_ = {};
    }
    bool running() const { return bool(program_.handle); }
    void next(std::uint8_t byte) {
        data_ = byte;
        program_.handle.resume();
    }
    // An interrupt would be taken at the end of this instruction, or ends a halt.
    bool pending() const {
        if (model == Model::i8080)
            return intr && inte && !ei_delay_;
        return trap || (inte && !ei_delay_ && ((rst75 && !(masks & 4)) || (rst65 && !(masks & 2)) ||
                                              (rst55 && !(masks & 1)) || intr));
    }
    std::uint16_t bc() const { return pair(b, c); }
    std::uint16_t de() const { return pair(d, e); }
    std::uint16_t hl() const { return pair(h, l); }
    std::uint8_t flags() const { return model == Model::i8080 ? static_cast<std::uint8_t>((f & 0xd5) | 2) : f; }

  private:
    Program program_;
    std::uint8_t data_ = 0;
    bool ei_delay_ = false;     // EI: interrupts wait for the end of the next instruction
    bool acknowledging_ = false; // operands come in INTA cycles, at a program counter that stays
    bool trap_inte_ = false;    // 8085: INTE as it was before TRAP
    bool after_trap_ = false;   // and RIM gives it once

    struct Await {
        Core *c;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<>) const noexcept {}
        std::uint8_t await_resume() const noexcept { return c->data_; }
    };
    Await ask(Cycle::Kind k, std::uint16_t address, std::uint8_t data = 0, int states = 3) {
        cycle = Cycle{address, data, k, static_cast<std::uint8_t>(states)};
        return {this};
    }
    Await read(std::uint16_t a) { return ask(Cycle::Read, a); }
    Await write(std::uint16_t a, std::uint8_t v) { return ask(Cycle::Write, a, v); }
    Await operand() {
        Await w = acknowledging_ ? ask(Cycle::Acknowledge, pc) : ask(Cycle::Read, pc++);
        cycle.code = true;
        return w;
    }
    Await pop() { return ask(Cycle::StackRead, sp++); }
    Await push(std::uint8_t v) { return ask(Cycle::StackWrite, --sp, v); }
    Await idle() { return ask(Cycle::Idle, pc); }
    Await internal(int states) { return ask(Cycle::Internal, pc, 0, states); }

    static std::uint16_t pair(std::uint8_t hi, std::uint8_t lo) { return static_cast<std::uint16_t>(hi << 8 | lo); }
    void set_bc(std::uint16_t v) { b = static_cast<std::uint8_t>(v >> 8), c = static_cast<std::uint8_t>(v); }
    void set_de(std::uint16_t v) { d = static_cast<std::uint8_t>(v >> 8), e = static_cast<std::uint8_t>(v); }
    void set_hl(std::uint16_t v) { h = static_cast<std::uint8_t>(v >> 8), l = static_cast<std::uint8_t>(v); }
    std::uint16_t rp(int n) const { return n == 0 ? bc() : n == 1 ? de() : n == 2 ? hl() : sp; }
    void set_rp(int n, std::uint16_t v) {
        if (n == 0)
            set_bc(v);
        else if (n == 1)
            set_de(v);
        else if (n == 2)
            set_hl(v);
        else
            sp = v;
    }
    // The registers by their number in the opcode; 6 is memory, which the caller does on the bus.
    std::uint8_t &reg(int n) {
        std::uint8_t *const r[8] = {&b, &c, &d, &e, &h, &l, &data_, &a};
        return *r[n];
    }
    bool i8085() const { return model == Model::i8085; }

    // ---------------------------------------------------------------- arithmetic

    static bool parity(std::uint8_t v) {
        v ^= v >> 4;
        v ^= v >> 2;
        v ^= v >> 1;
        return !(v & 1);
    }
    void szp(std::uint8_t v, std::uint8_t keep) {
        f = static_cast<std::uint8_t>((f & keep) | (v & SF) | (v ? 0 : ZF) | (parity(v) ? PF : 0));
    }
    // 8085: V is the signed overflow, and K follows it and the sign.
    void overflow(bool v) {
        if (!i8085())
            return;
        f = static_cast<std::uint8_t>((f & ~(VF | KF)) | (v ? VF : 0) | ((bool(f & SF) != v) ? KF : 0));
    }
    // A + v + carry; subtraction adds the complement, so that AC is the carry out of bit 3 as on the chip.
    std::uint8_t add(std::uint8_t x, std::uint8_t v, int carry, bool subtract) {
        const std::uint8_t w = subtract ? static_cast<std::uint8_t>(~v) : v;
        const int in = subtract ? !carry : carry;
        const int r = x + w + in;
        const std::uint8_t out = static_cast<std::uint8_t>(r);
        szp(out, 0);
        if (((x & 15) + (w & 15) + in) > 15)
            f |= AF;
        if (subtract ? !(r & 0x100) : (r & 0x100))
            f |= CF;
        overflow(((x ^ out) & (w ^ out) & 0x80) != 0);
        return out;
    }
    void alu(int op, std::uint8_t v) {
        switch (op) {
        case 0: a = add(a, v, 0, false); break;          // ADD
        case 1: a = add(a, v, f & CF, false); break;     // ADC
        case 2: a = add(a, v, 0, true); break;           // SUB
        case 3: a = add(a, v, f & CF, true); break;      // SBB
        case 4: {                                        // ANA
            const bool half = i8085() ? true : ((a | v) & 8) != 0;
            a &= v;
            szp(a, 0);
            if (half)
                f |= AF;
            overflow(false);
            break;
        }
        case 5: a ^= v, szp(a, 0), overflow(false); break; // XRA
        case 6: a |= v, szp(a, 0), overflow(false); break; // ORA
        default: add(a, v, 0, true); break;                // CMP
        }
    }
    std::uint8_t inr(std::uint8_t v) {
        const std::uint8_t r = static_cast<std::uint8_t>(v + 1);
        szp(r, CF);
        if (!(r & 15))
            f |= AF;
        overflow(r == 0x80);
        return r;
    }
    std::uint8_t dcr(std::uint8_t v) {
        const std::uint8_t r = static_cast<std::uint8_t>(v - 1);
        szp(r, CF);
        if ((v & 15) != 0) // the chip adds FF: the low digit carries unless it was 0
            f |= AF;
        overflow(r == 0x7f);
        return r;
    }
    void daa() {
        int add6 = 0;
        bool carry = f & CF;
        if (f & AF || (a & 15) > 9)
            add6 = 6;
        if (carry || a > 0x99) {
            add6 |= 0x60;
            carry = true;
        }
        const bool half = (a & 15) + (add6 & 15) > 15;
        a = static_cast<std::uint8_t>(a + add6);
        szp(a, 0);
        f |= (carry ? CF : 0) | (half ? AF : 0);
    }
    bool condition(int n) const {
        switch (n) {
        case 0: return !(f & ZF);
        case 1: return f & ZF;
        case 2: return !(f & CF);
        case 3: return f & CF;
        case 4: return !(f & PF);
        case 5: return f & PF;
        case 6: return !(f & SF);
        default: return f & SF;
        }
    }
    void step16(int n, int by) { // INX, DCX; the 8085 sets K when the pair wraps
        const std::uint16_t v = static_cast<std::uint16_t>(rp(n) + by);
        set_rp(n, v);
        if (i8085())
            f = static_cast<std::uint8_t>((f & ~KF) | ((by > 0 ? v == 0 : v == 0xffff) ? KF : 0));
    }
    // States of M1: 4, or 5 (8080) and 6 (8085) for the instructions that change a pair or the program counter
    // without memory, and for MOV and INR, DCR between registers on the 8080.
    int fetch_states(std::uint8_t op) const {
        const bool longer = (op & 0xc7) == 0x03 || (op & 0xc7) == 0xc0 || (op & 0xc7) == 0xc4 || (op & 0xcf) == 0xc5 ||
                            (op & 0xc7) == 0xc7 || op == 0xcd || op == 0xe9 || op == 0xf9 ||
                            (i8085() ? op == 0xcb : (op & 0xcf) == 0xcd); // RSTV; the copies of CALL
        if (i8085())
            return longer ? 6 : 4;
        const bool regs = (op >= 0x40 && op < 0x80 && (op & 7) != 6 && (op & 0x38) != 0x30) ||
                          ((op & 0xc6) == 0x04 && (op & 0x38) != 0x30);
        return longer || regs ? 5 : 4;
    }

    // ---------------------------------------------------------------- the instructions

    Program run(bool reset) {
        if (reset) {
            pc = 0;
            inte = ei_delay_ = false;
            if (i8085()) {
                masks = 7;
                sod = trap = rst75 = false;
            }
        }
        for (;;) {
            std::uint8_t op;
            acknowledging_ = false;
            const bool halted = cycle.kind == Cycle::Halt;
            if (pending()) {
                const bool was = inte;
                inte = false;
                int vector = -1; // the 8085's own restarts
                if (i8085()) {
                    if (trap)
                        vector = 0x24, trap = false, trap_inte_ = was, after_trap_ = true;
                    else if (rst75 && !(masks & 4))
                        vector = 0x3c, rst75 = false;
                    else if (rst65 && !(masks & 2))
                        vector = 0x34;
                    else if (rst55 && !(masks & 1))
                        vector = 0x2c;
                }
                at = pc;
                if (vector >= 0) {
                    co_await ask(Cycle::Restart, pc, 0, 6);
                    co_await push(static_cast<std::uint8_t>(pc >> 8));
                    co_await push(static_cast<std::uint8_t>(pc));
                    pc = static_cast<std::uint16_t>(vector);
                    continue;
                }
                acknowledging_ = true;
                cycle = Cycle{pc, 0, Cycle::Acknowledge, 4, true, true, halted && !i8085()};
                op = co_await Await{this};
            } else {
                if (ei_delay_)
                    ei_delay_ = false, inte = true; // the INTE pin goes high as the next instruction begins
                at = pc;
                count++;
                cycle = Cycle{pc++, 0, Cycle::Fetch, 4, true, true};
                op = co_await Await{this};
            }
            if (const int more = fetch_states(op) - 4)
                co_await internal(more);

            const int x = op >> 6, y = op >> 3 & 7, z = op & 7;
            if (x == 1) {
                if (op == 0x76) { // HLT
                    cycle = Cycle{pc, 0, Cycle::Halt, static_cast<std::uint8_t>(i8085() ? 1 : 3)};
                    co_await Await{this};
                    continue;
                }
                if (z == 6)
                    reg(y) = co_await read(hl());
                else if (y == 6)
                    co_await write(hl(), reg(z));
                else
                    reg(y) = reg(z);
                continue;
            }
            if (x == 2) {
                alu(y, z == 6 ? co_await read(hl()) : reg(z));
                continue;
            }
            if (x == 0) {
                switch (z) {
                case 0:
                    if (i8085() && y == 4) { // RIM: after TRAP, once, INTE as it was before
                        const bool ie = after_trap_ ? trap_inte_ : inte;
                        a = static_cast<std::uint8_t>((sid ? 0x80 : 0) | (rst75 ? 0x40 : 0) | (rst65 ? 0x20 : 0) |
                                                      (rst55 ? 0x10 : 0) | (ie ? 8 : 0) | masks);
                        after_trap_ = false;
                    } else if (i8085() && y == 6) { // SIM
                        if (a & 8)
                            masks = a & 7;
                        if (a & 0x10)
                            rst75 = false;
                        if (a & 0x40)
                            sod = a & 0x80;
                    } else if (i8085() && y == 1) { // DSUB: HL - BC
                        const int r = hl() - bc();
                        const std::uint16_t v = static_cast<std::uint16_t>(r);
                        szp(static_cast<std::uint8_t>(v), 0);
                        f = static_cast<std::uint8_t>((f & ~(SF | ZF)) | (v >> 8 & SF) | (v ? 0 : ZF) | (r < 0 ? CF : 0) |
                                                      ((l & 15) < (c & 15) ? 0 : AF));
                        overflow(((hl() ^ bc()) & (hl() ^ v) & 0x8000) != 0);
                        set_hl(v);
                        co_await idle();
                        co_await idle();
                    } else if (i8085() && y == 2) { // ARHL
                        f = static_cast<std::uint8_t>((f & ~CF) | (l & 1));
                        set_hl(static_cast<std::uint16_t>((hl() >> 1) | (hl() & 0x8000)));
                        co_await idle();
                    } else if (i8085() && y == 3) { // RDEL
                        const int r = de() << 1 | (f & CF);
                        f = static_cast<std::uint8_t>((f & ~(CF | VF)) | ((r >> 16) & 1) |
                                                      (((r >> 16) ^ (r >> 15)) & 1 ? VF : 0));
                        set_de(static_cast<std::uint16_t>(r));
                        co_await idle();
                        co_await idle();
                    } else if (i8085() && (y == 5 || y == 7)) { // LDHI, LDSI
                        const std::uint8_t n = co_await operand();
                        set_de(static_cast<std::uint16_t>((y == 5 ? hl() : sp) + n));
                        co_await idle();
                    }
                    break; // NOP and its copies
                case 1:
                    if (y & 1) { // DAD
                        const int r = hl() + rp(y >> 1);
                        set_hl(static_cast<std::uint16_t>(r));
                        f = static_cast<std::uint8_t>((f & ~CF) | (r >> 16));
                        co_await idle();
                        co_await idle();
                    } else { // LXI
                        const std::uint8_t lo = co_await operand();
                        const std::uint8_t hi = co_await operand();
                        set_rp(y >> 1, pair(hi, lo));
                    }
                    break;
                case 2: {
                    if (y < 4) { // STAX, LDAX
                        const std::uint16_t to = y >> 1 ? de() : bc();
                        if (y & 1)
                            a = co_await read(to);
                        else
                            co_await write(to, a);
                        break;
                    }
                    const std::uint8_t lo = co_await operand();
                    const std::uint8_t hi = co_await operand();
                    std::uint16_t to = pair(hi, lo);
                    if (y == 4) { // SHLD
                        co_await write(to++, l);
                        co_await write(to, h);
                    } else if (y == 5) { // LHLD
                        l = co_await read(to++);
                        h = co_await read(to);
                    } else if (y == 6) { // STA
                        co_await write(to, a);
                    } else { // LDA
                        a = co_await read(to);
                    }
                    break;
                }
                case 3: step16(y >> 1, y & 1 ? -1 : 1); break; // INX, DCX
                case 4:
                case 5:
                    if (y == 6) {
                        const std::uint8_t v = co_await read(hl());
                        co_await write(hl(), z == 4 ? inr(v) : dcr(v));
                    } else {
                        reg(y) = z == 4 ? inr(reg(y)) : dcr(reg(y));
                    }
                    break;
                case 6: {
                    const std::uint8_t v = co_await operand();
                    if (y == 6)
                        co_await write(hl(), v);
                    else
                        reg(y) = v;
                    break;
                }
                default:
                    switch (y) {
                    case 0: // RLC
                        a = static_cast<std::uint8_t>(a << 1 | a >> 7);
                        f = static_cast<std::uint8_t>((f & ~CF) | (a & 1));
                        break;
                    case 1: // RRC
                        f = static_cast<std::uint8_t>((f & ~CF) | (a & 1));
                        a = static_cast<std::uint8_t>(a >> 1 | a << 7);
                        break;
                    case 2: { // RAL
                        const int carry = f & CF;
                        f = static_cast<std::uint8_t>((f & ~CF) | a >> 7);
                        a = static_cast<std::uint8_t>(a << 1 | carry);
                        break;
                    }
                    case 3: { // RAR
                        const int carry = f & CF;
                        f = static_cast<std::uint8_t>((f & ~CF) | (a & 1));
                        a = static_cast<std::uint8_t>(a >> 1 | carry << 7);
                        break;
                    }
                    case 4: daa(); break;
                    case 5: a = static_cast<std::uint8_t>(~a); break; // CMA
                    case 6: f |= CF; break;                           // STC
                    default: f ^= CF; break;                          // CMC
                    }
                }
                continue;
            }

            // x == 3
            switch (z) {
            case 0:
            case 1: {
                // Rcc; RET, and its copy on the 8080
                const bool ret = z == 0 ? condition(y) : y == 1 || (y == 3 && !i8085());
                if (ret || (z == 1 && !(y & 1))) { // or POP
                    const std::uint8_t lo = co_await pop();
                    const std::uint8_t hi = co_await pop();
                    if (ret)
                        pc = pair(hi, lo);
                    else if (y == 6)
                        f = lo, a = hi;
                    else
                        set_rp(y >> 1, pair(hi, lo));
                } else if (z == 0) {
                } else if (y == 3) { // SHLX
                    co_await write(de(), l);
                    co_await write(static_cast<std::uint16_t>(de() + 1), h);
                } else if (y == 5) { // PCHL
                    pc = hl();
                } else { // SPHL
                    sp = hl();
                }
                break;
            }
            case 2:
            case 3:
                if (z == 2 || y == 0 || (y == 1 && !i8085())) { // Jcc, JMP, and the copy of JMP on the 8080
                    const bool go = z == 3 || condition(y);
                    if (i8085() && !go) { // the 8085 skips the high byte
                        co_await operand();
                        pc++;
                        break;
                    }
                    const std::uint8_t lo = co_await operand();
                    const std::uint8_t hi = co_await operand();
                    if (go)
                        pc = pair(hi, lo);
                    break;
                }
                switch (y) {
                case 1: // RSTV
                    if (f & VF) {
                        co_await push(static_cast<std::uint8_t>(pc >> 8));
                        co_await push(static_cast<std::uint8_t>(pc));
                        pc = 0x40;
                    }
                    break;
                case 2: { // OUT
                    const std::uint8_t port = co_await operand();
                    co_await ask(Cycle::Output, pair(port, port), a);
                    break;
                }
                case 3: { // IN
                    const std::uint8_t port = co_await operand();
                    a = co_await ask(Cycle::Input, pair(port, port));
                    break;
                }
                case 4: { // XTHL
                    const std::uint8_t lo = co_await ask(Cycle::StackRead, sp);
                    const std::uint8_t hi = co_await ask(Cycle::StackRead, static_cast<std::uint16_t>(sp + 1));
                    co_await ask(Cycle::StackWrite, static_cast<std::uint16_t>(sp + 1), h);
                    co_await ask(Cycle::StackWrite, sp, l);
                    if (!i8085())
                        co_await internal(2);
                    set_hl(pair(hi, lo));
                    break;
                }
                case 5: { // XCHG
                    const std::uint16_t t = de();
                    set_de(hl());
                    set_hl(t);
                    break;
                }
                case 6: inte = ei_delay_ = false; break; // DI
                default: ei_delay_ = true; break;        // EI
                }
                break;
            case 4:
            case 5: {
                if (z == 5 && !(y & 1)) { // PUSH
                    if (y == 6) {
                        co_await push(a);
                        co_await push(flags());
                    } else {
                        const std::uint16_t v = rp(y >> 1);
                        co_await push(static_cast<std::uint8_t>(v >> 8));
                        co_await push(static_cast<std::uint8_t>(v));
                    }
                    break;
                }
                if (z == 5 && i8085() && y != 1) { // JNK, JK; LHLX
                    if (y == 5) {
                        l = co_await read(de());
                        h = co_await read(static_cast<std::uint16_t>(de() + 1));
                        break;
                    }
                    const bool go = bool(f & KF) == (y == 7);
                    if (!go) {
                        co_await operand();
                        pc++;
                        break;
                    }
                    const std::uint8_t lo = co_await operand();
                    const std::uint8_t hi = co_await operand();
                    pc = pair(hi, lo);
                    break;
                }
                const bool go = z == 5 || condition(y); // CALL, its copies on the 8080, Ccc
                if (i8085() && !go) {
                    co_await operand();
                    pc++;
                    break;
                }
                const std::uint8_t lo = co_await operand();
                const std::uint8_t hi = co_await operand();
                if (go) {
                    co_await push(static_cast<std::uint8_t>(pc >> 8));
                    co_await push(static_cast<std::uint8_t>(pc));
                    pc = pair(hi, lo);
                }
                break;
            }
            case 6: alu(y, co_await operand()); break;
            default: // RST
                co_await push(static_cast<std::uint8_t>(pc >> 8));
                co_await push(static_cast<std::uint8_t>(pc));
                pc = static_cast<std::uint16_t>(y * 8);
                break;
            }
        }
    }
};

} // namespace theseus::i8080
