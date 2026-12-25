// Runs a CP/M program that tests the instructions of the 8080 on the core alone, without pins.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// usage: test_i8080_exercise PROGRAM.COM [8085]
//
// The program is loaded at 0100. BDOS calls 2 (character) and 9 (string) print; a jump to 0000 ends the run.
// The exit status is 1 when the output says that something failed.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../modules/cpu/i8080_core.h"

using namespace theseus::i8080;

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: test_i8080_exercise PROGRAM.COM [8085]\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<char> com((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (com.empty() || com.size() > 0xfe00) {
        std::fprintf(stderr, "%s: cannot read it\n", argv[1]);
        return 2;
    }
    std::vector<std::uint8_t> m(0x10000);
    std::copy(com.begin(), com.end(), m.begin() + 0x100);
    m[5] = 0xc9; // BDOS returns at once; its calls are done below
    m[6] = 0x00, m[7] = 0xf0; // top of the memory for programs that ask
    Core c(argc > 2 && std::string(argv[2]) == "8085" ? Model::i8085 : Model::i8080);
    c.begin();
    c.pc = 0x100;
    c.begin(false);
    std::string out;
    std::uint64_t states = 0;
    for (;;) {
        const Cycle &y = c.cycle;
        states += y.states;
        if (y.kind == Cycle::Fetch && y.first) {
            if (y.address == 0)
                break;
            if (y.address == 5) {
                if (c.c == 2) {
                    out += static_cast<char>(c.e);
                    std::putchar(c.e);
                } else if (c.c == 9) {
                    for (std::uint16_t a = c.de(); m[a] != '$'; a++) {
                        out += static_cast<char>(m[a]);
                        std::putchar(m[a]);
                    }
                }
                std::fflush(stdout);
            }
        }
        if (y.kind == Cycle::Halt) {
            std::printf("\nhalted at %04x\n", y.address);
            return 1;
        }
        std::uint8_t byte = 0xff;
        if (y.writes() && y.memory())
            m[y.address] = y.data;
        else if (y.reads() && y.memory())
            byte = m[y.address];
        c.next(byte);
    }
    std::printf("\n%llu instructions, %llu states\n", static_cast<unsigned long long>(c.count),
                static_cast<unsigned long long>(states));
    const bool failed = out.find("ERROR") != std::string::npos || out.find("FAIL") != std::string::npos ||
                        out.find("rror") != std::string::npos;
    return failed ? 1 : 0;
}
