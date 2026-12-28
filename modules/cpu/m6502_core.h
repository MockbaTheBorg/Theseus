// The NMOS 6502 without its pins: the registers, and the instructions as the bus cycles they take.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the MCS6500 hardware and programming manuals (MOS Technology, 1976): the instructions and the cycles of
// each addressing mode (appendix A of the hardware manual), and the behaviour of the chip itself where the
// manuals say nothing: the undocumented opcodes, the decimal flags and the dummy cycles, as measured on real
// chips and published since. Every clock is one bus cycle that reads or writes one byte, dummy cycles included:
//
//   indexed       the low byte is added first: a read that crosses a page reads the address with the old high
//                 byte, then the right one; writes and read-modify-writes always take that extra read.
//                 zp,X and zp,Y read the base address in zero page first
//   modify        read, write the byte back unchanged, then write the result
//   JMP (a)       the high byte comes from the same page when a is xxFF
//   branches      one more cycle when taken, which reads the next opcode, and one more when it crosses a page,
//                 which reads the new low byte in the old page
//   decimal       no extra cycle. ADC takes N and V from the sum before the high digit is put right, Z from the
//                 binary sum; SBC takes all its flags from the binary difference
//   interrupts    the opcode is fetched and thrown away, read again, then PC and P are pushed and the vector
//                 read; P gains I and keeps D. An NMI that comes while a BRK or IRQ pushes takes its vector over.
//                 Reset reads the stack instead of writing it
//   JAM           the twelve opcodes that stop the chip: the operand, FFFF, FFFE twice, then FFFF until reset
//
// The unstable undocumented opcodes use the values that most chips give: ANE and LXA with the constant EE, and
// SHA, SHX, SHY and TAS store the register ANDed with the high byte of the base address plus one, which also
// becomes the high byte of the address when the index crosses a page.
//
// The owner of the core runs it: it reads `cycle`, does it on the bus, and calls next() with the byte read, after
// setting `irq` and `nmi` as the end of the cycle finds them. An instruction is followed by an interrupt when one
// was there at the end of its last cycle but one, with the I flag of then.
#pragma once

#include <coroutine>
#include <cstdint>
#include <exception>

#include "disassemble/m6502.h"

namespace theseus::m6502 {

enum : std::uint8_t { CF = 1, ZF = 2, IF = 4, DF = 8, BF = 16, UF = 32, VF = 64, NF = 128 };

// One clock of the bus.
struct Cycle {
    enum Use : std::uint8_t {
        Code,  // the instruction itself: opcodes and operands
        Data,  // what the instruction reads or writes, the stack and the vectors included
        Dummy, // a read whose byte is not used, or a write of the byte before it is changed
    };
    std::uint16_t address = 0;
    std::uint8_t data = 0; // to write
    bool write = false;
    Use use = Dummy;
    bool sync = false;  // SYNC high: an opcode fetch
    bool first = false; // the fetch begins an instruction; at the start of an interrupt it does not
    bool jam = false;   // stopped by one of the JAM opcodes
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
    bool irq = false; // IRQ is low
    bool nmi = false; // NMI has fallen; cleared when the interrupt is taken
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
    std::uint8_t data_ = 0;
    bool polling_ = false; // an interrupt waits at the end of the cycle that just ended
    bool polled_ = false;  // and at the end of the one before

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
    Await read(std::uint16_t a, Cycle::Use use = Cycle::Data) {
        Cycle c{a};
        c.use = use;
        return ask(c);
    }
    Await write(std::uint16_t a, std::uint8_t v, Cycle::Use use = Cycle::Data) {
        return ask(Cycle{a, v, true, use});
    }
    Await dummy(std::uint16_t a) { return read(a, Cycle::Dummy); }
    Await operand() { return read(pc++, Cycle::Code); }
    static std::uint16_t stack(std::uint8_t s) { return static_cast<std::uint16_t>(0x100 | s); }
    static std::uint16_t word(std::uint8_t lo, std::uint8_t hi) { return static_cast<std::uint16_t>(hi << 8 | lo); }
    static bool crossed(std::uint16_t a, std::uint16_t b) { return (a ^ b) & 0xff00; }

    // ---------------------------------------------------------------- arithmetic

    std::uint8_t nz(std::uint8_t v) {
        p = static_cast<std::uint8_t>((p & ~(NF | ZF)) | (v & NF) | (v ? 0 : ZF));
        return v;
    }
    void flag(std::uint8_t f, bool on) { p = static_cast<std::uint8_t>(on ? p | f : p & ~f); }

