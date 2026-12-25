// Instructions of the W65C02S: what each opcode does and how it finds its operand, and the text of an
// instruction as ca65 takes it with .setcpu "65C02". SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus::w65c02 {

enum class Fn : std::uint8_t {
    Ora, And, Eor, Adc, Sta, Lda, Cmp, Sbc, Asl, Rol, Lsr, Ror, Stx, Ldx, Dec, Inc,
    Bit, Sty, Ldy, Cpy, Cpx, Tsb, Trb, Stz, Jmp, Jsr, Rts, Rti, Brk,
    Bpl, Bmi, Bvc, Bvs, Bcc, Bcs, Bne, Beq, Bra,
    Clc, Sec, Cli, Sei, Clv, Cld, Sed,
    Tax, Txa, Tay, Tya, Tsx, Txs, Inx, Dex, Iny, Dey,
    Pha, Pla, Php, Plp, Phx, Plx, Phy, Ply,
    Rmb, Smb, Bbr, Bbs, Nop, Wai, Stp,
    None, // an opcode the datasheet leaves unused: a NOP of its own size and cycles
};

inline const char *const kNames[] = {
    "ora", "and", "eor", "adc", "sta", "lda", "cmp", "sbc", "asl", "rol", "lsr", "ror", "stx", "ldx", "dec", "inc",
    "bit", "sty", "ldy", "cpy", "cpx", "tsb", "trb", "stz", "jmp", "jsr", "rts", "rti", "brk",
    "bpl", "bmi", "bvc", "bvs", "bcc", "bcs", "bne", "beq", "bra",
    "clc", "sec", "cli", "sei", "clv", "cld", "sed",
    "tax", "txa", "tay", "tya", "tsx", "txs", "inx", "dex", "iny", "dey",
    "pha", "pla", "php", "plp", "phx", "plx", "phy", "ply",
    "rmb", "smb", "bbr", "bbs", "nop", "wai", "stp", "",
};

enum class Mode : std::uint8_t {
    Imp,    // implied, or the stack
    Acc,    // A
    Imm,    // #n
    Zp,     // zp
    ZpX,    // zp,X
    ZpY,    // zp,Y
    Izx,    // (zp,X)
    Izy,    // (zp),Y
    Izp,    // (zp)
    Abs,    // a
    AbsX,   // a,X
    AbsY,   // a,Y
    Ind,    // (a)
    Iax,    // (a,X)
    Rel,    // r
    ZpRel,  // zp,r
    Long,   // 5C: three bytes and eight cycles, with no operand of use
};

struct Op {
    Fn fn;
    Mode mode;
};

