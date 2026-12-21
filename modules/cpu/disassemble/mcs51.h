// Instructions of the 8051 family in text, as sdas8051 takes them. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus {

// `byte` gives a byte of code, or -1 where it is not known.
template <class Byte> Instruction mcs51_text(Byte byte, std::uint16_t at) {
    // Operands: d direct, i #immediate, b bit, r relative, A 16-bit address, j 11-bit address, w #16-bit value.
    // A direct source comes before its destination in the code of "mov d,d" ("D" marks it).
    static const char *const low[16][8] = {
        {"nop", "ajmp j", "ljmp A", "rr a", "inc a", "inc d", "inc @r0", "inc @r1"},
        {"jbc b,r", "acall j", "lcall A", "rrc a", "dec a", "dec d", "dec @r0", "dec @r1"},
        {"jb b,r", "ajmp j", "ret", "rl a", "add a,i", "add a,d", "add a,@r0", "add a,@r1"},
        {"jnb b,r", "acall j", "reti", "rlc a", "addc a,i", "addc a,d", "addc a,@r0", "addc a,@r1"},
        {"jc r", "ajmp j", "orl d,a", "orl d,i", "orl a,i", "orl a,d", "orl a,@r0", "orl a,@r1"},
        {"jnc r", "acall j", "anl d,a", "anl d,i", "anl a,i", "anl a,d", "anl a,@r0", "anl a,@r1"},
        {"jz r", "ajmp j", "xrl d,a", "xrl d,i", "xrl a,i", "xrl a,d", "xrl a,@r0", "xrl a,@r1"},
        {"jnz r", "acall j", "orl c,b", "jmp @a+dptr", "mov a,i", "mov d,i", "mov @r0,i", "mov @r1,i"},
        {"sjmp r", "ajmp j", "anl c,b", "movc a,@a+pc", "div ab", "mov D", "mov d,@r0", "mov d,@r1"},
        {"mov dptr,w", "acall j", "mov b,c", "movc a,@a+dptr", "subb a,i", "subb a,d", "subb a,@r0", "subb a,@r1"},
        {"orl c,/b", "ajmp j", "mov c,b", "inc dptr", "mul ab", ".db 0xa5", "mov @r0,d", "mov @r1,d"},
        {"anl c,/b", "acall j", "cpl b", "cpl c", "cjne a,i,r", "cjne a,d,r", "cjne @r0,i,r", "cjne @r1,i,r"},
        {"push d", "ajmp j", "clr b", "clr c", "swap a", "xch a,d", "xch a,@r0", "xch a,@r1"},
        {"pop d", "acall j", "setb b", "setb c", "da a", "djnz d,r", "xchd a,@r0", "xchd a,@r1"},
        {"movx a,@dptr", "ajmp j", "movx a,@r0", "movx a,@r1", "clr a", "mov a,d", "mov a,@r0", "mov a,@r1"},
        {"movx @dptr,a", "acall j", "movx @r0,a", "movx @r1,a", "cpl a", "mov d,a", "mov @r0,a", "mov @r1,a"},
    };
    static const char *const high[16] = {"inc R",     "dec R",     "add a,R",  "addc a,R", "orl a,R", "anl a,R",
                                         "xrl a,R",   "mov R,i",   "mov d,R",  "subb a,R", "mov R,d", "cjne R,i,r",
                                         "xch a,R",   "djnz R,r",  "mov a,R",  "mov R,a"};
    const int op = byte(at);
    if (op < 0)
        return {};
    const char *form = (op & 15) < 8 ? low[op >> 4][op & 7] : high[op >> 4];
    std::string out;
    int next = 1;
    char s[16];
    bool unknown = false;
    auto take = [&]() {
        const int v = byte(static_cast<std::uint16_t>(at + next++));
        unknown |= v < 0;
        return v < 0 ? 0 : v;
    };
    for (const char *c = form; *c; c++) {
        const bool word = c > form && (c[-1] == ' ' || c[-1] == ',' || c[-1] == '/') && (c[1] == '\0' || c[1] == ',');
        if (!word) {
            out += *c;
            continue;
        }
        switch (*c) {
        case 'd': std::snprintf(s, sizeof s, "0x%02x", take()); break;
        case 'i': std::snprintf(s, sizeof s, "#0x%02x", take()); break;
        case 'b': std::snprintf(s, sizeof s, "0x%02x", take()); break;
        case 'r': {
            const int r = static_cast<std::int8_t>(take());
            std::snprintf(s, sizeof s, "0x%04x", (at + next + r) & 0xffff); // the relative byte comes last
            break;
        }
        case 'A': {
            const int h = take();
            std::snprintf(s, sizeof s, "0x%04x", h << 8 | take());
            break;
        }
        case 'w': {
            const int h = take();
            std::snprintf(s, sizeof s, "#0x%04x", h << 8 | take());
            break;
        }
        case 'j': std::snprintf(s, sizeof s, "0x%04x", ((at + 2) & 0xf800) | (op >> 5) << 8 | take()); break;
        case 'D': {
            const int from = take();
            std::snprintf(s, sizeof s, "0x%02x,0x%02x", take(), from);
            break;
        }
        case 'R': std::snprintf(s, sizeof s, "r%d", op & 7); break;
        default: s[0] = *c, s[1] = 0;
        }
        out += s;
    }
    return {unknown ? "" : out, next};
}

} // namespace theseus
