// The Z80 that reads its memory without the pins, against the same circuit with all reads on the pins.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The program lies in RAM that both modes share and does what may leave a wrong byte behind: it switches between
// two banks below 8000h, once by an I/O write and once by a write to an address without memory, reads and calls
// into the bank, changes its own code, uses the stack and copies with LDIR.
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "circuit.h"

using namespace theseus;

namespace {

int failures = 0;

std::string circuit(const std::string &latch, const std::string &frequency) {
    return R"({"components": {
        "V": {"module": "vcc"}, "G": {"module": "gnd"}, "X": {"module": "clock", "params": {"frequency": )" + frequency + R"(}},
        "RESET": {"module": "button"}, "R": {"module": "resistor", "params": {"ohms": 2200}},
        "CPU": {"module": "z80", "params": {"grade": "10"}},
        "BANK0": {"module": "62256"}, "BANK1": {"module": "62256"}, "HIGH": {"module": "62256"},
        "FF": {"module": "74ls74"}, "OR1": {"module": "74ls32"}, "OR2": {"module": "74ls32"}, "OR3": {"module": "74ls32"},
        "INV": {"module": "74ls04"}},
      "nets": {
        "VCC": ["V.1", "R.1", "CPU.VCC", "CPU.WAIT", "CPU.INT", "CPU.NMI", "CPU.BUSRQ", "BANK0.VCC", "BANK1.VCC",
                "HIGH.VCC", "FF.VCC", "FF.1PRE", "OR1.VCC", "OR2.VCC", "OR3.VCC", "INV.VCC"],
        "GND": ["G.1", "RESET.2", "CPU.GND", "BANK0.GND", "BANK1.GND", "HIGH.GND", "FF.GND", "OR1.GND", "OR2.GND",
                "OR3.GND", "INV.GND"],
        "RESET_N": ["R.2", "RESET.1", "CPU.RESET", "FF.1CLR"],
        "CLK": ["X.OUT", "CPU.CLK"],
        "A[0..14]": ["CPU.A[0..14]", "BANK0.A[0..14]", "BANK1.A[0..14]", "HIGH.A[0..14]"],
        "D[0..7]": ["CPU.D[0..7]", "BANK0.D[0..7]", "BANK1.D[0..7]", "HIGH.D[0..7]"],
        "D0": ["FF.1D"], "A14": ["OR2.3B"],
        "A15": ["CPU.A15", "INV.1A", "OR1.1B"], "A15_N": ["INV.1Y", "OR1.4B"],
        "MREQ_N": ["CPU.MREQ", "OR1.1A", "OR1.4A"], "IORQ_N": ["CPU.IORQ", "OR3.1A"],
        "WR_N": ["CPU.WR", "BANK0.WE", "BANK1.WE", "HIGH.WE", "OR3.1B", "OR3.2B"],
        "RD_N": ["CPU.RD", "BANK0.OE", "BANK1.OE", "HIGH.OE"],
        "BANK": ["FF.1Q", "OR1.2B"], "BANK_N": ["FF.1QN", "OR1.3B"],
        "LOW_N": ["OR1.1Y", "OR1.2A", "OR1.3A"], "CS0_N": ["OR1.2Y", "BANK0.CS"], "CS1_N": ["OR1.3Y", "BANK1.CS"],
        "UPPER_N": ["OR1.4Y", "OR2.3A", "OR3.4A"], "HIGH_N": ["OR2.3Y", "HIGH.CS"],
        "A14_N": ["INV.2Y", "OR3.4B"], "TOP_N": ["OR3.4Y", "OR3.2A"],
        "OUT_N": ["OR3.1Y")" + (latch == "io" ? R"(, "FF.1CLK"], "TOPWR_N": ["OR3.2Y"])" : R"(], "TOPWR_N": ["OR3.2Y", "FF.1CLK"])") + "}}";
}

std::vector<std::uint8_t> bytes(const std::string &hex) {
    std::istringstream s(hex);
    std::vector<std::uint8_t> v;
    for (unsigned b; s >> std::hex >> b;)
        v.push_back(static_cast<std::uint8_t>(b));
    return v;
}

struct Run {
    Simulator sim{{}};
    CpuDebug *cpu = nullptr;
    std::uint64_t reads = 0; // of the bus

