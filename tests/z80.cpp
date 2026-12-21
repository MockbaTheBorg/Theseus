// Clocks of Z80 instructions on the pins, against the Zilog Z80 CPU User Manual (UM0080).
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <cstdio>
#include <sstream>

#include "z80_rig.h"

using namespace theseus;

namespace {

struct Case {
    const char *code; // in hexadecimal
    int clocks;
    const char *text;
};

// After the setup F is FF from the reset, so Z and C are set; B is 0, C is 2.
const Case kCases[] = {
    {"00", 4, "NOP"},
    {"01 34 12", 10, "LD BC,nn"},
    {"02", 7, "LD (BC),A"},
    {"03", 6, "INC BC"},
    {"04", 4, "INC B"},
    {"06 05", 7, "LD B,n"},
    {"07", 4, "RLCA"},
    {"08", 4, "EX AF,AF'"},
    {"09", 11, "ADD HL,BC"},
    {"0A", 7, "LD A,(BC)"},
    {"10 00", 13, "DJNZ, taken"},
    {"18 00", 12, "JR"},
    {"20 00", 7, "JR NZ, not taken"},
    {"28 00", 12, "JR Z, taken"},
    {"22 00 80", 16, "LD (nn),HL"},
    {"2A 00 80", 16, "LD HL,(nn)"},
    {"32 00 80", 13, "LD (nn),A"},
    {"3A 00 80", 13, "LD A,(nn)"},
    {"34", 11, "INC (HL)"},
    {"36 00", 10, "LD (HL),n"},
    {"27", 4, "DAA"},
    {"7E", 7, "LD A,(HL)"},
    {"77", 7, "LD (HL),A"},
    {"86", 7, "ADD A,(HL)"},
    {"C0", 5, "RET NZ, not taken"},
    {"C8", 11, "RET Z, taken"},
    {"C1", 10, "POP BC"},
    {"C2 00 00", 10, "JP NZ"},
    {"C3 00 00", 10, "JP"},
    {"C4 00 00", 10, "CALL NZ, not taken"},
    {"CC 00 00", 17, "CALL Z, taken"},
    {"C5", 11, "PUSH BC"},
    {"C6 00", 7, "ADD A,n"},
    {"C7", 11, "RST 0"},
    {"C9", 10, "RET"},
    {"CD 00 00", 17, "CALL"},
    {"D3 00", 11, "OUT (n),A"},
    {"DB 00", 11, "IN A,(n)"},
    {"D9", 4, "EXX"},
    {"E3", 19, "EX (SP),HL"},
    {"E9", 4, "JP (HL)"},
    {"EB", 4, "EX DE,HL"},
    {"F3", 4, "DI"},
    {"F9", 6, "LD SP,HL"},
    {"FB", 4, "EI"},
    {"CB 00", 8, "RLC B"},
    {"CB 06", 15, "RLC (HL)"},
    {"CB 46", 12, "BIT 0,(HL)"},
    {"CB C6", 15, "SET 0,(HL)"},
    {"ED 40", 12, "IN B,(C)"},
    {"ED 41", 12, "OUT (C),B"},
    {"ED 42", 15, "SBC HL,BC"},
    {"ED 43 00 80", 20, "LD (nn),BC"},
    {"ED 4B 00 80", 20, "LD BC,(nn)"},
    {"ED 44", 8, "NEG"},
    {"ED 45", 14, "RETN"},
    {"ED 46", 8, "IM 0"},
    {"ED 47", 9, "LD I,A"},
    {"ED 57", 9, "LD A,I"},
    {"ED 67", 18, "RRD"},
    {"ED A0", 16, "LDI"},
    {"ED B0", 21, "LDIR, repeating"},
    {"ED A1", 16, "CPI"},
    {"ED A2", 16, "INI"},
    {"ED B2", 21, "INIR, repeating"},
    {"ED A3", 16, "OUTI"},
    {"ED 00", 8, "ED 00, no operation"},
    {"DD 21 00 00", 14, "LD IX,nn"},
    {"DD 22 00 80", 20, "LD (nn),IX"},
    {"DD 23", 10, "INC IX"},
    {"DD 09", 15, "ADD IX,BC"},
    {"DD 34 00", 23, "INC (IX+d)"},
    {"DD 36 00 00", 19, "LD (IX+d),n"},
    {"DD 7E 00", 19, "LD A,(IX+d)"},
    {"DD 77 00", 19, "LD (IX+d),A"},
    {"DD 86 00", 19, "ADD A,(IX+d)"},
    {"DD E1", 14, "POP IX"},
    {"DD E3", 23, "EX (SP),IX"},
    {"DD E5", 15, "PUSH IX"},
    {"DD E9", 8, "JP (IX)"},
    {"DD F9", 10, "LD SP,IX"},
    {"DD 44", 8, "LD B,IXH"},
    {"DD 00", 8, "DD before NOP"},
    {"DD CB 00 06", 23, "RLC (IX+d)"},
    {"DD CB 00 46", 20, "BIT 0,(IX+d)"},
    {"FD CB 00 C6", 23, "SET 0,(IY+d)"},
};

// LD HL,8000h; LD SP,9000h; LD BC,2; LD IX,8000h; LD IY,8000h
const char *const kSetup = "21 00 80 31 00 90 01 02 00 DD 21 00 80 FD 21 00 80";

std::vector<std::uint8_t> bytes(const std::string &hex) {
    std::istringstream s(hex);
    std::vector<std::uint8_t> v;
    unsigned b;
    while (s >> std::hex >> b)
        v.push_back(static_cast<std::uint8_t>(b));
    return v;
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    int failures = 0;
    for (const Case &c : kCases) {
        Z80Rig rig(argv[1], [](std::uint8_t p) { return p; });
        std::vector<std::uint8_t> code = bytes(kSetup);
        const std::vector<std::uint8_t> tested = bytes(c.code);
        code.insert(code.end(), tested.begin(), tested.end());
        std::copy(code.begin(), code.end(), rig.memory->mem);
        rig.reset();
        // An instruction counts when its opcode is read, so the time from one count to the next is its length.
        Time at[8] = {};
        for (Time &t : at) {
            if (!rig.step()) {
                std::printf("%s: the CPU stopped\n", c.text);
                return 1;
            }
            t = rig.sim.now();
        }
        const auto clocks = static_cast<int>((at[6] - at[5] + 62'500) / 125'000); // a clock of 8 MHz
        if (clocks != c.clocks) {
            std::printf("%-22s %-12s takes %d clocks, not %d\n", c.text, c.code, clocks, c.clocks);
            failures++;
        }
        if (!rig.sim.warnings().empty()) {
            std::printf("%s: %s\n", c.text, rig.sim.warnings()[0].message.c_str());
            failures++;
        }
    }
    std::printf("%s\n", failures ? "FAILED" : "z80 ok");
    return failures != 0;
}
