// The W65C02S without its pins: the registers, and the instructions as the bus cycles they take.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the WDC W65C02S datasheet: the opcode matrix (Table 5-2), the cycles of each addressing mode (Table 4-1)
// and the differences from the NMOS 6502 (Table 7-1). Every clock is one bus cycle that reads or writes one byte,
// dummy cycles included, at the addresses the chip puts out:
//
//   indexed       a page crossing, and every write, reread the last byte of the instruction first;
//                 zp,X and zp,Y read the base address in zero page first; read-modify-write a,X does so when it
//                 crosses a page, INC and DEC always
//   modify        read, read again, then write, with MLB low over the three (not for RMB and SMB)
//   decimal       ADC and SBC take one more cycle, which reads the operand again
//   branches      one more cycle when taken, which reads the next opcode, and one more when it crosses a page,
//                 which reads the new low byte in the old page; BBR and BBS read the next opcode both times
//   interrupts    the opcode is fetched and read again, then PC and P are pushed and the vector read with VPB
//                 low; P loses D and gains I. Reset reads the stack instead of writing it
//
// The owner of the core runs it: it reads `cycle`, does it on the bus, and calls next() with the byte read, after
// setting `irq` and `nmi` as the end of the cycle finds them. An instruction is followed by an interrupt when one
// was there at the end of its last cycle but one, with the I flag of then: CLI lets the next instruction run first.
#pragma once

#include <coroutine>
#include <cstdint>
#include <exception>

#include "disassemble/w65c02.h"

namespace theseus::w65c02 {

enum : std::uint8_t { CF = 1, ZF = 2, IF = 4, DF = 8, BF = 16, UF = 32, VF = 64, NF = 128 };

// One clock of the bus.
struct Cycle {
    enum Use : std::uint8_t {
        Code,  // the instruction itself: opcodes and operands
        Data,  // what the instruction reads or writes, the stack and the vectors included
        Dummy, // a read whose byte is not used
    };
    std::uint16_t address = 0;
    std::uint8_t data = 0; // to write
    bool write = false;
    Use use = Dummy;
    bool sync = false;   // SYNC high: an opcode fetch
    bool first = false;  // the fetch begins an instruction; at the start of an interrupt it does not
    bool vector = false; // VPB low
    bool lock = false;   // MLB low
    bool wait = false;   // WAI: RDY pulled low until an interrupt
    bool stop = false;   // STP: nothing more until a reset
};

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
    // P keeps bits 5 and 4 set, as PHP pushes it.
    std::uint8_t a = 0, x = 0, y = 0, s = 0, p = UF | BF | IF;
    std::uint16_t pc = 0;
    bool irq = false; // IRQB is low
    bool nmi = false; // NMIB has fallen; cleared when the interrupt is taken
    Cycle cycle;      // the one asked for now
    std::uint16_t at = 0;    // address of the instruction now running
    std::uint64_t count = 0; // instructions begun

    Core() = default;
    Core(const Core &) = delete;
    Core &operator=(const Core &) = delete;
    ~Core() { end(); }

    // Starts with the reset sequence; without it, with the opcode at PC.
    void begin(bool reset = true) {
        end();
        polling_ = polled_ = false;
        program_ = run(reset);
        program_.handle.resume();
    }
    void end() {
        if (program_.handle)
            program_.handle.destroy();
        program_ = {};
    }
    bool running() const { return bool(program_.handle); }
    // The cycle is over; `byte` is what it read.
    void next(std::uint8_t byte) {
        data_ = byte;
        polled_ = polling_;
        polling_ = nmi || (irq && !(p & IF));
        program_.handle.resume();
    }

  private:
    Program program_;
    std::uint8_t data_ = 0; // the byte read last
    bool polling_ = false;  // an interrupt waits at the end of the cycle that just ended
    bool polled_ = false;   // and at the end of the one before

