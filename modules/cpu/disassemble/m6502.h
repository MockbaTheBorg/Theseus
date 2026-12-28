// Instructions of the NMOS 6502: what each opcode does and how it finds its operand, the undocumented ones
// included, and the text of an instruction as ca65 takes it with .setcpu "6502X". SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus::m6502 {

enum class Fn : std::uint8_t {
    Ora, And, Eor, Adc, Sta, Lda, Cmp, Sbc, Asl, Rol, Lsr, Ror, Stx, Ldx, Dec, Inc,
    Bit, Sty, Ldy, Cpy, Cpx, Jmp, Jsr, Rts, Rti, Brk,
    Bpl, Bmi, Bvc, Bvs, Bcc, Bcs, Bne, Beq,
    Clc, Sec, Cli, Sei, Clv, Cld, Sed,
    Tax, Txa, Tay, Tya, Tsx, Txs, Inx, Dex, Iny, Dey,
    Pha, Pla, Php, Plp, Nop,
    // undocumented
    Slo, Rla, Sre, Rra, Sax, Lax, Dcp, Isc, Anc, Alr, Arr, Axs, Ane, Lxa, Sha, Shx, Shy, Tas, Las, Jam,
};

inline const char *const kNames[] = {
    "ora", "and", "eor", "adc", "sta", "lda", "cmp", "sbc", "asl", "rol", "lsr", "ror", "stx", "ldx", "dec", "inc",
    "bit", "sty", "ldy", "cpy", "cpx", "jmp", "jsr", "rts", "rti", "brk",
    "bpl", "bmi", "bvc", "bvs", "bcc", "bcs", "bne", "beq",
    "clc", "sec", "cli", "sei", "clv", "cld", "sed",
    "tax", "txa", "tay", "tya", "tsx", "txs", "inx", "dex", "iny", "dey",
    "pha", "pla", "php", "plp", "nop",
    "slo", "rla", "sre", "rra", "sax", "lax", "dcp", "isc", "anc", "alr", "arr", "axs", "ane", "lax", "sha", "shx",
    "shy", "tas", "las", "jam",
};

enum class Mode : std::uint8_t {
    Imp,  // implied, or the stack
    Acc,  // A
    Imm,  // #n
    Zp,   // zp
    ZpX,  // zp,X
    ZpY,  // zp,Y
    Izx,  // (zp,X)
    Izy,  // (zp),Y
    Abs,  // a
    AbsX, // a,X
    AbsY, // a,Y
    Ind,  // (a)
    Rel,  // r
};

struct Op {
    Fn fn;
    Mode mode;
};

