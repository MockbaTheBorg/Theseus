// The text of a 68000 instruction, in the Motorola syntax that the GNU assembler takes for m68k, with its
// registers written %d0 to %d7, %a0 to %a6 and %sp. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus::m68k {

namespace text_detail {

inline const char *const kConditions[16] = {"t",  "f",  "hi", "ls", "cc", "cs", "ne", "eq",
                                            "vc", "vs", "pl", "mi", "ge", "lt", "gt", "le"};

inline std::string hex(std::uint32_t v) {
    char s[16];
    std::snprintf(s, sizeof s, "0x%x", v);
    return s;
}
inline std::string signed_hex(std::int32_t v) {
    return v < 0 ? "-" + hex(static_cast<std::uint32_t>(-static_cast<std::int64_t>(v))) : hex(static_cast<std::uint32_t>(v));
}
inline std::string areg(int r) { return r == 7 ? "%sp" : "%a" + std::to_string(r); }
inline std::string dreg(int r) { return "%d" + std::to_string(r); }

// The words after the opcode, as they are needed; `ok` goes false when one is not known.
template <class Byte> struct Reader {
    Byte &byte;
    std::uint32_t at; // of the next word
    bool ok = true;
    std::uint16_t word() {
        const int high = byte(at & 0xffffff), low = byte((at + 1) & 0xffffff);
        at += 2;
        if (high < 0 || low < 0) {
            ok = false;
            return 0;
        }
        return static_cast<std::uint16_t>(high << 8 | low);
    }
    std::uint32_t longword() {
        const std::uint32_t high = word();
        return high << 16 | word();
    }
};

// An effective address of `size` bytes (for the immediate data), or "" if the mode and register make none.
template <class Byte> std::string ea(Reader<Byte> &r, int mode, int reg, int size) {
    switch (mode) {
    case 0: return dreg(reg);
    case 1: return areg(reg);
    case 2: return "(" + areg(reg) + ")";
    case 3: return "(" + areg(reg) + ")+";
    case 4: return "-(" + areg(reg) + ")";
    case 5: return signed_hex(static_cast<std::int16_t>(r.word())) + "(" + areg(reg) + ")";
    case 6:
    case 7: {
        if (mode == 7 && reg > 4)
            return "";
        if (mode == 7 && reg == 0)
            return "(" + hex(r.word()) + ").w";
        if (mode == 7 && reg == 1)
            return "(" + hex(r.longword()) + ").l";
        if (mode == 7 && reg == 4) {
            if (size == 4)
                return "#" + hex(r.longword());
            const std::uint16_t w = r.word();
            return "#" + hex(size == 1 ? w & 0xff : w);
        }
        if (mode == 7 && reg == 2)
            return signed_hex(static_cast<std::int16_t>(r.word())) + "(%pc)";
        const std::uint16_t w = r.word();
        const std::string base = mode == 6 ? areg(reg) : "%pc";
        const std::string index = ((w & 0x8000) ? areg(w >> 12 & 7) : dreg(w >> 12 & 7)) + ((w & 0x800) ? ".l" : ".w");
        return signed_hex(static_cast<std::int8_t>(w & 0xff)) + "(" + base + "," + index + ")";
    }
    default: return "";
    }
}

// The registers of MOVEM, as %d0-%d3/%a0; `reversed` for -(An), whose mask runs from A7 down to D0.
inline std::string register_list(std::uint16_t mask, bool reversed) {
    if (reversed) {
        std::uint16_t m = 0;
        for (int i = 0; i < 16; i++)
            if (mask & (1 << i))
                m |= static_cast<std::uint16_t>(1 << (15 - i));
        mask = m;
    }
    std::string out;
    for (int i = 0; i < 16;) {
        if (!(mask & (1 << i))) {
            i++;
            continue;
        }
        int j = i;
        while (j + 1 < 16 && (j + 1) % 8 != 0 && (mask & (1 << (j + 1))))
            j++;
        auto name = [](int n) { return n < 8 ? dreg(n) : areg(n - 8); };
        if (!out.empty())
            out += "/";
        out += name(i);
        if (j > i)
            out += "-" + name(j);
        i = j + 1;
    }
    return out.empty() ? "#0" : out;
}

// The effective addresses an instruction takes, as bits by kind: Dn, An, (An), (An)+, -(An), d16(An),
// d8(An,Xn), abs.w, abs.l, d16(PC), d8(PC,Xn), #.
enum : unsigned {
    ALL = 0xfff, DATA = 0xffd, ALTERABLE = 0x1ff, DATA_ALTERABLE = 0x1fd, MEMORY_ALTERABLE = 0x1fc,
    CONTROL = 0x7e4, CONTROL_ALTERABLE = 0x1e4, NOT_IMMEDIATE = 0x7fd,
};
inline bool takes(int mode, int reg, unsigned kinds) {
    const int kind = mode < 7 ? mode : reg < 5 ? 7 + reg : 12;
    return kind < 12 && (kinds >> kind & 1);
}

} // namespace text_detail

