// Instructions of the Z80 in text, as pasmo takes them. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus {

// `byte` gives a byte of code, or -1 where it is not known. Decoded by the fields x, y, z, p and q of the opcode.
template <class Byte> Instruction z80_text(Byte byte, std::uint16_t at) {
    static const char *const r8[8] = {"b", "c", "d", "e", "h", "l", "(hl)", "a"};
    static const char *const rp[4] = {"bc", "de", "hl", "sp"};
    static const char *const rp2[4] = {"bc", "de", "hl", "af"};
    static const char *const cc[8] = {"nz", "z", "nc", "c", "po", "pe", "p", "m"};
    static const char *const alu[8] = {"add a,", "adc a,", "sub ", "sbc a,", "and ", "xor ", "or ", "cp "};
    static const char *const rot[8] = {"rlc", "rrc", "rl", "rr", "sla", "sra", "sll", "srl"};
    static const char *const misc[8] = {"rlca", "rrca", "rla", "rra", "daa", "cpl", "scf", "ccf"};
    static const char *const block[4][4] = {
        {"ldi", "cpi", "ini", "outi"}, {"ldd", "cpd", "ind", "outd"}, {"ldir", "cpir", "inir", "otir"}, {"lddr", "cpdr", "indr", "otdr"}};
    static const char *const im[8] = {"0", "0", "1", "2", "0", "0", "1", "2"};

    int next = 0;
    bool unknown = false;
    auto take = [&]() {
        const int v = byte(static_cast<std::uint16_t>(at + next++));
        unknown |= v < 0;
        return v < 0 ? 0 : v;
    };
    auto hex8 = [](int v) {
        char s[8];
        std::snprintf(s, sizeof s, "0x%02x", v & 0xff);
        return std::string(s);
    };
    auto hex16 = [](int v) {
        char s[8];
        std::snprintf(s, sizeof s, "0x%04x", v & 0xffff);
        return std::string(s);
    };
    auto word = [&]() {
        const int low = take();
        return hex16(take() << 8 | low);
    };
    auto relative = [&]() {
        const int d = static_cast<std::int8_t>(take());
        return hex16(at + next + d);
    };

    int op = take();
    std::string index; // "ix" or "iy" after DD or FD
    if (op == 0xdd || op == 0xfd) {
        index = op == 0xdd ? "ix" : "iy";
        op = take();
        if (op == 0xdd || op == 0xfd || op == 0xed)
            return {std::string(".db ") + (index == "ix" ? "0xdd" : "0xfd"), 1};
    }
    int displacement = 0;
    bool displaced = false; // (ix+d) read already, as in DD CB d op
    auto hl = [&]() { return index.empty() ? std::string("hl") : index; };
    // A register of the table r: with an index, (hl) becomes (ix+d), and h and l are the halves of ix.
    auto reg = [&](int i, bool halves = true) -> std::string {
        if (index.empty())
            return r8[i];
        if (i == 6) {
            if (!displaced) {
                displacement = static_cast<std::int8_t>(take());
                displaced = true;
            }
            char s[16];
            std::snprintf(s, sizeof s, "(%s%c0x%02x)", index.c_str(), displacement < 0 ? '-' : '+', std::abs(displacement));
            return s;
        }
        if (halves && (i == 4 || i == 5))
            return index + (i == 4 ? "h" : "l");
        return r8[i];
    };
    auto pair = [&](int p) { return p == 2 ? hl() : std::string(rp[p]); };
    auto pair2 = [&](int p) { return p == 2 ? hl() : std::string(rp2[p]); };

    std::string out;
    if (op == 0xcb) {
        if (!index.empty()) { // DD CB d op
            reg(6);
            op = take();
        } else {
            op = take();
        }
        const int x = op >> 6, y = op >> 3 & 7, z = op & 7;
        std::string target = reg(index.empty() ? z : 6, false);
        if (x == 0)
            out = std::string(rot[y]) + " " + target;
        else
            out = std::string(x == 1 ? "bit " : x == 2 ? "res " : "set ") + std::to_string(y) + "," + target;
        if (!index.empty() && z != 6 && x != 1) // undocumented: the result goes into a register as well
            out += std::string(",") + r8[z];
    } else if (op == 0xed) {
        op = take();
        const int x = op >> 6, y = op >> 3 & 7, z = op & 7, p = y >> 1, q = y & 1;
        if (x == 1) {
            switch (z) {
            case 0: out = y == 6 ? "in (c)" : std::string("in ") + r8[y] + ",(c)"; break;
            case 1: out = y == 6 ? "out (c),0" : std::string("out (c),") + r8[y]; break;
            case 2: out = std::string(q ? "adc hl," : "sbc hl,") + rp[p]; break;
            case 3: out = q ? std::string("ld ") + rp[p] + ",(" + word() + ")" : "ld (" + word() + ")," + rp[p]; break;
            case 4: out = "neg"; break;
            case 5: out = y == 1 ? "reti" : "retn"; break;
            case 6: out = std::string("im ") + im[y]; break;
            default: {
                static const char *const z7[8] = {"ld i,a", "ld r,a", "ld a,i", "ld a,r", "rrd", "rld", "nop", "nop"};
                out = z7[y];
            }
            }
        } else if (x == 2 && z < 4 && y >= 4) {
            out = block[y - 4][z];
        } else {
            out = ".db 0xed," + hex8(op);
        }
    } else {
        const int x = op >> 6, y = op >> 3 & 7, z = op & 7, p = y >> 1, q = y & 1;
        if (x == 0) {
            switch (z) {
            case 0: {
                static const char *const z0[4] = {"nop", "ex af,af'", "djnz ", "jr "};
                if (y < 3)
                    out = y == 2 ? std::string("djnz ") + relative() : z0[y];
                else
                    out = y == 3 ? "jr " + relative() : std::string("jr ") + cc[y - 4] + "," + relative();
                break;
            }
            case 1: out = q ? "add " + hl() + "," + pair(p) : "ld " + pair(p) + "," + word(); break;
            case 2: {
                switch (y) {
                case 0: out = "ld (bc),a"; break;
                case 1: out = "ld a,(bc)"; break;
                case 2: out = "ld (de),a"; break;
                case 3: out = "ld a,(de)"; break;
                case 4: out = "ld (" + word() + ")," + hl(); break;
                case 5: out = "ld " + hl() + ",(" + word() + ")"; break;
                case 6: out = "ld (" + word() + "),a"; break;
                default: out = "ld a,(" + word() + ")";
                }
                break;
            }
            case 3: out = std::string(q ? "dec " : "inc ") + pair(p); break;
            case 4: out = "inc " + reg(y); break;
            case 5: out = "dec " + reg(y); break;
            case 6: {
                const std::string r = reg(y);
                out = "ld " + r + "," + hex8(take());
                break;
            }
            default: out = misc[y];
            }
        } else if (x == 1) {
            if (op == 0x76)
                out = "halt";
            else // with (ix+d) the other register is a plain one
                out = "ld " + reg(y, z != 6) + "," + reg(z, y != 6);
        } else if (x == 2) {
            out = alu[y] + reg(z);
        } else {
            switch (z) {
            case 0: out = std::string("ret ") + cc[y]; break;
            case 1: {
                static const char *const q1[4] = {"ret", "exx", "jp (hl)", "ld sp,hl"};
                out = q ? q1[p] : "pop " + pair2(p);
                if (q && p >= 2)
                    out = p == 2 ? "jp (" + hl() + ")" : "ld sp," + hl();
                break;
            }
            case 2: out = std::string("jp ") + cc[y] + "," + word(); break;
            case 3: {
                switch (y) {
                case 0: out = "jp " + word(); break;
                case 2: out = "out (" + hex8(take()) + "),a"; break;
                case 3: out = "in a,(" + hex8(take()) + ")"; break;
                case 4: out = "ex (sp)," + hl(); break;
                case 5: out = "ex de,hl"; break;
                case 6: out = "di"; break;
                default: out = "ei";
                }
                break;
            }
            case 4: out = std::string("call ") + cc[y] + "," + word(); break;
            case 5: out = q ? "call " + word() : "push " + pair2(p); break;
            case 6: out = alu[y] + hex8(take()); break;
            default: out = "rst " + hex8(y * 8);
            }
        }
    }
    // A prefix without use: the CPU takes it alone, as an instruction that does nothing.
    if (!index.empty() && out.find(index) == std::string::npos)
        return {unknown && next == 1 ? "" : std::string(".db ") + (index == "ix" ? "0xdd" : "0xfd"), 1};
    return {unknown ? "" : out, next};
}

} // namespace theseus
