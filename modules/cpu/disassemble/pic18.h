// Instructions of the PIC18 in text, as gpasm takes them. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus {

// Whether the instruction with this first word has a second one: MOVFF, LFSR, CALL, GOTO and, from the extended
// set, MOVSF and MOVSS.
inline bool pic18_two_words(unsigned w) {
    return (w & 0xf000) == 0xc000 || (w & 0xffc0) == 0xee00 || (w & 0xfe00) == 0xec00 || (w & 0xff00) == 0xef00 ||
           (w & 0xff00) == 0xeb00;
}

// `word` gives the word of code at a byte address, or -1 where it is not known. Addresses and the length are in
// bytes. `extended`: the configuration has XINST set, so the extended instructions exist.
template <class Word> Instruction pic18_text(Word word, std::uint32_t at, bool extended) {
    const long first = word(at);
    if (first < 0)
        return {};
    const auto w = static_cast<unsigned>(first);
    const bool two = pic18_two_words(w);
    const long second = two ? word(at + 2) : 0;
    if (second < 0)
        return {};
    const auto w2 = static_cast<unsigned>(second);
    const unsigned f = w & 0xff, k = w & 0xff;
    char s[48];
    auto put = [&](const char *t, auto... v) { std::snprintf(s, sizeof s, t, v...); };
    auto bank = [&] { return w & 0x100 ? ", BANKED" : ""; };
    auto file = [&](const char *name) { put("%s 0x%02x, %c%s", name, f, w & 0x200 ? 'f' : 'w', bank()); };
    auto only = [&](const char *name) { put("%s 0x%02x%s", name, f, bank()); };
    auto relative = [&](int words) { return static_cast<unsigned>(static_cast<int>(at) + 2 + 2 * words) & 0x1fffff; };
    const int length = two ? 4 : 2;
    switch (w >> 12) {
    case 0x0:
        if (w < 0x100) {
            switch (w) {
            case 0x00: return {"nop", 2};
            case 0x03: return {"sleep", 2};
            case 0x04: return {"clrwdt", 2};
            case 0x05: return {"push", 2};
            case 0x06: return {"pop", 2};
            case 0x07: return {"daw", 2};
            case 0x08: return {"tblrd*", 2};
            case 0x09: return {"tblrd*+", 2};
            case 0x0a: return {"tblrd*-", 2};
            case 0x0b: return {"tblrd+*", 2};
            case 0x0c: return {"tblwt*", 2};
            case 0x0d: return {"tblwt*+", 2};
            case 0x0e: return {"tblwt*-", 2};
            case 0x0f: return {"tblwt+*", 2};
            case 0x10: return {"retfie", 2};
            case 0x11: return {"retfie FAST", 2};
            case 0x12: return {"return", 2};
            case 0x13: return {"return FAST", 2};
            case 0x14:
                if (extended)
                    return {"callw", 2};
                break;
            case 0xff: return {"reset", 2};
            }
            put("dw 0x%04x", w);
        } else if ((w & 0xfff0) == 0x0100) {
            put("movlb 0x%x", w & 15);
        } else if (w < 0x0200) {
            put("dw 0x%04x", w);
        } else if (w < 0x0400) {
            only("mulwf");
        } else if (w < 0x0800) {
            file("decf");
        } else {
            static const char *const literal[8] = {"sublw", "iorlw", "xorlw", "andlw", "retlw", "mullw", "movlw", "addlw"};
            put("%s 0x%02x", literal[w >> 8 & 7], k);
        }
        break;
    case 0x1: case 0x2: case 0x3: case 0x4: case 0x5: {
        static const char *const names[5][4] = {{"iorwf", "andwf", "xorwf", "comf"},
                                                {"addwfc", "addwf", "incf", "decfsz"},
                                                {"rrcf", "rlcf", "swapf", "incfsz"},
                                                {"rrncf", "rlncf", "infsnz", "dcfsnz"},
                                                {"movf", "subfwb", "subwfb", "subwf"}};
        file(names[(w >> 12) - 1][w >> 10 & 3]);
        break;
    }
    case 0x6: {
        static const char *const names[8] = {"cpfslt", "cpfseq", "cpfsgt", "tstfsz", "setf", "clrf", "negf", "movwf"};
        only(names[w >> 9 & 7]);
        break;
    }
    case 0x7: case 0x8: case 0x9: case 0xa: case 0xb: {
        static const char *const bits[5] = {"btg", "bsf", "bcf", "btfss", "btfsc"};
        put("%s 0x%02x, %u%s", bits[(w >> 12) - 7], f, w >> 9 & 7, bank());
        break;
    }
    case 0xc:
        put("movff 0x%03x, 0x%03x", w & 0xfff, w2 & 0xfff);
        break;
    case 0xd: {
        const int n = static_cast<int>(w & 0x7ff) - (w & 0x400 ? 0x800 : 0);
        put("%s 0x%05x", w & 0x800 ? "rcall" : "bra", relative(n));
        break;
    }
    case 0xe: {
        const unsigned op = w >> 8 & 15;
        if (op < 8) {
            static const char *const branch[8] = {"bz", "bnz", "bc", "bnc", "bov", "bnov", "bn", "bnn"};
            put("%s 0x%05x", branch[op], relative(static_cast<int>(static_cast<std::int8_t>(k))));
        } else if (op == 0xc || op == 0xd) {
            put("call 0x%05x%s", ((w2 & 0xfff) << 8 | k) << 1, w & 0x100 ? ", FAST" : "");
        } else if (op == 0xe && (w & 0xc0) == 0) {
            put("lfsr %u, 0x%03x", w >> 4 & 3, (w & 15) << 8 | (w2 & 0xff));
        } else if (op == 0xf) {
            put("goto 0x%05x", ((w2 & 0xfff) << 8 | k) << 1);
        } else if (extended && (op == 8 || op == 9)) {
            if ((w & 0xc0) == 0xc0)
                put("%s 0x%02x", op == 8 ? "addulnk" : "subulnk", w & 0x3f);
            else
                put("%s %u, 0x%02x", op == 8 ? "addfsr" : "subfsr", w >> 6 & 3, w & 0x3f);
        } else if (extended && op == 0xa) {
            put("pushl 0x%02x", k);
        } else if (extended && op == 0xb) {
            if (w & 0x80)
                put("movss [0x%02x], [0x%02x]", w & 0x7f, w2 & 0x7f);
            else
                put("movsf [0x%02x], 0x%03x", w & 0x7f, w2 & 0xfff);
        } else {
            put("dw 0x%04x", w);
        }
        break;
    }
    default: // a second word: a NOP when it runs
        put("%s", "nop");
    }
    return {s, length};
}

} // namespace theseus