// `byte` gives a byte of code, or -1 where it is not known.
template <class Byte> Instruction text(Byte byte, std::uint32_t at) {
    using namespace text_detail;
    Reader<Byte> r{byte, at};
    const std::uint16_t op = r.word();
    if (!r.ok)
        return {};
    const int mode = op >> 3 & 7, reg = op & 7, rx = op >> 9 & 7, sz = op >> 6 & 3;
    const int size = sz == 0 ? 1 : sz == 1 ? 2 : 4;
    const char *suffix = sz == 0 ? ".b" : sz == 1 ? ".w" : ".l";
    std::string s;
    bool bad = false; // an effective address the instruction does not take
    auto src = [&](int m, int g, int n, unsigned kinds = ALL) {
        if (!takes(m, g, kinds))
            bad = true;
        return ea(r, m, g, n);
    };
    const unsigned no_an = size == 1 ? DATA : ALL; // a byte of An is not an operand
    auto branch_target = [&](std::uint32_t base, std::int32_t disp) { return hex((base + disp) & 0xffffff); };

    switch (op >> 12) {
    case 0:
        if (op & 0x100) {
            if (mode == 1) {
                const std::string d = signed_hex(static_cast<std::int16_t>(r.word())) + "(" + areg(reg) + ")";
                const char *n = (op & 0x40) ? "movep.l " : "movep.w ";
                s = (op & 0x80) ? n + dreg(rx) + "," + d : n + d + "," + dreg(rx);
            } else {
                static const char *const bits[] = {"btst", "bchg", "bclr", "bset"};
                s = std::string(bits[sz]) + " " + dreg(rx) + "," + src(mode, reg, 1, sz ? DATA_ALTERABLE : DATA);
            }
        } else if (rx == 4) {
            static const char *const bits[] = {"btst", "bchg", "bclr", "bset"};
            const std::uint16_t n = r.word();
            s = std::string(bits[sz]) + " #" + std::to_string(n & 0xff) + "," + src(mode, reg, 1, sz ? DATA_ALTERABLE : NOT_IMMEDIATE);
        } else if (sz != 3 && rx != 7) {
            static const char *const names[] = {"ori", "andi", "subi", "addi", "", "eori", "cmpi"};
            if (mode == 7 && reg == 4 && (rx == 0 || rx == 1 || rx == 5) && size < 4) {
                const std::uint16_t w = r.word();
                s = std::string(names[rx]) + " #" + hex(size == 1 ? w & 0xff : w) + (size == 1 ? ",%ccr" : ",%sr");
            } else {
                const std::string imm = src(7, 4, size);
                s = std::string(names[rx]) + suffix + " " + imm + "," + src(mode, reg, size, DATA_ALTERABLE);
            }
        }
        break;
    case 1:
    case 2:
    case 3: {
        const int n = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
        const char *x = n == 1 ? ".b" : n == 2 ? ".w" : ".l";
        const std::string from = src(mode, reg, n, n == 1 ? DATA : ALL);
        const int dmode = op >> 6 & 7;
        const std::string to = src(dmode, rx, n, n == 1 ? DATA_ALTERABLE : ALTERABLE);
        if (!from.empty() && !to.empty() && !(dmode == 1 && n == 1))
            s = std::string(dmode == 1 ? "movea" : "move") + x + " " + from + "," + to;
        break;
    }
    case 4:
        if ((op & 0x1c0) == 0x1c0)
            s = "lea " + src(mode, reg, 4, CONTROL) + "," + areg(rx);
        else if ((op & 0x1c0) == 0x180)
            s = "chk.w " + src(mode, reg, 2, DATA) + "," + dreg(rx);
        else
            switch (op >> 8 & 15) {
            case 0: s = sz == 3 ? "move.w %sr," + src(mode, reg, 2, DATA_ALTERABLE) : std::string("negx") + suffix + " " + src(mode, reg, size, DATA_ALTERABLE); break;
            case 2: if (sz != 3) s = std::string("clr") + suffix + " " + src(mode, reg, size, DATA_ALTERABLE); break;
            case 4: s = sz == 3 ? "move.w " + src(mode, reg, 2, DATA) + ",%ccr" : std::string("neg") + suffix + " " + src(mode, reg, size, DATA_ALTERABLE); break;
            case 6: s = sz == 3 ? "move.w " + src(mode, reg, 2, DATA) + ",%sr" : std::string("not") + suffix + " " + src(mode, reg, size, DATA_ALTERABLE); break;
            case 8:
                if (sz == 0)
                    s = "nbcd " + src(mode, reg, 1, DATA_ALTERABLE);
                else if (sz == 1)
                    s = mode == 0 ? "swap " + dreg(reg) : "pea " + src(mode, reg, 4, CONTROL);
                else if (mode == 0)
                    s = (sz == 2 ? "ext.w " : "ext.l ") + dreg(reg);
                else {
                    const std::uint16_t mask = r.word();
                    s = std::string(sz == 2 ? "movem.w " : "movem.l ") + register_list(mask, mode == 4) + "," +
                        src(mode, reg, 4, CONTROL_ALTERABLE | 0x10);
                }
                break;
            case 10:
                if (op == 0x4afc)
                    s = "illegal";
                else
                    s = sz == 3 ? "tas " + src(mode, reg, 1, DATA_ALTERABLE) : std::string("tst") + suffix + " " + src(mode, reg, size, DATA_ALTERABLE);
                break;
            case 12:
                if (sz >= 2) {
                    const std::uint16_t mask = r.word();
                    s = std::string(sz == 2 ? "movem.w " : "movem.l ") + src(mode, reg, 4, CONTROL | 0x8) + "," + register_list(mask, false);
                }
                break;
            case 14:
                if (sz == 2)
                    s = "jsr " + src(mode, reg, 4, CONTROL);
                else if (sz == 3)
                    s = "jmp " + src(mode, reg, 4, CONTROL);
                else
                    switch (op & 0xf8) {
                    case 0x40:
                    case 0x48: s = "trap #" + std::to_string(op & 15); break;
                    case 0x50: s = "link " + areg(reg) + ",#" + signed_hex(static_cast<std::int16_t>(r.word())); break;
                    case 0x58: s = "unlk " + areg(reg); break;
                    case 0x60: s = "move.l " + areg(reg) + ",%usp"; break;
                    case 0x68: s = "move.l %usp," + areg(reg); break;
                    case 0x70: {
                        static const char *const names[] = {"reset", "nop", "stop", "rte", "", "rts", "trapv", "rtr"};
                        s = names[op & 7];
                        if ((op & 7) == 2)
                            s += " #" + hex(r.word());
                        break;
                    }
                    default: break;
                    }
                break;
            default: break;
            }
        break;
    case 5:
        if (sz == 3) {
            const int cc = op >> 8 & 15;
            if (mode == 1) {
                const std::uint32_t base = r.at;
                const std::int16_t disp = static_cast<std::int16_t>(r.word());
                s = std::string(cc == 1 ? "dbra" : std::string("db") + kConditions[cc]) + " " + dreg(reg) + "," +
                    branch_target(base, disp);
            } else
                s = std::string("s") + kConditions[cc] + " " + src(mode, reg, 1, DATA_ALTERABLE);
        } else {
            const int q = rx ? rx : 8;
            s = std::string((op & 0x100) ? "subq" : "addq") + suffix + " #" + std::to_string(q) + "," + src(mode, reg, size, size == 1 ? DATA_ALTERABLE : ALTERABLE);
        }
        break;
    case 6: {
        const int cc = op >> 8 & 15;
        const std::uint32_t base = r.at;
        std::int32_t disp = static_cast<std::int8_t>(op & 0xff);
        const bool word = disp == 0;
        if (word)
            disp = static_cast<std::int16_t>(r.word());
        const std::string name = cc == 0 ? "bra" : cc == 1 ? "bsr" : std::string("b") + kConditions[cc];
        s = name + (word ? ".w " : ".s ") + branch_target(base, disp);
        break;
    }
    case 7:
        if (!(op & 0x100))
            s = "moveq #" + std::to_string(static_cast<std::int8_t>(op & 0xff)) + "," + dreg(rx);
        break;
    case 8:
    case 12: {
        const int opmode = op >> 6 & 7;
        const bool is_and = (op >> 12) == 12;
        if (opmode == 3 || opmode == 7)
            s = std::string(is_and ? (opmode == 3 ? "mulu.w " : "muls.w ") : (opmode == 3 ? "divu.w " : "divs.w ")) +
                src(mode, reg, 2, DATA) + "," + dreg(rx);
        else if (opmode == 4 && mode < 2)
            s = std::string(is_and ? "abcd " : "sbcd ") +
                (mode ? "-(" + areg(reg) + "),-(" + areg(rx) + ")" : dreg(reg) + "," + dreg(rx));
        else if (is_and && opmode == 5 && mode == 0)
            s = "exg " + dreg(rx) + "," + dreg(reg);
        else if (is_and && opmode == 5 && mode == 1)
            s = "exg " + areg(rx) + "," + areg(reg);
        else if (is_and && opmode == 6 && mode == 1)
            s = "exg " + dreg(rx) + "," + areg(reg);
        else {
            const char *n = is_and ? "and" : "or";
            s = (opmode & 4) ? std::string(n) + suffix + " " + dreg(rx) + "," + src(mode, reg, size, MEMORY_ALTERABLE)
                             : std::string(n) + suffix + " " + src(mode, reg, size, DATA) + "," + dreg(rx);
        }
        break;
    }
    case 9:
    case 13: {
        const char *n = (op >> 12) == 9 ? "sub" : "add";
        const int opmode = op >> 6 & 7;
        if (opmode == 3 || opmode == 7)
            s = std::string(n) + "a" + (opmode == 3 ? ".w " : ".l ") + src(mode, reg, opmode == 3 ? 2 : 4) + "," + areg(rx);
        else if ((opmode & 4) && mode < 2)
            s = std::string(n) + "x" + suffix + " " +
                (mode ? "-(" + areg(reg) + "),-(" + areg(rx) + ")" : dreg(reg) + "," + dreg(rx));
        else
            s = (opmode & 4) ? std::string(n) + suffix + " " + dreg(rx) + "," + src(mode, reg, size, MEMORY_ALTERABLE)
                             : std::string(n) + suffix + " " + src(mode, reg, size, no_an) + "," + dreg(rx);
        break;
    }
    case 11: {
        const int opmode = op >> 6 & 7;
        if (opmode == 3 || opmode == 7)
            s = std::string("cmpa") + (opmode == 3 ? ".w " : ".l ") + src(mode, reg, opmode == 3 ? 2 : 4) + "," + areg(rx);
        else if (opmode < 3)
            s = std::string("cmp") + suffix + " " + src(mode, reg, size, no_an) + "," + dreg(rx);
        else if (mode == 1)
            s = std::string("cmpm") + suffix + " (" + areg(reg) + ")+,(" + areg(rx) + ")+";
        else
            s = std::string("eor") + suffix + " " + dreg(rx) + "," + src(mode, reg, size, DATA_ALTERABLE);
        break;
    }
    case 14: {
        static const char *const names[] = {"as", "ls", "rox", "ro"};
        const char *dir = (op & 0x100) ? "l" : "r";
        if (sz == 3) {
            if (!(op & 0x800))
                s = std::string(names[rx & 3]) + dir + ".w " + src(mode, reg, 2, MEMORY_ALTERABLE);
        } else {
            const std::string count = (op & 0x20) ? dreg(rx) : "#" + std::to_string(rx ? rx : 8);
            s = std::string(names[op >> 3 & 3]) + dir + suffix + " " + count + "," + dreg(reg);
        }
        break;
    }
    default: break;
    }
    const int length = static_cast<int>(r.at - at);
    if (!r.ok)
        return {"", length};
    // Anything without a meaning, or with an effective address that has none, is written as its word.
    if (bad || s.empty() || s.back() == ' ' || s.back() == ',' || s.find(", ") != std::string::npos ||
        s.find(",,") != std::string::npos)
        return {".word " + hex(op), 2};
    return {s, length};
}

} // namespace theseus::m68k