    struct Await {
        Core *c;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<>) const noexcept {}
        std::uint8_t await_resume() const noexcept { return c->data_; }
    };
    Await ask(const Cycle &c) {
        cycle = c;
        return {this};
    }
    Await read(std::uint16_t a, Cycle::Use use = Cycle::Data, bool lock = false) {
        Cycle c{a};
        c.use = use;
        c.lock = lock;
        return ask(c);
    }
    Await write(std::uint16_t a, std::uint8_t v, bool lock = false) {
        Cycle c{a, v, true, Cycle::Data};
        c.lock = lock;
        return ask(c);
    }
    Await dummy(std::uint16_t a, bool lock = false) { return read(a, Cycle::Dummy, lock); }
    Await operand() { return read(pc++, Cycle::Code); }
    Await vector(std::uint16_t a) {
        Cycle c{a};
        c.use = Cycle::Data;
        c.vector = true;
        return ask(c);
    }
    static std::uint16_t stack(std::uint8_t s) { return static_cast<std::uint16_t>(0x100 | s); }
    static std::uint16_t word(std::uint8_t lo, std::uint8_t hi) { return static_cast<std::uint16_t>(hi << 8 | lo); }
    static bool crossed(std::uint16_t a, std::uint16_t b) { return (a ^ b) & 0xff00; }

    // ---------------------------------------------------------------- arithmetic

    std::uint8_t nz(std::uint8_t v) {
        p = static_cast<std::uint8_t>((p & ~(NF | ZF)) | (v & NF) | (v ? 0 : ZF));
        return v;
    }
    void carry(bool c) { p = static_cast<std::uint8_t>(c ? p | CF : p & ~CF); }
    void overflow(bool v) { p = static_cast<std::uint8_t>(v ? p | VF : p & ~VF); }

    void adc(std::uint8_t m) {
        const unsigned c = p & CF;
        const unsigned binary = a + m + c;
        if (!(p & DF)) {
            overflow(~(a ^ m) & (a ^ binary) & 0x80);
            carry(binary > 0xff);
            a = nz(static_cast<std::uint8_t>(binary));
            return;
        }
        // Digit by digit. V is that of the sum before the high digit is put right; N and Z are of the result.
        unsigned lo = (a & 0x0f) + (m & 0x0f) + c;
        if (lo > 9)
            lo = ((lo + 6) & 0x0f) + 0x10;
        unsigned sum = (a & 0xf0) + (m & 0xf0) + lo;
        overflow(~(a ^ m) & (a ^ sum) & 0x80);
        if (sum > 0x9f)
            sum += 0x60;
        carry(sum > 0xff);
        a = nz(static_cast<std::uint8_t>(sum));
    }
    void sbc(std::uint8_t m) {
        const int borrow = p & CF ? 0 : 1;
        const int binary = a - m - borrow;
        overflow((a ^ m) & (a ^ binary) & 0x80);
        carry(binary >= 0);
        if (!(p & DF)) {
            a = nz(static_cast<std::uint8_t>(binary));
            return;
        }
        int r = binary;
        if (r < 0)
            r -= 0x60;
        if ((a & 0x0f) - (m & 0x0f) - borrow < 0)
            r -= 0x06;
        a = nz(static_cast<std::uint8_t>(r));
    }
    void compare(std::uint8_t r, std::uint8_t m) {
        carry(r >= m);
        nz(static_cast<std::uint8_t>(r - m));
    }
    // The operations that read their operand.
    void take(Fn f, std::uint8_t m, bool immediate) {
        switch (f) {
        case Fn::Ora: a = nz(a | m); break;
        case Fn::And: a = nz(a & m); break;
        case Fn::Eor: a = nz(a ^ m); break;
        case Fn::Adc: adc(m); break;
        case Fn::Sbc: sbc(m); break;
        case Fn::Lda: a = nz(m); break;
        case Fn::Ldx: x = nz(m); break;
        case Fn::Ldy: y = nz(m); break;
        case Fn::Cmp: compare(a, m); break;
        case Fn::Cpx: compare(x, m); break;
        case Fn::Cpy: compare(y, m); break;
        case Fn::Bit:
            p = static_cast<std::uint8_t>((p & ~ZF) | ((a & m) ? 0 : ZF));
            if (!immediate) // BIT # changes Z alone
                p = static_cast<std::uint8_t>((p & ~(NF | VF)) | (m & (NF | VF)));
            break;
        default: break; // the unused opcodes read and do nothing
        }
    }
    // The operations that change a byte, in A or in memory.
    std::uint8_t modify(Fn f, std::uint8_t v, std::uint8_t op) {
        switch (f) {
        case Fn::Asl: carry(v & 0x80); return nz(static_cast<std::uint8_t>(v << 1));
        case Fn::Rol: {
            const std::uint8_t r = static_cast<std::uint8_t>(v << 1 | (p & CF));
            carry(v & 0x80);
            return nz(r);
        }
        case Fn::Lsr: carry(v & 1); return nz(static_cast<std::uint8_t>(v >> 1));
        case Fn::Ror: {
            const std::uint8_t r = static_cast<std::uint8_t>(v >> 1 | (p & CF) << 7);
            carry(v & 1);
            return nz(r);
        }
        case Fn::Inc: return nz(static_cast<std::uint8_t>(v + 1));
        case Fn::Dec: return nz(static_cast<std::uint8_t>(v - 1));
        case Fn::Tsb:
        case Fn::Trb:
            p = static_cast<std::uint8_t>((p & ~ZF) | ((a & v) ? 0 : ZF));
            return static_cast<std::uint8_t>(f == Fn::Tsb ? v | a : v & ~a);
        case Fn::Rmb: return static_cast<std::uint8_t>(v & ~(1 << (op >> 4 & 7)));
        case Fn::Smb: return static_cast<std::uint8_t>(v | 1 << (op >> 4 & 7));
        default: return v;
        }
    }
    bool branches(Fn f) const {
        switch (f) {
        case Fn::Bpl: return !(p & NF);
        case Fn::Bmi: return p & NF;
        case Fn::Bvc: return !(p & VF);
        case Fn::Bvs: return p & VF;
        case Fn::Bcc: return !(p & CF);
        case Fn::Bcs: return p & CF;
        case Fn::Bne: return !(p & ZF);
        case Fn::Beq: return p & ZF;
        default: return true; // BRA
        }
    }
    // Implied instructions of one bus cycle after the opcode, which do their work at its end.
    void implied(Fn f) {
        switch (f) {
        case Fn::Clc: p &= ~CF; break;
        case Fn::Sec: p |= CF; break;
        case Fn::Cli: p &= ~IF; break;
        case Fn::Sei: p |= IF; break;
        case Fn::Clv: p &= ~VF; break;
        case Fn::Cld: p &= ~DF; break;
        case Fn::Sed: p |= DF; break;
        case Fn::Tax: x = nz(a); break;
        case Fn::Txa: a = nz(x); break;
        case Fn::Tay: y = nz(a); break;
        case Fn::Tya: a = nz(y); break;
        case Fn::Tsx: x = nz(s); break;
        case Fn::Txs: s = x; break;
        case Fn::Inx: x = nz(static_cast<std::uint8_t>(x + 1)); break;
        case Fn::Dex: x = nz(static_cast<std::uint8_t>(x - 1)); break;
        case Fn::Iny: y = nz(static_cast<std::uint8_t>(y + 1)); break;
        case Fn::Dey: y = nz(static_cast<std::uint8_t>(y - 1)); break;
        default: break; // NOP
        }
    }
    enum class Kind { Read, Write, Modify };
    static Kind kind(Fn f) {
        switch (f) {
        case Fn::Sta:
        case Fn::Stx:
        case Fn::Sty:
        case Fn::Stz: return Kind::Write;
        case Fn::Asl:
        case Fn::Rol:
        case Fn::Lsr:
        case Fn::Ror:
        case Fn::Inc:
        case Fn::Dec:
        case Fn::Tsb:
        case Fn::Trb:
        case Fn::Rmb:
        case Fn::Smb: return Kind::Modify;
        default: return Kind::Read;
        }
    }
    std::uint8_t stored(Fn f) const { return f == Fn::Sta ? a : f == Fn::Stx ? x : f == Fn::Sty ? y : 0; }

    // ---------------------------------------------------------------- instructions

    Program run(bool reset) {
        if (reset) {
            co_await dummy(pc);
            co_await dummy(pc);
            for (int i = 0; i < 3; i++)
                co_await dummy(stack(s--));
            p = static_cast<std::uint8_t>((p | IF | UF | BF) & ~DF);
            const std::uint8_t lo = co_await vector(0xfffc);
            pc = word(lo, co_await vector(0xfffd));
        }
        for (;;) {
            bool brk = false;
            if (polled_) {
                Cycle c{pc}; // the opcode is fetched, and thrown away
                c.use = Cycle::Code;
                c.sync = true;
                co_await ask(c);
                co_await dummy(pc);
            } else {
                at = pc;
                count++;
                Cycle c{pc++};
                c.use = Cycle::Code;
                c.sync = c.first = true;
                const std::uint8_t op = co_await ask(c);
                if (op) {
                    const Op o = kOps[op];
                    const Fn f = o.fn;
                    switch (o.mode) {
                    case Mode::Imp:
                        switch (f) {
                        case Fn::None: break; // one byte and one cycle
                        case Fn::Pha:
                        case Fn::Php:
                        case Fn::Phx:
                        case Fn::Phy:
                            co_await dummy(pc);
                            co_await write(stack(s--), f == Fn::Pha ? a : f == Fn::Php ? p : f == Fn::Phx ? x : y);
                            break;
                        case Fn::Pla:
                        case Fn::Plp:
                        case Fn::Plx:
                        case Fn::Ply: {
                            co_await dummy(pc);
                            co_await dummy(stack(s));
                            const std::uint8_t v = co_await read(stack(++s));
                            if (f == Fn::Plp)
                                p = v | UF | BF;
                            else
                                (f == Fn::Pla ? a : f == Fn::Plx ? x : y) = nz(v);
                            break;
                        }
                        case Fn::Rts: {
                            co_await dummy(pc);
                            co_await dummy(stack(s));
                            const std::uint8_t lo = co_await read(stack(++s));
                            pc = word(lo, co_await read(stack(++s)));
                            co_await dummy(pc++);
                            break;
                        }
                        case Fn::Rti: {
                            co_await dummy(pc);
                            co_await dummy(stack(s));
                            p = (co_await read(stack(++s))) | UF | BF;
                            const std::uint8_t lo = co_await read(stack(++s));
                            pc = word(lo, co_await read(stack(++s)));
                            break;
                        }
                        case Fn::Wai: {
                            co_await dummy(pc);
                            Cycle c{pc};
                            c.wait = true;
                            do
                                co_await ask(c);
                            while (!irq && !nmi);
                            break; // with I set, an IRQ goes on to the next instruction
                        }
                        case Fn::Stp: {
                            co_await dummy(pc);
                            Cycle c{pc};
                            c.stop = true;
                            for (;;)
                                co_await ask(c);
                        }
                        default:
                            co_await dummy(pc);
                            implied(f);
                        }
                        break;
                    case Mode::Acc:
                        co_await dummy(pc);
                        a = modify(f, a, op);
                        break;
                    case Mode::Rel: {
                        const auto offset = static_cast<std::int8_t>(co_await operand());
                        if (branches(f)) {
                            co_await dummy(pc);
                            const auto to = static_cast<std::uint16_t>(pc + offset);
                            if (crossed(pc, to))
                                co_await dummy(static_cast<std::uint16_t>((pc & 0xff00) | (to & 0xff)));
                            pc = to;
                        }
                        break;
                    }
                    case Mode::ZpRel: {
                        const std::uint8_t zp = co_await operand();
                        const std::uint8_t v = co_await read(zp);
                        co_await dummy(zp);
                        const auto offset = static_cast<std::int8_t>(co_await operand());
                        if (((v >> (op >> 4 & 7)) & 1) == (f == Fn::Bbs)) {
                            co_await dummy(pc);
                            const auto to = static_cast<std::uint16_t>(pc + offset);
                            if (crossed(pc, to))
                                co_await dummy(pc);
                            pc = to;
                        }
                        break;
                    }
                    case Mode::Ind: { // JMP (a)
                        const std::uint8_t lo = co_await operand();
                        const std::uint16_t where = word(lo, co_await operand());
                        const std::uint8_t l = co_await read(where);
                        const auto next = static_cast<std::uint16_t>(where + 1);
                        const std::uint8_t h = co_await read(next);
                        co_await dummy(next);
                        pc = word(l, h);
                        break;
                    }
                    case Mode::Iax: { // JMP (a,X)
                        const std::uint8_t lo = co_await operand();
                        const std::uint8_t hi = co_await read(pc, Cycle::Code);
                        co_await dummy(static_cast<std::uint16_t>(pc - 1));
                        const auto where = static_cast<std::uint16_t>(word(lo, hi) + x);
                        const std::uint8_t l = co_await read(where);
                        pc = word(l, co_await read(static_cast<std::uint16_t>(where + 1)));
                        break;
                    }
                    case Mode::Long: // 5C
                        co_await operand();
                        co_await operand();
                        for (int i = 0; i < 5; i++)
                            co_await dummy(static_cast<std::uint16_t>(pc - 1));
                        break;
                    default: {
                        if (f == Fn::Jmp || f == Fn::Jsr) {
                            const std::uint8_t lo = co_await operand();
                            if (f == Fn::Jsr) {
                                co_await dummy(stack(s));
                                co_await write(stack(s--), static_cast<std::uint8_t>(pc >> 8));
                                co_await write(stack(s--), static_cast<std::uint8_t>(pc));
                            }
                            pc = word(lo, co_await read(pc, Cycle::Code));
                            break;
                        }
                        const Kind k = kind(f);
                        std::uint16_t ea = 0;
                        switch (o.mode) {
                        case Mode::Zp: ea = co_await operand(); break;
                        case Mode::ZpX:
                        case Mode::ZpY: {
                            const std::uint8_t base = co_await operand();
                            co_await dummy(base);
                            ea = static_cast<std::uint8_t>(base + (o.mode == Mode::ZpX ? x : y));
                            break;
                        }
                        case Mode::Izx: {
                            const std::uint8_t base = co_await operand();
                            co_await dummy(base);
                            const auto at = static_cast<std::uint8_t>(base + x);
                            const std::uint8_t lo = co_await read(at);
                            ea = word(lo, co_await read(static_cast<std::uint8_t>(at + 1)));
                            break;
                        }
                        case Mode::Izp:
                        case Mode::Izy: {
                            const std::uint8_t at = co_await operand();
                            const std::uint8_t lo = co_await read(at);
                            ea = word(lo, co_await read(static_cast<std::uint8_t>(at + 1)));
                            if (o.mode == Mode::Izy) {
                                const auto to = static_cast<std::uint16_t>(ea + y);
                                if (k != Kind::Read || crossed(ea, to))
                                    co_await dummy(static_cast<std::uint16_t>(pc - 1));
                                ea = to;
                            }
                            break;
                        }
                        case Mode::Abs:
                        case Mode::AbsX:
                        case Mode::AbsY: {
                            const std::uint8_t lo = co_await operand();
                            ea = word(lo, co_await operand());
                            if (o.mode == Mode::Abs)
                                break;
                            const auto to = static_cast<std::uint16_t>(ea + (o.mode == Mode::AbsX ? x : y));
                            if (crossed(ea, to) || k == Kind::Write || f == Fn::Inc || f == Fn::Dec)
                                co_await dummy(static_cast<std::uint16_t>(pc - 1));
                            ea = to;
                            break;
                        }
                        default: break; // immediate
                        }
                        if (k == Kind::Write) {
                            co_await write(ea, stored(f));
                        } else if (k == Kind::Modify) {
                            const bool lock = f != Fn::Rmb && f != Fn::Smb;
                            const std::uint8_t v = co_await read(ea, Cycle::Data, lock);
                            co_await dummy(ea, lock);
                            co_await write(ea, modify(f, v, op), lock);
                        } else {
                            const bool immediate = o.mode == Mode::Imm;
                            const std::uint8_t v = immediate ? co_await operand() : co_await read(ea);
                            if ((f == Fn::Adc || f == Fn::Sbc) && (p & DF)) // the cycle of decimal mode
                                co_await dummy(immediate ? (f == Fn::Adc ? 0x7f : 0) : ea);
                            take(f, v, immediate);
                        }
                    }
                    }
                    continue;
                }
                co_await operand(); // BRK skips the byte after it
                brk = true;
            }
            co_await write(stack(s--), static_cast<std::uint8_t>(pc >> 8));
            co_await write(stack(s--), static_cast<std::uint8_t>(pc));
            co_await write(stack(s--), brk ? p : static_cast<std::uint8_t>(p & ~BF));
            p = static_cast<std::uint8_t>((p | IF) & ~DF);
            const std::uint16_t v = nmi ? 0xfffa : 0xfffe;
            nmi = false;
            const std::uint8_t lo = co_await vector(v);
            pc = word(lo, co_await vector(static_cast<std::uint16_t>(v + 1)));
        }
    }
};

} // namespace theseus::w65c02
