// Instructions of the 8-bit AVR in text, as avr-objdump writes them. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus {

// Whether the instruction with this first word has a second one: LDS, STS, JMP and CALL.
inline bool avr_two_words(unsigned w) { return (w & 0xfc0f) == 0x9000 || (w & 0xfe0c) == 0x940c; }

// `word` gives a word of code at a word address, or -1 where it is not known. Addresses in the text are in bytes,
// as the GNU tools give them; the length is in bytes too.
template <class Word> Instruction avr_text(Word word, std::uint32_t at) {
    const long first = word(at);
    if (first < 0)
        return {};
    const auto w = static_cast<unsigned>(first);
    const long second = avr_two_words(w) ? word(at + 1) : 0;
    if (second < 0)
        return {};
    const auto k16 = static_cast<unsigned>(second);
    const unsigned d = w >> 4 & 31, r = (w >> 5 & 16) | (w & 15), k8 = (w >> 4 & 0xf0) | (w & 15);
    const unsigned high = 16 + (w >> 4 & 15), io = (w >> 5 & 0x30) | (w & 15), bit = w & 7;
    char s[48];
    auto put = [&](const char *f, auto... v) { std::snprintf(s, sizeof s, f, v...); };
    auto relative = [&](int words) { return static_cast<unsigned>(2 * (static_cast<int>(at) + 1 + words)) & 0x1ffff; };
    static const char *const two[] = {nullptr, "cpc", "sbc", "add", "cpse", "cp", "sub", "adc", "and", "eor", "or", "mov"};
    static const char *const immediate[] = {"cpi", "sbci", "subi", "ori", "andi"};
    static const char *const one[16] = {"com", "neg", "swap", "inc", nullptr, "asr", "lsr", "ror",
                                        nullptr, nullptr, "dec", nullptr, nullptr, nullptr, nullptr, nullptr};
    static const char *const flags = "cznvshti";
    static const char *const branches_set[8] = {"brcs", "breq", "brmi", "brvs", "brlt", "brhs", "brts", "brie"};
    static const char *const branches_clear[8] = {"brcc", "brne", "brpl", "brvc", "brge", "brhc", "brtc", "brid"};
    static const char *const loads[16] = {nullptr, "Z+", "-Z", nullptr, nullptr, nullptr, nullptr, nullptr,
                                          nullptr, "Y+", "-Y", nullptr, "X", "X+", "-X", nullptr};
    int length = 2;
    switch (w >> 12) {
    case 0:
        if (w == 0)
            return {"nop", 2};
        if ((w & 0xff00) == 0x0100)
            put("movw r%u, r%u", (w >> 4 & 15) * 2, (w & 15) * 2);
        else if ((w & 0xff00) == 0x0200)
            put("muls r%u, r%u", high, 16 + (w & 15));
        else if ((w & 0xff00) == 0x0300) {
            static const char *const m[4] = {"mulsu", "fmul", "fmuls", "fmulsu"};
            put("%s r%u, r%u", m[(w >> 6 & 2) | (w >> 3 & 1)], 16 + (w >> 4 & 7), 16 + (w & 7));
        } else if ((w & 0xfc00) == 0x0c00 && d == r)
            put("lsl r%u", d);
        else
            put("%s r%u, r%u", two[w >> 10 & 3], d, r);
        break;
    case 1: case 2:
        if ((w & 0xfc00) == 0x1c00 && d == r)
            put("rol r%u", d);
        else if ((w & 0xfc00) == 0x2000 && d == r)
            put("tst r%u", d);
        else if ((w & 0xfc00) == 0x2400 && d == r)
            put("clr r%u", d);
        else
            put("%s r%u, r%u", two[w >> 10 & 15], d, r);
        break;
    case 3: case 4: case 5: case 6: case 7:
        put("%s r%u, 0x%02X", immediate[(w >> 12) - 3], high, k8);
        break;
    case 8: case 10: {
        const unsigned q = (w >> 8 & 0x20) | (w >> 7 & 0x18) | (w & 7);
        const char reg = w & 8 ? 'Y' : 'Z';
        if (w & 0x200)
            q ? put("std %c+%u, r%u", reg, q, d) : put("st %c, r%u", reg, d);
        else
            q ? put("ldd r%u, %c+%u", d, reg, q) : put("ld r%u, %c", d, reg);
        break;
    }
    case 9:
        if ((w & 0xfc00) == 0x9000) { // loads and stores
            const bool store = w & 0x200;
            const unsigned how = w & 15;
            if (how == 0) {
                length = 4;
                store ? put("sts 0x%04X, r%u", k16, d) : put("lds r%u, 0x%04X", d, k16);
            } else if (how == 15) {
                put(store ? "push r%u" : "pop r%u", d);
            } else if (loads[how]) {
                store ? put("st %s, r%u", loads[how], d) : put("ld r%u, %s", d, loads[how]);
            } else if (!store && how >= 4 && how <= 7) {
                put("%s r%u, Z%s", how < 6 ? "lpm" : "elpm", d, how & 1 ? "+" : "");
            } else {
                put(".word 0x%04X", w);
            }
        } else if ((w & 0xfe00) == 0x9400 && one[w & 15]) {
            put("%s r%u", one[w & 15], d);
        } else if ((w & 0xff8f) == 0x9408) {
            put("se%c", flags[w >> 4 & 7]);
        } else if ((w & 0xff8f) == 0x9488) {
            put("cl%c", flags[w >> 4 & 7]);
        } else if ((w & 0xfe0c) == 0x940c) {
            length = 4;
            put("%s 0x%X", w & 2 ? "call" : "jmp", ((w >> 3 & 0x3e) << 16 | (w & 1) << 16 | k16) * 2);
        } else if ((w & 0xff00) == 0x9600 || (w & 0xff00) == 0x9700) {
            put("%s r%u, 0x%02X", w & 0x100 ? "sbiw" : "adiw", 24 + (w >> 3 & 6), (w >> 2 & 0x30) | (w & 15));
        } else if ((w & 0xfc00) == 0x9800) {
            static const char *const b[4] = {"cbi", "sbic", "sbi", "sbis"};
            put("%s 0x%02X, %u", b[w >> 8 & 3], w >> 3 & 31, bit);
        } else if ((w & 0xfc00) == 0x9c00) {
            put("mul r%u, r%u", d, r);
        } else {
            switch (w) {
            case 0x9508: return {"ret", 2};
            case 0x9518: return {"reti", 2};
            case 0x9588: return {"sleep", 2};
            case 0x9598: return {"break", 2};
            case 0x95a8: return {"wdr", 2};
            case 0x95c8: return {"lpm", 2};
            case 0x95d8: return {"elpm", 2};
            case 0x95e8: return {"spm", 2};
            case 0x95f8: return {"spm Z+", 2};
            case 0x9409: return {"ijmp", 2};
            case 0x9419: return {"eijmp", 2};
            case 0x9509: return {"icall", 2};
            case 0x9519: return {"eicall", 2};
            default: put(".word 0x%04X", w);
            }
        }
        break;
    case 11:
        w & 0x800 ? put("out 0x%02X, r%u", io, d) : put("in r%u, 0x%02X", d, io);
        break;
    case 12: case 13: {
        const int k = static_cast<int>(w << 20) >> 20;
        put("%s 0x%X", w & 0x1000 ? "rcall" : "rjmp", relative(k));
        break;
    }
    case 14:
        k8 == 0xff ? put("ser r%u", high) : put("ldi r%u, 0x%02X", high, k8);
        break;
    default:
        if (w & 0x800) {
            if (w & 8)
                put(".word 0x%04X", w);
            else {
                static const char *const b[4] = {"bld", "bst", "sbrc", "sbrs"};
                put("%s r%u, %u", b[w >> 9 & 3], d, bit);
            }
        } else {
            const int k = static_cast<int>(w << 22) >> 25;
            put("%s 0x%X", (w & 0x400 ? branches_clear : branches_set)[bit], relative(k));
        }
    }
    return {s, length};
}

} // namespace theseus
