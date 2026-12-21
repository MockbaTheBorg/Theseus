// Instructions of the MSP430 in text, much as msp430-elf-objdump writes them but with spaces. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus {

// `word` gives the word at an even byte address, or -1 where it is not known. Lengths are in bytes. Instructions
// that the assembler writes in a shorter form (MOV @SP+,PC is RET) are shown in that form.
template <class Word> Instruction msp430_text(Word word, std::uint32_t at) {
    const long first = word(at);
    if (first < 0)
        return {};
    const auto w = static_cast<unsigned>(first);
    int length = 2;
    bool unknown = false;
    // The extension words follow in the order source, destination.
    auto next = [&]() -> unsigned {
        const long v = word((at + static_cast<std::uint32_t>(length)) & 0xffff);
        length += 2;
        if (v < 0)
            unknown = true;
        return static_cast<unsigned>(v < 0 ? 0 : v);
    };
    auto reg = [](unsigned r) -> std::string {
        static const char *const names[4] = {"pc", "sp", "sr", "r3"};
        return r < 4 ? names[r] : "r" + std::to_string(r);
    };
    auto hex = [](unsigned v) {
        char b[8];
        std::snprintf(b, sizeof b, "0x%04x", v & 0xffff);
        return std::string(b);
    };
    // A source operand. `constant` is set for the values of the constant generators and for immediates.
    auto source = [&](unsigned as, unsigned r, bool byte, long &constant) -> std::string {
        constant = -1;
        if (r == 3 || (r == 2 && as >= 2)) {
            static const int cg3[4] = {0, 1, 2, -1}, cg2[4] = {0, 0, 4, 8};
            const int v = r == 3 ? cg3[as] : cg2[as];
            constant = v & (byte ? 0xff : 0xffff);
            return "#" + std::to_string(v);
        }
        switch (as) {
        case 0: return reg(r);
        case 1: {
            const unsigned x = next();
            if (r == 0)
                return hex((at + static_cast<std::uint32_t>(length) - 2 + x) & 0xffff);
            if (r == 2)
                return "&" + hex(x);
            return std::to_string(static_cast<std::int16_t>(x)) + "(" + reg(r) + ")";
        }
        case 2: return "@" + reg(r);
        default:
            if (r == 0) {
                const unsigned v = next();
                constant = v & (byte ? 0xff : 0xffff);
                return "#" + std::to_string(static_cast<std::int16_t>(v));
            }
            return "@" + reg(r) + "+";
        }
    };
    auto destination = [&](unsigned ad, unsigned r) -> std::string {
        if (!ad)
            return reg(r);
        const unsigned x = next();
        if (r == 0)
            return hex((at + static_cast<std::uint32_t>(length) - 2 + x) & 0xffff);
        if (r == 2)
            return "&" + hex(x);
        return std::to_string(static_cast<std::int16_t>(x)) + "(" + reg(r) + ")";
    };
    std::string text;
    if ((w & 0xfc00) == 0x1000) {
        static const char *const names[8] = {"rrc", "swpb", "rra", "sxt", "push", "call", "reti", nullptr};
        const unsigned op = w >> 7 & 7, as = w >> 4 & 3, r = w & 15;
        const bool byte = w & 0x40;
        if (!names[op] || (op == 6 && (w & 0x7f)) || (byte && (op == 1 || op == 3 || op == 5))) {
            text = ".word " + hex(w);
        } else if (op == 6) {
            text = "reti";
        } else {
            long c;
            const std::string s = source(as, r, byte, c);
            text = std::string(names[op]) + (byte ? ".b\t" : "\t") + s;
        }
    } else if ((w & 0xe000) == 0x2000) {
        static const char *const names[8] = {"jnz", "jz", "jnc", "jc", "jn", "jge", "jl", "jmp"};
        int offset = static_cast<int>(w & 0x3ff);
        if (offset & 0x200)
            offset -= 0x400;
        text = std::string(names[w >> 10 & 7]) + "\t" + hex((at + 2 + static_cast<unsigned>(2 * offset)) & 0xffff);
    } else if (w >= 0x4000) {
        static const char *const names[12] = {"mov", "add", "addc", "subc", "sub", "cmp", "dadd", "bit", "bic", "bis", "xor", "and"};
        const unsigned op = (w >> 12) - 4, src = w >> 8 & 15, ad = w >> 7 & 1, as = w >> 4 & 3, dst = w & 15;
        const bool byte = w & 0x40;
        long c;
        const std::string s = source(as, src, byte, c), d = destination(ad, dst);
        const std::string b = byte ? ".b" : "";
        const bool to_sr = !ad && dst == 2 && !byte;
        // The emulated instructions.
        if (op == 0 && as == 3 && src == 1 && !ad && dst == 0 && !byte) text = "ret";
        else if (op == 0 && as == 3 && src == 1) text = "pop" + b + "\t" + d;
        else if (op == 0 && !ad && dst == 0 && !byte) text = "br\t" + s;
        else if (op == 0 && c == 0 && src == 3 && !ad && dst == 3) text = "nop";
        else if (op == 0 && c == 0 && src == 3) text = "clr" + b + "\t" + d;
        else if (op == 1 && src == 3 && as == 1) text = "inc" + b + "\t" + d;
        else if (op == 1 && src == 3 && as == 2) text = "incd" + b + "\t" + d;
        else if (op == 4 && src == 3 && as == 1) text = "dec" + b + "\t" + d;
        else if (op == 4 && src == 3 && as == 2) text = "decd" + b + "\t" + d;
        else if (op == 2 && src == 3 && as == 0) text = "adc" + b + "\t" + d;
        else if (op == 3 && src == 3 && as == 0) text = "sbc" + b + "\t" + d;
        else if (op == 6 && src == 3 && as == 0) text = "dadc" + b + "\t" + d;
        else if (op == 5 && src == 3 && as == 0) text = "tst" + b + "\t" + d;
        else if (op == 10 && src == 3 && as == 3) text = "inv" + b + "\t" + d;
        else if (op == 1 && as == 0 && !ad && src == dst) text = "rla" + b + "\t" + d;
        else if (op == 2 && as == 0 && !ad && src == dst) text = "rlc" + b + "\t" + d;
        else if (to_sr && op == 9 && c == 8 && src == 2) text = "eint";
        else if (to_sr && op == 8 && c == 8 && src == 2) text = "dint";
        else if (to_sr && op == 9 && c == 1) text = "setc";
        else if (to_sr && op == 8 && c == 1) text = "clrc";
        else if (to_sr && op == 9 && c == 2) text = "setz";
        else if (to_sr && op == 8 && c == 2) text = "clrz";
        else if (to_sr && op == 9 && c == 4) text = "setn";
        else if (to_sr && op == 8 && c == 4) text = "clrn";
        else text = std::string(names[op]) + b + "\t" + s + ",\t" + d;
    } else {
        text = ".word " + hex(w);
    }
    if (unknown)
        return {};
    // Spaces in place of the tabs of objdump, as the other disassemblers write.
    std::string out;
    for (std::size_t i = 0; i < text.size(); i++)
        if (text[i] == '\t')
            out += " ";
        else
            out += text[i];
    return {out, length};
}

} // namespace theseus
