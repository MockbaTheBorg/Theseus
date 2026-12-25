// The text of an 8080 or 8085 instruction, in Intel's mnemonics. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Numbers are hexadecimal with an h, and a 0 in front when they begin with a letter, as Intel's assemblers want
// them. The 8085's RIM and SIM are named; the 8080's copies of NOP, JMP, CALL and RET are given as bytes, and so
// are the ten instructions that Intel left out of the 8085 manual.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "theseus/module.h"

namespace theseus::i8080 {

inline constexpr const char *kRegs[] = {"b", "c", "d", "e", "h", "l", "m", "a"};
inline constexpr const char *kPairs[] = {"b", "d", "h", "sp"};
inline constexpr const char *kConditions[] = {"nz", "z", "nc", "c", "po", "pe", "p", "m"};
inline constexpr const char *kAlu[] = {"add", "adc", "sub", "sbb", "ana", "xra", "ora", "cmp"};
inline constexpr const char *kAluImmediate[] = {"adi", "aci", "sui", "sbi", "ani", "xri", "ori", "cpi"};

// Bytes of an instruction, by its opcode.
inline int length(int op) {
    if ((op & 0xc7) == 0x06 || (op & 0xc7) == 0xc6 || op == 0xd3 || op == 0xdb)
        return 2;
    if ((op & 0xcf) == 0x01 || (op & 0xe7) == 0x22 || (op & 0xc7) == 0xc2 || (op & 0xc7) == 0xc4 || op == 0xc3 ||
        op == 0xcd)
        return 3;
    return 1;
}

template <class Byte> Instruction text(Byte byte, std::uint16_t at, bool i8085) {
    const int op = byte(at);
    if (op < 0)
        return {};
    const int n = length(op);
    int b[3] = {op, 0, 0};
    for (int i = 1; i < n; i++)
        if ((b[i] = byte(static_cast<std::uint16_t>(at + i))) < 0)
            return {"", n};
    auto hex = [](unsigned v, int digits) {
        char s[8];
        std::snprintf(s, sizeof s, "%0*xh", digits, v);
        return (s[0] > '9' ? "0" : "") + std::string(s);
    };
    const std::string n8 = hex(static_cast<unsigned>(b[1]), 2), n16 = hex(static_cast<unsigned>(b[1] | b[2] << 8), 4);
    const int x = op >> 6, y = op >> 3 & 7, z = op & 7;
    std::string s;
    if (x == 1)
        s = op == 0x76 ? "hlt" : std::string("mov ") + kRegs[y] + "," + kRegs[z];
    else if (x == 2)
        s = std::string(kAlu[y]) + " " + kRegs[z];
    else if (x == 0) {
        switch (z) {
        case 0: s = y == 0 ? "nop" : i8085 && y == 4 ? "rim" : i8085 && y == 6 ? "sim" : ""; break;
        case 1: s = y & 1 ? std::string("dad ") + kPairs[y >> 1] : std::string("lxi ") + kPairs[y >> 1] + "," + n16; break;
        case 2: {
            static const char *const names[] = {"stax b", "ldax b", "stax d", "ldax d", "shld ", "lhld ", "sta ", "lda "};
            s = std::string(names[y]) + (y >= 4 ? n16 : "");
            break;
        }
        case 3: s = std::string(y & 1 ? "dcx " : "inx ") + kPairs[y >> 1]; break;
        case 4: s = std::string("inr ") + kRegs[y]; break;
        case 5: s = std::string("dcr ") + kRegs[y]; break;
        case 6: s = std::string("mvi ") + kRegs[y] + "," + n8; break;
        default: {
            static const char *const names[] = {"rlc", "rrc", "ral", "rar", "daa", "cma", "stc", "cmc"};
            s = names[y];
        }
        }
    } else {
        switch (z) {
        case 0: s = std::string("r") + kConditions[y]; break;
        case 1: {
            static const char *const names[] = {"pop b", "ret", "pop d", "", "pop h", "pchl", "pop psw", "sphl"};
            s = names[y];
            break;
        }
        case 2: s = std::string("j") + kConditions[y] + " " + n16; break;
        case 3: {
            static const char *const names[] = {"jmp ", "", "out ", "in ", "xthl", "xchg", "di", "ei"};
            s = names[y];
            if (y == 0)
                s += n16;
            else if (y == 2 || y == 3)
                s += n8;
            break;
        }
        case 4: s = std::string("c") + kConditions[y] + " " + n16; break;
        case 5: s = y & 1 ? (y == 1 ? "call " + n16 : "") : std::string("push ") + (y == 6 ? "psw" : kPairs[y >> 1]); break;
        case 6: s = std::string(kAluImmediate[y]) + " " + n8; break;
        default: s = "rst " + std::to_string(y); break;
        }
    }
    if (!s.empty())
        return {s, n};
    // The copies and the unnamed 8085 instructions, as their bytes.
    int m = 1;
    if (i8085 ? op == 0xdd || op == 0xfd : op == 0xcb || (op & 0xcf) == 0xcd)
        m = 3;
    else if (i8085 && (op == 0x28 || op == 0x38))
        m = 2;
    s = "db " + hex(static_cast<unsigned>(op), 2);
    for (int i = 1; i < m; i++) {
        const int v = byte(static_cast<std::uint16_t>(at + i));
        if (v < 0)
            return {"", m};
        s += "," + hex(static_cast<unsigned>(v), 2);
    }
    return {s, m};
}

} // namespace theseus::i8080
