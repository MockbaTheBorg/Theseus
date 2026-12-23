// The instruction set of the 8-bit AVR, for the chips of the family to share. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: the AVR Instruction Set Manual (DS40002198A).
//
// Core<Chip> runs one instruction at a time on the registers, the program counter and the flash that it keeps. It
// knows nothing of the chip around it: for the data space, the I/O registers, sleep, the watchdog and SPM it calls
// the chip, which derives from it (Avr : Core<Avr>) and gives these, at least to the core as a friend:
//
//   void load(int address, int target);        a byte of the data space into a register, or PC bits (put)
//   void store(int address, std::uint8_t);
//   std::uint8_t read_io(int address);         IN, SBIC and SBIS, at data addresses
//   void write_io(int address, std::uint8_t);  OUT
//   void io_bit(int address, int bit, bool);   SBI and CBI
//   void sleep();  void watchdog_reset();  int spm();        SLEEP, WDR, and SPM with its cycles
//   int flash_words() const;  bool has_jmp() const;  int stack_bottom() const;
//   void warn(const char *code, const char *message);
#pragma once

#include <cstdint>
#include <vector>

#include "disassemble/avr.h"

namespace theseus::avr {

// SREG
enum { C = 1, Z = 2, N = 4, V = 8, S = 16, H = 32, T = 64, I = 128 };

template <class Chip> class Core {
  protected:
    Core(std::size_t flash_bytes, std::size_t data_bytes) : flash_(flash_bytes, 0xff), d_(data_bytes, 0) {}

    std::vector<std::uint8_t> flash_;
    std::vector<std::uint8_t> d_; // R0 to R31 first; a chip whose data space begins with them keeps all of it here
    std::uint32_t pc_ = 0;        // in words
    std::uint16_t op_ = 0, sp_ = 0;
    std::uint8_t sreg_ = 0;
    bool hold_ = false; // the next instruction comes before an interrupt: after SEI and RETI

    std::uint16_t word(int a) const {
        return static_cast<std::uint16_t>(flash_[2 * static_cast<std::size_t>(a)] |
                                          flash_[2 * static_cast<std::size_t>(a) + 1] << 8);
    }
    std::uint16_t pair(int r) const { return static_cast<std::uint16_t>(d_[r] | d_[r + 1] << 8); }
    void set_pair(int r, unsigned v) {
        d_[r] = static_cast<std::uint8_t>(v);
        d_[r + 1] = static_cast<std::uint8_t>(v >> 8);
    }

    // `target` gets a byte that a load brings: a register, or 32, 33 and 34 for bits 8 to 15, 0 to 7 and 16 to 23
    // of the PC, as RET takes them from the stack.
    void put(int target, std::uint8_t v) {
        if (target < 32)
            d_[target] = v;
        else if (target == 32)
            pc_ = (pc_ & ~0xff00u) | std::uint32_t(v) << 8;
        else if (target == 33)
            pc_ = (pc_ & ~0xffu) | v;
        else
            pc_ = (pc_ & ~0xff0000u) | std::uint32_t(v) << 16;
    }
    void push(std::uint8_t v) {
        chip().store(sp_, v);
        sp_ = static_cast<std::uint16_t>(sp_ - 1);
        if (sp_ < chip().stack_bottom())
            chip().warn("stack", "the stack pointer went below the SRAM");
    }
    void pop(int target) {
        sp_ = static_cast<std::uint16_t>(sp_ + 1);
        chip().load(sp_, target);
    }
    void push_pc(unsigned v) {
        push(static_cast<std::uint8_t>(v));
        push(static_cast<std::uint8_t>(v >> 8));
    }
    void pop_pc() {
        pop(32);
        pop(33);
        pc_ = static_cast<std::uint32_t>(pc_ % chip().flash_words());
    }

    // ------------------------------------------------------------ instructions

    void flags(int mask, int value) { sreg_ = static_cast<std::uint8_t>((sreg_ & ~mask) | (value & mask)); }
    // N, Z and S from a result, with V given.
    void nzs(unsigned r, bool v, bool keep_z = false) {
        const bool n = r >> 7 & 1;
        const bool z = keep_z ? (r & 0xff) == 0 && sreg_ & Z : (r & 0xff) == 0;
        flags(N | Z | V | S, (n ? N : 0) | (z ? Z : 0) | (v ? V : 0) | (n != v ? S : 0));
    }
    std::uint8_t add(unsigned a, unsigned b, unsigned c) {
        const unsigned r = (a + b + c) & 0xff;
        const unsigned carries = (a & b) | (b & ~r) | (~r & a);
        nzs(r, ((a & b & ~r) | (~a & ~b & r)) >> 7 & 1);
        flags(H | C, (carries >> 3 & 1 ? H : 0) | (carries >> 7 & 1 ? C : 0));
        return static_cast<std::uint8_t>(r);
    }
    std::uint8_t sub(unsigned a, unsigned b, unsigned c, bool keep_z) {
        const unsigned r = (a - b - c) & 0xff;
        const unsigned borrows = (~a & b) | (b & r) | (r & ~a);
        nzs(r, ((a & ~b & ~r) | (~a & b & r)) >> 7 & 1, keep_z);
        flags(H | C, (borrows >> 3 & 1 ? H : 0) | (borrows >> 7 & 1 ? C : 0));
        return static_cast<std::uint8_t>(r);
    }
    std::uint8_t logic(unsigned r) {
        nzs(r, false);
        return static_cast<std::uint8_t>(r);
    }
    void product(unsigned r, bool fractional) { // R1:R0
        const bool carry = r >> 15 & 1;
        if (fractional)
            r <<= 1;
        r &= 0xffff;
        set_pair(0, r);
        flags(C | Z, (carry ? C : 0) | (r == 0 ? Z : 0));
    }
    // Skips the next instruction: one more cycle, or two for one of two words.
    int skip() {
        const int more = avr_two_words(word(pc_)) ? 2 : 1;
        pc_ = static_cast<std::uint32_t>((pc_ + more) % chip().flash_words());
        return more;
    }
    void bad() {
        if (op_ == 0xffff)
            chip().warn("erased", "the program ran into erased flash (FFFF); a programmed BOOTRST fuse without a boot loader does that");
        else
            chip().warn("opcode", "an instruction that this chip does not have");
    }

    int execute() {
        const unsigned w = op_;
        const int d = w >> 4 & 31, r = (w >> 5 & 16) | (w & 15), hi = 16 + (w >> 4 & 15);
        const unsigned k = (w >> 4 & 0xf0) | (w & 15);
        std::uint8_t &rd = d_[d];
        const std::uint8_t rr = d_[r];
        const unsigned carry = sreg_ & C;
        switch (w >> 12) {
        case 0:
            switch (w >> 8) {
            case 0:
                if (w)
                    bad();
                return 1;
            case 1:
                set_pair((w >> 4 & 15) * 2, pair((w & 15) * 2));
                return 1;
            case 2:
                product(static_cast<unsigned>(static_cast<std::int8_t>(d_[hi]) * static_cast<std::int8_t>(d_[16 + (w & 15)])), false);
                return 2;
            case 3: {
                const int a = 16 + (w >> 4 & 7), b = 16 + (w & 7), kind = (w >> 6 & 2) | (w >> 3 & 1);
                const int sa = static_cast<std::int8_t>(d_[a]), sb = static_cast<std::int8_t>(d_[b]);
                const int ua = d_[a], ub = d_[b];
                const int v = kind == 0 ? sa * ub : kind == 1 ? ua * ub : kind == 2 ? sa * sb : sa * ub;
                product(static_cast<unsigned>(v), kind != 0);
                return 2;
            }
            default:
                switch (w >> 10 & 3) {
                case 1: sub(rd, rr, carry, true); return 1;      // CPC
                case 2: rd = sub(rd, rr, carry, true); return 1; // SBC
                default: rd = add(rd, rr, 0); return 1;          // ADD
                }
            }
        case 1:
            switch (w >> 10 & 3) {
            case 0: return rd == rr ? 1 + skip() : 1; // CPSE
            case 1: sub(rd, rr, 0, false); return 1;  // CP
            case 2: rd = sub(rd, rr, 0, false); return 1;
            default: rd = add(rd, rr, carry); return 1; // ADC
            }
        case 2:
            switch (w >> 10 & 3) {
            case 0: rd = logic(rd & rr); return 1;
            case 1: rd = logic(rd ^ rr); return 1;
            case 2: rd = logic(rd | rr); return 1;
            default: rd = rr; return 1;
            }
        case 3: sub(d_[hi], k, 0, false); return 1;                 // CPI
        case 4: d_[hi] = sub(d_[hi], k, carry, true); return 1;    // SBCI
        case 5: d_[hi] = sub(d_[hi], k, 0, false); return 1;       // SUBI
        case 6: d_[hi] = logic(d_[hi] | k); return 1;              // ORI
        case 7: d_[hi] = logic(d_[hi] & k); return 1;              // ANDI
        case 8: case 10: { // LDD and STD
            const int q = (w >> 8 & 0x20) | (w >> 7 & 0x18) | (w & 7);
            const int a = pair(w & 8 ? 28 : 30) + q;
            if (w & 0x200)
                chip().store(a, rd);
            else
                chip().load(a, d);
            return 2;
        }
        case 9: return group9(w, d, r);
        case 11: {
            const int a = 0x20 + ((w >> 5 & 0x30) | (w & 15));
            if (w & 0x800)
                chip().write_io(a, rd);
            else
                rd = chip().read_io(a);
            return 1;
        }
        case 12: case 13: {
            const int off = static_cast<int>(w << 20) >> 20;
            if (w & 0x1000) {
                push_pc(pc_);
                pc_ = static_cast<std::uint32_t>((pc_ + off + chip().flash_words()) % chip().flash_words());
                return 3;
            }
            pc_ = static_cast<std::uint32_t>((pc_ + off + chip().flash_words()) % chip().flash_words());
            return 2;
        }
        case 14: d_[hi] = static_cast<std::uint8_t>(k); return 1;
        default: {
            const int b = w & 7;
            if (!(w & 0x800)) { // BRBS, BRBC
                const bool set = sreg_ >> b & 1;
                if (set == !(w & 0x400)) {
                    const int off = static_cast<int>(w << 22) >> 25;
                    pc_ = static_cast<std::uint32_t>((pc_ + off + chip().flash_words()) % chip().flash_words());
                    return 2;
                }
                return 1;
            }
            if (w & 8) {
                bad();
                return 1;
            }
            switch (w >> 9 & 3) {
            case 0: rd = static_cast<std::uint8_t>((rd & ~(1 << b)) | (sreg_ & T ? 1 << b : 0)); return 1; // BLD
            case 1: flags(T, rd >> b & 1 ? T : 0); return 1;                                             // BST
            case 2: return rd >> b & 1 ? 1 : 1 + skip();                                                 // SBRC
            default: return rd >> b & 1 ? 1 + skip() : 1;                                                // SBRS
            }
        }
        }
    }

    int group9(unsigned w, int d, int r) {
        std::uint8_t &rd = d_[d];
        if ((w & 0xfc00) == 0x9000) { // loads and stores
            const bool st = w & 0x200;
            const unsigned how = w & 15;
            auto indirect = [&](int reg, int change) {
                int a = pair(reg);
                if (change < 0)
                    a = (a - 1) & 0xffff, set_pair(reg, static_cast<unsigned>(a));
                if (st)
                    chip().store(a, rd);
                else
                    chip().load(a, d);
                if (change > 0)
                    set_pair(reg, static_cast<unsigned>(a + 1));
                return 2;
            };
            switch (how) {
            case 0: {
                const int a = word(pc_);
                pc_ = static_cast<std::uint32_t>((pc_ + 1) % chip().flash_words());
                if (st)
                    chip().store(a, rd);
                else
                    chip().load(a, d);
                return 2;
            }
            case 1: return indirect(30, 1);
            case 2: return indirect(30, -1);
            case 9: return indirect(28, 1);
            case 10: return indirect(28, -1);
            case 12: return indirect(26, 0);
            case 13: return indirect(26, 1);
            case 14: return indirect(26, -1);
            case 15:
                if (st)
                    push(rd);
                else
                    pop(d);
                return 2;
            case 4: case 5:
                if (st)
                    break;
                rd = flash_[pair(30) % flash_.size()];
                if (how == 5)
                    set_pair(30, pair(30) + 1u);
                return 3;
            default: break;
            }
            bad();
            return 1;
        }
        if ((w & 0xfe00) == 0x9400 && (w & 15) < 8 && (w & 15) != 4) {
            const unsigned v = rd, c = sreg_ & C;
            switch (w & 15) {
            case 0: rd = logic(~v & 0xff), flags(C, C); return 1; // COM
            case 1:                                                // NEG
                rd = static_cast<std::uint8_t>(-static_cast<int>(v));
                nzs(rd, rd == 0x80);
                flags(H | C, ((rd | v) >> 3 & 1 ? H : 0) | (rd ? C : 0));
                return 1;
            case 2: rd = static_cast<std::uint8_t>(v << 4 | v >> 4); return 1;
            case 3: rd = static_cast<std::uint8_t>(v + 1), nzs(rd, rd == 0x80); return 1;
            default: { // ASR, LSR, ROR
                const unsigned top = (w & 15) == 5 ? v & 0x80 : (w & 15) == 7 ? c << 7 : 0;
                rd = static_cast<std::uint8_t>(v >> 1 | top);
                const bool cc = v & 1, n = rd >> 7 & 1;
                flags(C, cc ? C : 0);
                nzs(rd, n != cc);
                return 1;
            }
            }
        }
        if ((w & 0xfe0f) == 0x940a) {
            rd = static_cast<std::uint8_t>(rd - 1);
            nzs(rd, rd == 0x7f);
            return 1;
        }
        if ((w & 0xff8f) == 0x9408) {
            const int b = w >> 4 & 7;
            sreg_ |= static_cast<std::uint8_t>(1 << b);
            if (b == 7)
                hold_ = true; // SEI: the next instruction comes first
            return 1;
        }
        if ((w & 0xff8f) == 0x9488) {
            sreg_ &= static_cast<std::uint8_t>(~(1 << (w >> 4 & 7)));
            return 1;
        }
        if ((w & 0xfe0c) == 0x940c) { // JMP, CALL
            if (!chip().has_jmp()) {
                bad();
                return 1;
            }
            const unsigned target = word(pc_);
            pc_ = static_cast<std::uint32_t>((pc_ + 1) % chip().flash_words());
            if (w & 2) {
                push_pc(pc_);
                pc_ = static_cast<std::uint32_t>(target % chip().flash_words());
                return 4;
            }
            pc_ = static_cast<std::uint32_t>(target % chip().flash_words());
            return 3;
        }
        if ((w & 0xfe00) == 0x9600) { // ADIW, SBIW
            const int p = 24 + (w >> 3 & 6);
            const unsigned k = (w >> 2 & 0x30) | (w & 15), v = pair(p);
            const bool minus = w & 0x100;
            const unsigned res = (minus ? v - k : v + k) & 0xffff;
            set_pair(p, res);
            const bool r15 = res >> 15 & 1, h7 = v >> 15 & 1;
            const bool vv = minus ? h7 && !r15 : !h7 && r15, cc = minus ? r15 && !h7 : !r15 && h7;
            flags(C | Z | N | V | S, (cc ? C : 0) | (res == 0 ? Z : 0) | (r15 ? N : 0) | (vv ? V : 0) | (r15 != vv ? S : 0));
            return 2;
        }
        if ((w & 0xfc00) == 0x9800) { // CBI, SBIC, SBI, SBIS
            const int a = 0x20 + (w >> 3 & 31), b = w & 7;
            switch (w >> 8 & 3) {
            case 0: chip().io_bit(a, b, false); return 2;
            case 2: chip().io_bit(a, b, true); return 2;
            case 1: return chip().read_io(a) >> b & 1 ? 1 : 1 + skip();
            default: return chip().read_io(a) >> b & 1 ? 1 + skip() : 1;
            }
        }
        if ((w & 0xfc00) == 0x9c00) {
            product(unsigned(rd) * d_[r], false);
            return 2;
        }
        switch (w) {
        case 0x9508: pop_pc(); return 4;                          // RET
        case 0x9518: pop_pc(); sreg_ |= I, hold_ = true; return 4; // RETI
        case 0x9588: chip().sleep(); return 1;
        case 0x9598: return 1; // BREAK, without the debugger
        case 0x95a8: chip().watchdog_reset(); return 1;
        case 0x95c8: d_[0] = flash_[pair(30) % flash_.size()]; return 3;
        case 0x95e8: return chip().spm();
        case 0x9409: pc_ = static_cast<std::uint32_t>(pair(30) % chip().flash_words()); return 2;
        case 0x9509:
            push_pc(pc_);
            pc_ = static_cast<std::uint32_t>(pair(30) % chip().flash_words());
            return 3;
        default: bad(); return 1;
        }
    }


  private:
    Chip &chip() { return static_cast<Chip &>(*this); }
    const Chip &chip() const { return static_cast<const Chip &>(*this); }
};

} // namespace theseus::avr