// The opcode matrix, row by row.
#define O(f, m) Op{Fn::f, Mode::m}
inline constexpr Op kOps[256] = {
    O(Brk, Imp), O(Ora, Izx), O(Jam, Imp), O(Slo, Izx), O(Nop, Zp),  O(Ora, Zp),  O(Asl, Zp),  O(Slo, Zp),
    O(Php, Imp), O(Ora, Imm), O(Asl, Acc), O(Anc, Imm), O(Nop, Abs), O(Ora, Abs), O(Asl, Abs), O(Slo, Abs),
    O(Bpl, Rel), O(Ora, Izy), O(Jam, Imp), O(Slo, Izy), O(Nop, ZpX), O(Ora, ZpX), O(Asl, ZpX), O(Slo, ZpX),
    O(Clc, Imp), O(Ora, AbsY), O(Nop, Imp), O(Slo, AbsY), O(Nop, AbsX), O(Ora, AbsX), O(Asl, AbsX), O(Slo, AbsX),
    O(Jsr, Abs), O(And, Izx), O(Jam, Imp), O(Rla, Izx), O(Bit, Zp),  O(And, Zp),  O(Rol, Zp),  O(Rla, Zp),
    O(Plp, Imp), O(And, Imm), O(Rol, Acc), O(Anc, Imm), O(Bit, Abs), O(And, Abs), O(Rol, Abs), O(Rla, Abs),
    O(Bmi, Rel), O(And, Izy), O(Jam, Imp), O(Rla, Izy), O(Nop, ZpX), O(And, ZpX), O(Rol, ZpX), O(Rla, ZpX),
    O(Sec, Imp), O(And, AbsY), O(Nop, Imp), O(Rla, AbsY), O(Nop, AbsX), O(And, AbsX), O(Rol, AbsX), O(Rla, AbsX),
    O(Rti, Imp), O(Eor, Izx), O(Jam, Imp), O(Sre, Izx), O(Nop, Zp),  O(Eor, Zp),  O(Lsr, Zp),  O(Sre, Zp),
    O(Pha, Imp), O(Eor, Imm), O(Lsr, Acc), O(Alr, Imm), O(Jmp, Abs), O(Eor, Abs), O(Lsr, Abs), O(Sre, Abs),
    O(Bvc, Rel), O(Eor, Izy), O(Jam, Imp), O(Sre, Izy), O(Nop, ZpX), O(Eor, ZpX), O(Lsr, ZpX), O(Sre, ZpX),
    O(Cli, Imp), O(Eor, AbsY), O(Nop, Imp), O(Sre, AbsY), O(Nop, AbsX), O(Eor, AbsX), O(Lsr, AbsX), O(Sre, AbsX),
    O(Rts, Imp), O(Adc, Izx), O(Jam, Imp), O(Rra, Izx), O(Nop, Zp),  O(Adc, Zp),  O(Ror, Zp),  O(Rra, Zp),
    O(Pla, Imp), O(Adc, Imm), O(Ror, Acc), O(Arr, Imm), O(Jmp, Ind), O(Adc, Abs), O(Ror, Abs), O(Rra, Abs),
    O(Bvs, Rel), O(Adc, Izy), O(Jam, Imp), O(Rra, Izy), O(Nop, ZpX), O(Adc, ZpX), O(Ror, ZpX), O(Rra, ZpX),
    O(Sei, Imp), O(Adc, AbsY), O(Nop, Imp), O(Rra, AbsY), O(Nop, AbsX), O(Adc, AbsX), O(Ror, AbsX), O(Rra, AbsX),
    O(Nop, Imm), O(Sta, Izx), O(Nop, Imm), O(Sax, Izx), O(Sty, Zp),  O(Sta, Zp),  O(Stx, Zp),  O(Sax, Zp),
    O(Dey, Imp), O(Nop, Imm), O(Txa, Imp), O(Ane, Imm), O(Sty, Abs), O(Sta, Abs), O(Stx, Abs), O(Sax, Abs),
    O(Bcc, Rel), O(Sta, Izy), O(Jam, Imp), O(Sha, Izy), O(Sty, ZpX), O(Sta, ZpX), O(Stx, ZpY), O(Sax, ZpY),
    O(Tya, Imp), O(Sta, AbsY), O(Txs, Imp), O(Tas, AbsY), O(Shy, AbsX), O(Sta, AbsX), O(Shx, AbsY), O(Sha, AbsY),
    O(Ldy, Imm), O(Lda, Izx), O(Ldx, Imm), O(Lax, Izx), O(Ldy, Zp),  O(Lda, Zp),  O(Ldx, Zp),  O(Lax, Zp),
    O(Tay, Imp), O(Lda, Imm), O(Tax, Imp), O(Lxa, Imm), O(Ldy, Abs), O(Lda, Abs), O(Ldx, Abs), O(Lax, Abs),
    O(Bcs, Rel), O(Lda, Izy), O(Jam, Imp), O(Lax, Izy), O(Ldy, ZpX), O(Lda, ZpX), O(Ldx, ZpY), O(Lax, ZpY),
    O(Clv, Imp), O(Lda, AbsY), O(Tsx, Imp), O(Las, AbsY), O(Ldy, AbsX), O(Lda, AbsX), O(Ldx, AbsY), O(Lax, AbsY),
    O(Cpy, Imm), O(Cmp, Izx), O(Nop, Imm), O(Dcp, Izx), O(Cpy, Zp),  O(Cmp, Zp),  O(Dec, Zp),  O(Dcp, Zp),
    O(Iny, Imp), O(Cmp, Imm), O(Dex, Imp), O(Axs, Imm), O(Cpy, Abs), O(Cmp, Abs), O(Dec, Abs), O(Dcp, Abs),
    O(Bne, Rel), O(Cmp, Izy), O(Jam, Imp), O(Dcp, Izy), O(Nop, ZpX), O(Cmp, ZpX), O(Dec, ZpX), O(Dcp, ZpX),
    O(Cld, Imp), O(Cmp, AbsY), O(Nop, Imp), O(Dcp, AbsY), O(Nop, AbsX), O(Cmp, AbsX), O(Dec, AbsX), O(Dcp, AbsX),
    O(Cpx, Imm), O(Sbc, Izx), O(Nop, Imm), O(Isc, Izx), O(Cpx, Zp),  O(Sbc, Zp),  O(Inc, Zp),  O(Isc, Zp),
    O(Inx, Imp), O(Sbc, Imm), O(Nop, Imp), O(Sbc, Imm), O(Cpx, Abs), O(Sbc, Abs), O(Inc, Abs), O(Isc, Abs),
    O(Beq, Rel), O(Sbc, Izy), O(Jam, Imp), O(Isc, Izy), O(Nop, ZpX), O(Sbc, ZpX), O(Inc, ZpX), O(Isc, ZpX),
    O(Sed, Imp), O(Sbc, AbsY), O(Nop, Imp), O(Isc, AbsY), O(Nop, AbsX), O(Sbc, AbsX), O(Inc, AbsX), O(Isc, AbsX),
};
#undef O