    Run(const Library &lib, const std::string &latch, const std::string &bus, const std::string &frequency) {
        Json j = Json::parse(circuit(latch, frequency));
        j["nets"]["A14"].push_back("INV.2A");
        load_circuit(j, "", lib, {{"CPU", {{"bus", bus}}}}, sim); // warns of the inputs of unused gates only
        sim.start();
        press(1);
        put("BANK0", 0x0000, "C3 00 80"); // JP 8000
        put("BANK1", 0x0000, "C3 00 80");
        put("BANK0", 0x0010, "03");
        put("BANK1", 0x0010, "05");
        put("BANK0", 0x0020, "1C C9"); // INC E; RET
        put("BANK1", 0x0020, "14 C9"); // INC D; RET
        put("HIGH", 0x0000, "31 00 90 01 00 00 11 00 00 " // LD SP,9000; LD BC,0; LD DE,0
                            "3A 10 00 80 47 "             // loop: LD A,(0010); ADD A,B; LD B,A
                            "CD 20 00 C5 E1 "             // CALL 0020; PUSH BC; POP HL
                            "22 00 88 ED 4B 00 88 "       // LD (8800),HL; LD BC,(8800)
                            "21 1E 80 34 3E 00 82 57 "    // LD HL,801E; INC (HL); LD A,n (n is at 801E); ADD A,D; LD D,A
                            "D5 C5 21 00 80 11 00 89 01 05 00 ED B0 C1 D1 " // copies five bytes to 8900
                            "79 EE 01 4F " +                 // LD A,C; XOR 1; LD C,A
                            std::string(latch == "io" ? "D3 00" : "32 00 C0") + " C3 09 80"); // the bank; JP loop
        sim.run_until(20 * kUs);
        press(0);
        cpu = sim.module(sim.find_module("CPU")).debug();
    }
    void press(std::uint8_t on) { sim.input(sim.find_module("RESET"), "press", {&on, 1}); }
    std::vector<MemoryView> memory(const char *ref) { return sim.module(sim.find_module(ref)).memories(); }
    void put(const char *ref, std::size_t at, const std::string &hex) {
        const std::vector<std::uint8_t> v = bytes(hex);
        std::copy(v.begin(), v.end(), memory(ref)[0].bytes.begin() + static_cast<std::ptrdiff_t>(at));
    }
};

void compare(const Library &lib, const std::string &latch, const std::string &frequency) {
    Run pins(lib, latch, "pins", frequency), direct(lib, latch, "direct", frequency);
    for (int k = 1; k <= 400; k++) {
        if (k == 199 || k == 201)
            for (Run *r : {&pins, &direct})
                r->press(k == 199);
        if (k == 200) // a chip that loses its power forgets, and what was known of it must not be used again
            for (Run *r : {&pins, &direct}) {
                const int bank = r->sim.find_module("BANK1");
                r->sim.set_power(bank, false);
                r->sim.set_power(bank, true);
                r->put("BANK1", 0x0000, "C3 00 80");
                r->put("BANK1", 0x0010, "09");
                r->put("BANK1", 0x0020, "14 C9");
            }
        const Time t = 20 * kUs + k * ns(97'531);
        pins.sim.run_until(t);
        direct.sim.run_until(t);
        const auto a = pins.cpu->registers(), b = direct.cpu->registers();
        bool same = pins.cpu->instructions() == direct.cpu->instructions();
        for (std::size_t i = 0; i < a.size(); i++)
            same &= a[i].value == b[i].value;
        for (const char *ref : {"BANK0", "HIGH"}) {
            const auto x = pins.memory(ref)[0].bytes, y = direct.memory(ref)[0].bytes;
            same &= std::equal(x.begin(), x.begin() + 0x1000, y.begin());
        }
        if (!same) {
            std::printf("bank by %s, %s Hz: different after %lld ns\n", latch.c_str(), frequency.c_str(),
                        static_cast<long long>(t / kNs));
            failures++;
            return;
        }
    }
    const auto n = pins.cpu->instructions();
    if (n < 10000 || direct.sim.events() * 20 > pins.sim.events() * 19) {
        std::printf("bank by %s: %llu instructions, %llu events, direct %llu\n", latch.c_str(),
                    static_cast<unsigned long long>(n), static_cast<unsigned long long>(pins.sim.events()),
                    static_cast<unsigned long long>(direct.sim.events()));
        failures++;
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    Library lib;
    lib.scan(argv[1]);
    for (const char *latch : {"io", "memory"})
        for (const char *frequency : {"4000000", "9800000"})
            compare(lib, latch, frequency);
    std::printf("%s\n", failures ? "FAILED" : "direct bus ok");
    return failures != 0;
}