    void adc(std::uint8_t m) {
        const unsigned c = p & CF;
        const unsigned binary = a + m + c;
        if (!(p & DF)) {
            flag(VF, ~(a ^ m) & (a ^ binary) & 0x80);
            flag(CF, binary > 0xff);
            a = nz(static_cast<std::uint8_t>(binary));
            return;
        }
        unsigned lo = (a & 0x0f) + (m & 0x0f) + c;
        if (lo > 9)
            lo += 6;
        unsigned hi = (a >> 4) + (m >> 4) + (lo > 0x0f);
        flag(ZF, !(binary & 0xff));
        flag(NF, hi & 8);
        flag(VF, ((hi << 4) ^ a) & 0x80 && !((a ^ m) & 0x80));
        if (hi > 9)
            hi += 6;
        flag(CF, hi > 15);
        a = static_cast<std::uint8_t>(hi << 4 | (lo & 0x0f));
    }
    void sbc(std::uint8_t m) {
        const int borrow = p & CF ? 0 : 1;
        const int binary = a - m - borrow;
        flag(VF, (a ^ m) & (a ^ binary) & 0x80);
        flag(CF, binary >= 0);
        nz(static_cast<std::uint8_t>(binary));
        if (!(p & DF)) {
            a = static_cast<std::uint8_t>(binary);
            return;
        }
        int lo = (a & 0x0f) - (m & 0x0f) - borrow, hi = (a >> 4) - (m >> 4);
        if (lo & 0x10) {
            lo -= 6;
            hi--;
        }
        if (hi & 0x10)
            hi -= 6;
        a = static_cast<std::uint8_t>(hi << 4 | (lo & 0x0f));
    }
    void compare(std::uint8_t r, std::uint8_t m) {
        flag(CF, r >= m);
        nz(static_cast<std::uint8_t>(r - m));
    }
    void arr(std::uint8_t m) {
        const std::uint8_t t = a & m;
        a = static_cast<std::uint8_t>(t >> 1 | (p & CF) << 7);
        if (!(p & DF)) {
            nz(a);
            flag(CF, a & 0x40);
            flag(VF, ((a >> 6) ^ (a >> 5)) & 1);
            return;
        }
        flag(NF, p & CF);
        flag(ZF, !a);
        flag(VF, (t ^ a) & 0x40);
        if ((t & 0x0f) + (t & 1) > 5)
            a = static_cast<std::uint8_t>((a & 0xf0) | ((a + 6) & 0x0f));
        const bool c = (t & 0xf0) + (t & 0x10) > 0x50;
        if (c)
            a = static_cast<std::uint8_t>(a + 0x60);
        flag(CF, c);
    }
    // The operations that read their operand.
    void take(Fn f, std::uint8_t m) {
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
            flag(ZF, !(a & m));
            p = static_cast<std::uint8_t>((p & ~(NF | VF)) | (m & (NF | VF)));
            break;
        case Fn::Lax: a = x = nz(m); break;
        case Fn::Las: a = x = s = nz(m & s); break;
        case Fn::Anc:
            a = nz(a & m);
            flag(CF, a & 0x80);
            break;
        case Fn::Alr:
            a &= m;
            flag(CF, a & 1);
            a = nz(static_cast<std::uint8_t>(a >> 1));
            break;
        case Fn::Arr: arr(m); break;
        case Fn::Axs: {
            const unsigned r = (a & x) - m;
            flag(CF, r < 0x100);
            x = nz(static_cast<std::uint8_t>(r));
            break;
        }
        case Fn::Ane: a = nz((a | 0xee) & x & m); break;
        case Fn::Lxa: a = x = nz((a | 0xee) & m); break;
        default: break; // NOP
        }
    }
    // The operations that change a byte, in A or in memory; the undocumented ones go on with A.
    std::uint8_t modify(Fn f, std::uint8_t v) {
        switch (f) {
        case Fn::Asl:
        case Fn::Slo:
            flag(CF, v & 0x80);
            v = static_cast<std::uint8_t>(v << 1);
            break;
        case Fn::Rol:
        case Fn::Rla: {
            const std::uint8_t r = static_cast<std::uint8_t>(v << 1 | (p & CF));
            flag(CF, v & 0x80);
            v = r;
            break;
        }
        case Fn::Lsr:
        case Fn::Sre:
            flag(CF, v & 1);
            v = static_cast<std::uint8_t>(v >> 1);
            break;
        case Fn::Ror:
        case Fn::Rra: {
            const std::uint8_t r = static_cast<std::uint8_t>(v >> 1 | (p & CF) << 7);
            flag(CF, v & 1);
            v = r;
            break;
        }
        case Fn::Inc:
        case Fn::Isc: v = static_cast<std::uint8_t>(v + 1); break;
        case Fn::Dec:
        case Fn::Dcp: v = static_cast<std::uint8_t>(v - 1); break;
        default: break;
        }
        switch (f) {
        case Fn::Slo: a = nz(a | v); break;
        case Fn::Rla: a = nz(a & v); break;
        case Fn::Sre: a = nz(a ^ v); break;
        case Fn::Rra: adc(v); break;
        case Fn::Dcp: compare(a, v); break;
        case Fn::Isc: sbc(v); break;
        default: nz(v);
        }
        return v;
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
        default: return p & ZF; // BEQ
        }
    }
    // Implied instructions of one bus cycle after the opcode.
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
        case Fn::Sax:
        case Fn::Sha:
        case Fn::Shx:
        case Fn::Shy:
        case Fn::Tas: return Kind::Write;
        case Fn::Asl:
        case Fn::Rol:
        case Fn::Lsr:
        case Fn::Ror:
        case Fn::Inc:
        case Fn::Dec:
        case Fn::Slo:
        case Fn::Rla:
        case Fn::Sre:
        case Fn::Rra:
        case Fn::Dcp:
        case Fn::Isc: return Kind::Modify;
        default: return Kind::Read;
        }
    }

    // ---------------------------------------------------------------- instructions

    Program run(bool reset) {
        if (reset) {
            co_await dummy(pc);
            co_await dummy(pc);
            for (int i = 0; i < 3; i++)
                co_await dummy(stack(s--));
            p |= IF | UF | BF;
            const std::uint8_t lo = co_await read(0xfffc);
            pc = word(lo, co_await read(0xfffd));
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
                        case Fn::Pha:
                        case Fn::Php:
                            co_await dummy(pc);
                            co_await write(stack(s--), f == Fn::Pha ? a : p);
                            break;
                        case Fn::Pla:
                        case Fn::Plp: {
                            co_await dummy(pc);
                            co_await dummy(stack(s));
                            const std::uint8_t v = co_await read(stack(++s));
                            if (f == Fn::Plp)
                                p = v | UF | BF;
                            else
                                a = nz(v);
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
                        case Fn::Jam: {
                            co_await read(pc, Cycle::Code);
                            Cycle c{0xffff};
                            c.jam = true;
                            co_await ask(c);
                            c.address = 0xfffe;
                            co_await ask(c);
                            co_await ask(c);
                            c.address = 0xffff;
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
                        a = modify(f, a);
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
                    case Mode::Ind: { // JMP (a)
                        const std::uint8_t lo = co_await operand();
                        const std::uint16_t where = word(lo, co_await operand());
                        const std::uint8_t l = co_await read(where);
                        pc = word(l, co_await read(static_cast<std::uint16_t>((where & 0xff00) | ((where + 1) & 0xff))));
                        break;
                    }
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
                        std::uint8_t high = 0; // of the base address, for SHA, SHX, SHY and TAS
                        bool cross = false;
                        // The base and its index: a page crossing, and every write, reads with the old page first.
                        auto index = [&](std::uint16_t base, std::uint8_t by) {
                            high = static_cast<std::uint8_t>(base >> 8);
                            ea = static_cast<std::uint16_t>(base + by);
                            cross = crossed(base, ea);
                        };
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
                        case Mode::Izy: {
                            const std::uint8_t at = co_await operand();
                            const std::uint8_t lo = co_await read(at);
                            index(word(lo, co_await read(static_cast<std::uint8_t>(at + 1))), y);
                            break;
                        }
                        case Mode::Abs: {
                            const std::uint8_t lo = co_await operand();
                            ea = word(lo, co_await operand());
                            break;
                        }
                        case Mode::AbsX:
                        case Mode::AbsY: {
                            const std::uint8_t lo = co_await operand();
                            index(word(lo, co_await operand()), o.mode == Mode::AbsX ? x : y);
                            break;
                        }
                        default: break; // immediate
                        }
                        const bool indexed = o.mode == Mode::Izy || o.mode == Mode::AbsX || o.mode == Mode::AbsY;
                        if (indexed && (cross || k != Kind::Read))
                            co_await dummy(static_cast<std::uint16_t>((high << 8) | (ea & 0xff)));
                        if (k == Kind::Write) {
                            std::uint8_t v = 0;
                            switch (f) {
                            case Fn::Sta: v = a; break;
                            case Fn::Stx: v = x; break;
                            case Fn::Sty: v = y; break;
                            case Fn::Sax: v = a & x; break;
                            default: {
                                const std::uint8_t r = f == Fn::Shx ? x : f == Fn::Shy ? y : a & x;
                                if (f == Fn::Tas)
                                    s = a & x;
                                v = static_cast<std::uint8_t>(r & (high + 1));
                                if (cross)
                                    ea = static_cast<std::uint16_t>((v << 8) | (ea & 0xff));
                            }
                            }
                            co_await write(ea, v);
                        } else if (k == Kind::Modify) {
                            const std::uint8_t v = co_await read(ea);
                            co_await write(ea, v, Cycle::Dummy);
                            co_await write(ea, modify(f, v));
                        } else {
                            std::uint8_t v = 0;
                            if (o.mode == Mode::Imm)
                                v = co_await operand();
                            else
                                v = co_await read(ea);
                            take(f, v);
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
            p |= IF;
            const std::uint16_t v = nmi ? 0xfffa : 0xfffe;
            nmi = false;
            const std::uint8_t lo = co_await read(v);
            pc = word(lo, co_await read(static_cast<std::uint16_t>(v + 1)));
        }
    }
};

} // namespace theseus::m6502