// The documented instructions: all the others are undocumented, EB (SBC #) and EA (NOP) excepted.
inline bool documented(int opcode) {
    const Fn f = kOps[opcode].fn;
    if (opcode == 0xeb)
        return false;
    return f < Fn::Slo && (f != Fn::Nop || opcode == 0xea);
}

// Bytes of an instruction, the opcode included.
constexpr int length(Mode m) {
    switch (m) {
    case Mode::Imp:
    case Mode::Acc: return 1;
    case Mode::Abs:
    case Mode::AbsX:
    case Mode::AbsY:
    case Mode::Ind: return 3;
    default: return 2;
    }
}

// `byte` gives a byte of code, or -1 where it is not known.
template <class Byte> Instruction text(Byte byte, std::uint16_t at) {
    const int first = byte(at);
    if (first < 0)
        return {};
    const Op op = kOps[first];
    const int n = length(op.mode);
    int b[3] = {first, 0, 0};
    for (int i = 1; i < n; i++)
        if ((b[i] = byte(static_cast<std::uint16_t>(at + i))) < 0)
            return {"", n};
    char s[40];
    auto put = [&](const char *f, auto... v) { std::snprintf(s, sizeof s, f, v...); };
    const unsigned zp = static_cast<unsigned>(b[1]), word = zp | static_cast<unsigned>(b[2]) << 8;
    // ca65 takes an absolute address below 100 as one of the zero page unless told otherwise.
    const char *far = word < 0x100 ? "a:" : "";
    const char *m = kNames[static_cast<int>(op.fn)];
    switch (op.mode) {
    case Mode::Imp: put("%s", m); break;
    case Mode::Acc: put("%s a", m); break;
    case Mode::Imm: put("%s #$%02x", m, zp); break;
    case Mode::Zp: put("%s $%02x", m, zp); break;
    case Mode::ZpX: put("%s $%02x,x", m, zp); break;
    case Mode::ZpY: put("%s $%02x,y", m, zp); break;
    case Mode::Izx: put("%s ($%02x,x)", m, zp); break;
    case Mode::Izy: put("%s ($%02x),y", m, zp); break;
    case Mode::Abs: put("%s %s$%04x", m, far, word); break;
    case Mode::AbsX: put("%s %s$%04x,x", m, far, word); break;
    case Mode::AbsY: put("%s %s$%04x,y", m, far, word); break;
    case Mode::Ind: put("%s ($%04x)", m, word); break;
    case Mode::Rel: put("%s $%04x", m, static_cast<unsigned>((at + 2 + static_cast<std::int8_t>(b[1])) & 0xffff)); break;
    }
    return {s, n};
}

} // namespace theseus::m6502