// Table 5-2 of the WDC datasheet, the opcode matrix, row by row.
#define O(f, m) Op{Fn::f, Mode::m}
inline constexpr Op kOps[256] = {
    O(Brk, Imp), O(Ora, Izx), O(None, Imm), O(None, Imp), O(Tsb, Zp),  O(Ora, Zp),  O(Asl, Zp),  O(Rmb, Zp),
    O(Php, Imp), O(Ora, Imm), O(Asl, Acc), O(None, Imp), O(Tsb, Abs), O(Ora, Abs), O(Asl, Abs), O(Bbr, ZpRel),
    O(Bpl, Rel), O(Ora, Izy), O(Ora, Izp), O(None, Imp), O(Trb, Zp),  O(Ora, ZpX), O(Asl, ZpX), O(Rmb, Zp),
    O(Clc, Imp), O(Ora, AbsY), O(Inc, Acc), O(None, Imp), O(Trb, Abs), O(Ora, AbsX), O(Asl, AbsX), O(Bbr, ZpRel),
    O(Jsr, Abs), O(And, Izx), O(None, Imm), O(None, Imp), O(Bit, Zp),  O(And, Zp),  O(Rol, Zp),  O(Rmb, Zp),
    O(Plp, Imp), O(And, Imm), O(Rol, Acc), O(None, Imp), O(Bit, Abs), O(And, Abs), O(Rol, Abs), O(Bbr, ZpRel),
    O(Bmi, Rel), O(And, Izy), O(And, Izp), O(None, Imp), O(Bit, ZpX), O(And, ZpX), O(Rol, ZpX), O(Rmb, Zp),
    O(Sec, Imp), O(And, AbsY), O(Dec, Acc), O(None, Imp), O(Bit, AbsX), O(And, AbsX), O(Rol, AbsX), O(Bbr, ZpRel),
    O(Rti, Imp), O(Eor, Izx), O(None, Imm), O(None, Imp), O(None, Zp), O(Eor, Zp),  O(Lsr, Zp),  O(Rmb, Zp),
    O(Pha, Imp), O(Eor, Imm), O(Lsr, Acc), O(None, Imp), O(Jmp, Abs), O(Eor, Abs), O(Lsr, Abs), O(Bbr, ZpRel),
    O(Bvc, Rel), O(Eor, Izy), O(Eor, Izp), O(None, Imp), O(None, ZpX), O(Eor, ZpX), O(Lsr, ZpX), O(Rmb, Zp),
    O(Cli, Imp), O(Eor, AbsY), O(Phy, Imp), O(None, Imp), O(None, Long), O(Eor, AbsX), O(Lsr, AbsX), O(Bbr, ZpRel),
    O(Rts, Imp), O(Adc, Izx), O(None, Imm), O(None, Imp), O(Stz, Zp),  O(Adc, Zp),  O(Ror, Zp),  O(Rmb, Zp),
    O(Pla, Imp), O(Adc, Imm), O(Ror, Acc), O(None, Imp), O(Jmp, Ind), O(Adc, Abs), O(Ror, Abs), O(Bbr, ZpRel),
    O(Bvs, Rel), O(Adc, Izy), O(Adc, Izp), O(None, Imp), O(Stz, ZpX), O(Adc, ZpX), O(Ror, ZpX), O(Rmb, Zp),
    O(Sei, Imp), O(Adc, AbsY), O(Ply, Imp), O(None, Imp), O(Jmp, Iax), O(Adc, AbsX), O(Ror, AbsX), O(Bbr, ZpRel),
    O(Bra, Rel), O(Sta, Izx), O(None, Imm), O(None, Imp), O(Sty, Zp),  O(Sta, Zp),  O(Stx, Zp),  O(Smb, Zp),
    O(Dey, Imp), O(Bit, Imm), O(Txa, Imp), O(None, Imp), O(Sty, Abs), O(Sta, Abs), O(Stx, Abs), O(Bbs, ZpRel),
    O(Bcc, Rel), O(Sta, Izy), O(Sta, Izp), O(None, Imp), O(Sty, ZpX), O(Sta, ZpX), O(Stx, ZpY), O(Smb, Zp),
    O(Tya, Imp), O(Sta, AbsY), O(Txs, Imp), O(None, Imp), O(Stz, Abs), O(Sta, AbsX), O(Stz, AbsX), O(Bbs, ZpRel),
    O(Ldy, Imm), O(Lda, Izx), O(Ldx, Imm), O(None, Imp), O(Ldy, Zp),  O(Lda, Zp),  O(Ldx, Zp),  O(Smb, Zp),
    O(Tay, Imp), O(Lda, Imm), O(Tax, Imp), O(None, Imp), O(Ldy, Abs), O(Lda, Abs), O(Ldx, Abs), O(Bbs, ZpRel),
    O(Bcs, Rel), O(Lda, Izy), O(Lda, Izp), O(None, Imp), O(Ldy, ZpX), O(Lda, ZpX), O(Ldx, ZpY), O(Smb, Zp),
    O(Clv, Imp), O(Lda, AbsY), O(Tsx, Imp), O(None, Imp), O(Ldy, AbsX), O(Lda, AbsX), O(Ldx, AbsY), O(Bbs, ZpRel),
    O(Cpy, Imm), O(Cmp, Izx), O(None, Imm), O(None, Imp), O(Cpy, Zp),  O(Cmp, Zp),  O(Dec, Zp),  O(Smb, Zp),
    O(Iny, Imp), O(Cmp, Imm), O(Dex, Imp), O(Wai, Imp), O(Cpy, Abs), O(Cmp, Abs), O(Dec, Abs), O(Bbs, ZpRel),
    O(Bne, Rel), O(Cmp, Izy), O(Cmp, Izp), O(None, Imp), O(None, ZpX), O(Cmp, ZpX), O(Dec, ZpX), O(Smb, Zp),
    O(Cld, Imp), O(Cmp, AbsY), O(Phx, Imp), O(Stp, Imp), O(None, Abs), O(Cmp, AbsX), O(Dec, AbsX), O(Bbs, ZpRel),
    O(Cpx, Imm), O(Sbc, Izx), O(None, Imm), O(None, Imp), O(Cpx, Zp),  O(Sbc, Zp),  O(Inc, Zp),  O(Smb, Zp),
    O(Inx, Imp), O(Sbc, Imm), O(Nop, Imp), O(None, Imp), O(Cpx, Abs), O(Sbc, Abs), O(Inc, Abs), O(Bbs, ZpRel),
    O(Beq, Rel), O(Sbc, Izy), O(Sbc, Izp), O(None, Imp), O(None, ZpX), O(Sbc, ZpX), O(Inc, ZpX), O(Smb, Zp),
    O(Sed, Imp), O(Sbc, AbsY), O(Plx, Imp), O(None, Imp), O(None, Abs), O(Sbc, AbsX), O(Inc, AbsX), O(Bbs, ZpRel),
};
#undef O

// Bytes of an instruction, the opcode included.
constexpr int length(Mode m) {
    switch (m) {
    case Mode::Imp:
    case Mode::Acc: return 1;
    case Mode::Abs:
    case Mode::AbsX:
    case Mode::AbsY:
    case Mode::Ind:
    case Mode::Iax:
    case Mode::ZpRel:
    case Mode::Long: return 3;
    default: return 2;
    }
}

// `byte` gives a byte of code, or -1 where it is not known. Unused opcodes are written as the bytes they take.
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
    auto target = [&](int offset, int next) { return static_cast<unsigned>((at + next + offset) & 0xffff); };
    const std::string name =
        std::string(kNames[static_cast<int>(op.fn)]) +
        (op.fn == Fn::Rmb || op.fn == Fn::Smb || op.fn == Fn::Bbr || op.fn == Fn::Bbs ? std::to_string(first >> 4 & 7) : "");
    const char *m = name.c_str();
    if (op.fn == Fn::None) {
        if (n == 1)
            put(".byte $%02x", b[0]);
        else if (n == 2)
            put(".byte $%02x,$%02x", b[0], b[1]);
        else
            put(".byte $%02x,$%02x,$%02x", b[0], b[1], b[2]);
        return {s, n};
    }
    switch (op.mode) {
    case Mode::Imp: put("%s", m); break;
    case Mode::Acc: put("%s a", m); break;
    case Mode::Imm: put("%s #$%02x", m, zp); break;
    case Mode::Zp: put("%s $%02x", m, zp); break;
    case Mode::ZpX: put("%s $%02x,x", m, zp); break;
    case Mode::ZpY: put("%s $%02x,y", m, zp); break;
    case Mode::Izx: put("%s ($%02x,x)", m, zp); break;
    case Mode::Izy: put("%s ($%02x),y", m, zp); break;
    case Mode::Izp: put("%s ($%02x)", m, zp); break;
    case Mode::Abs: put("%s %s$%04x", m, far, word); break;
    case Mode::AbsX: put("%s %s$%04x,x", m, far, word); break;
    case Mode::AbsY: put("%s %s$%04x,y", m, far, word); break;
    case Mode::Ind: put("%s ($%04x)", m, word); break;
    case Mode::Iax: put("%s ($%04x,x)", m, word); break;
    case Mode::Rel: put("%s $%04x", m, target(static_cast<std::int8_t>(b[1]), 2)); break;
    case Mode::ZpRel: put("%s $%02x,$%04x", m, zp, target(static_cast<std::int8_t>(b[2]), 3)); break;
    case Mode::Long: break;
    }
    return {s, n};
}

} // namespace theseus::w65c02
