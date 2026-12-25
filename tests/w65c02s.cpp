// The W65C02S on its pins: cycles of each addressing mode against Table 4-1 and the opcode matrix (Table 5-2) of
// the WDC datasheet, and what RESB, RDY, IRQB, NMIB, SOB, BE, WAI and STP do to the bus.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "circuit.h"

using namespace theseus;

namespace {

// 64K of RAM that answers at once, and keeps what each cycle showed at its end.
class Memory : public Module {
  public:
    enum { A = 0, D = 16, RWB = 24, PHI2, SYNC, VPB, MLB, COUNT };
    struct Bus {
        std::uint16_t address;
        std::uint8_t data;
        bool write, sync, vector, lock;
    };
    std::uint8_t mem[65536] = {};
    std::vector<Bus> cycles;

    void start() override {
        sensitive(A, 16, Edge::Both);
        sensitive(RWB);
        sensitive(PHI2);
    }
    void on_change() override {
        const bool read = bit(RWB);
        const auto a = static_cast<std::uint16_t>(bus(A, 16));
        if (changed(PHI2) && !bit(PHI2) && bus_known(A, 16)) {
            const auto d = static_cast<std::uint8_t>(read ? mem[a] : bus(D, 8));
            if (!read)
                mem[a] = d;
            cycles.push_back({a, d, !read, bit(SYNC), !bit(VPB), !bit(MLB)});
        }
        if (read && bus_known(A, 16)) {
            drive_bus(D, 8, mem[a], 0);
            driving_ = true;
        } else if (driving_) {
            fill_bus(D, 8, Level::Z, 0);
            driving_ = false;
        }
    }

  private:
    bool driving_ = false;
};

// RESB, IRQB, NMIB, RDY, SOB and BE: high through a pull-up, or low, from a list of changes.
class Lines : public Module {
  public:
    enum { RESB, IRQB, NMIB, RDY, SOB, BE, COUNT };
    struct Change {
        Time at;
        int line;
        bool high;
    };
    explicit Lines(std::vector<Change> c) : changes_(std::move(c)) {}
    void start() override {
        for (int i = 0; i < COUNT; i++)
            set(i, i != RESB);
        for (std::size_t i = 0; i < changes_.size(); i++)
            schedule(changes_[i].at, static_cast<std::uint32_t>(i));
    }
    void on_event(std::uint32_t i) override { set(changes_[i].line, changes_[i].high); }

  private:
    void set(int line, bool high) {
        drive(line, high ? Level::High : Level::Low, 0, high ? Strength::Weak : Strength::Strong);
    }
    std::vector<Change> changes_;
};

constexpr Time kClock = kUs; // 1 MHz; each cycle starts at a falling edge, half a clock in

struct Rig {
    Simulator sim{{}};
    Memory *memory = nullptr;
    CpuDebug *cpu = nullptr;
    Library lib;

    // The program at 0200, where RESET points; IRQ and BRK go to 0400, NMI to 0500. RESB rises after 3 clocks.
    Rig(const std::string &modules, const std::vector<std::uint8_t> &code, std::vector<Lines::Change> changes = {}) {
        lib.scan(modules);
        const ModuleInfo &info = lib.info("w65c02s");
        Params p;
        for (const ParamInfo &d : info.params)
            p.values[d.name] = d.value;
        const int cpu_id = sim.add_module("CPU", lib.create(info, p), static_cast<int>(info.pins.size()), info.buses);
        auto owned = std::make_unique<Memory>();
        memory = owned.get();
        const int ram = sim.add_module("RAM", std::move(owned), Memory::COUNT);
        changes.push_back({3 * kClock, Lines::RESB, true});
        const int lines = sim.add_module("LINES", std::make_unique<Lines>(changes), Lines::COUNT);
        Params clock;
        clock.values["frequency"] = "1000000";
        const int clk = sim.add_module("CLK", make_primitive("clock", clock), 1);
        auto wire = [&](const std::string &pin, int module, int other) {
            const int n = sim.add_net(pin);
            sim.connect(cpu_id, info.find_pin(pin), n);
            sim.connect(module, other, n);
        };
        for (int i = 0; i < 16; i++)
            wire("A" + std::to_string(i), ram, Memory::A + i);
        for (int i = 0; i < 8; i++)
            wire("D" + std::to_string(i), ram, Memory::D + i);
        wire("RWB", ram, Memory::RWB);
        wire("SYNC", ram, Memory::SYNC);
        wire("VPB", ram, Memory::VPB);
        wire("MLB", ram, Memory::MLB);
        const char *const names[] = {"RESB", "IRQB", "NMIB", "RDY", "SOB", "BE"};
        for (int i = 0; i < Lines::COUNT; i++)
            wire(names[i], lines, i);
        const int phi2 = sim.add_net("PHI2");
        sim.connect(cpu_id, info.find_pin("PHI2"), phi2);
        sim.connect(clk, 0, phi2);
        sim.connect(ram, Memory::PHI2, phi2);
        std::copy(code.begin(), code.end(), memory->mem + 0x200);
        const std::uint8_t vectors[] = {0x00, 0x05, 0x00, 0x02, 0x00, 0x04};
        std::copy(std::begin(vectors), std::end(vectors), memory->mem + 0xfffa);
        cpu = sim.module(cpu_id).debug();
        sim.start();
    }
    void run(int clocks) { sim.run_until(sim.now() + clocks * kClock); }
    // Where each opcode was fetched, by its place in `cycles`.
    std::vector<std::size_t> fetches() const {
        std::vector<std::size_t> v;
        for (std::size_t i = 0; i < memory->cycles.size(); i++)
            if (memory->cycles[i].sync)
                v.push_back(i);
        return v;
    }
    std::uint64_t reg(const char *name) const {
        for (const RegisterView &r : cpu->registers())
            if (r.name == name)
                return r.value;
        return 0;
    }
};

std::vector<std::uint8_t> bytes(const std::string &hex) {
    std::istringstream s(hex);
    std::vector<std::uint8_t> v;
    unsigned b;
    while (s >> std::hex >> b)
        v.push_back(static_cast<std::uint8_t>(b));
    return v;
}

struct Case {
    const char *before; // instructions that set up the one measured, after kSetup
    const char *code;
    int cycles;
    const char *text;
};

// X = Y = 1, Z clear; zero page 10: 0300, 12: 0300 for (zp,X), 14: 03FF to cross a page with Y.
const char *const kSetup = "A2 01 A0 01 A9 03 85 11 85 13 85 15 A9 FF 85 14";

const Case kCases[] = {
    {"", "A9 00", 2, "LDA #"},
    {"", "A5 10", 3, "LDA zp"},
    {"", "B5 10", 4, "LDA zp,X"},
    {"", "B6 10", 4, "LDX zp,Y"},
    {"", "AD 00 03", 4, "LDA a"},
    {"", "BD 00 03", 4, "LDA a,X"},
    {"", "BD FF 03", 5, "LDA a,X, crossing a page"},
    {"", "B9 00 03", 4, "LDA a,Y"},
    {"", "A1 10", 6, "LDA (zp,X)"},
    {"", "B1 10", 5, "LDA (zp),Y"},
    {"", "B1 14", 6, "LDA (zp),Y, crossing a page"},
    {"", "B2 10", 5, "LDA (zp)"},
    {"", "85 20", 3, "STA zp"},
    {"", "95 20", 4, "STA zp,X"},
    {"", "8D 00 03", 4, "STA a"},
    {"", "9D 00 03", 5, "STA a,X"},
    {"", "99 00 03", 5, "STA a,Y"},
    {"", "81 10", 6, "STA (zp,X)"},
    {"", "91 10", 6, "STA (zp),Y"},
    {"", "92 10", 5, "STA (zp)"},
    {"", "64 20", 3, "STZ zp"},
    {"", "9C 00 03", 4, "STZ a"},
    {"", "9E 00 03", 5, "STZ a,X"},
    {"", "0A", 2, "ASL A"},
    {"", "06 20", 5, "ASL zp"},
    {"", "16 20", 6, "ASL zp,X"},
    {"", "0E 00 03", 6, "ASL a"},
    {"", "1E 00 03", 6, "ASL a,X"},
    {"", "1E FF 03", 7, "ASL a,X, crossing a page"},
    {"", "FE 00 03", 7, "INC a,X, also in the same page"},
    {"", "1A", 2, "INC A"},
    {"", "04 20", 5, "TSB zp"},
    {"", "1C 00 03", 6, "TRB a"},
    {"", "07 20", 5, "RMB0 zp"},
    {"", "0F 20 00", 6, "BBR0, taken"},
    {"", "0F 20 80", 7, "BBR0, taken to another page"},
    {"", "8F 20 00", 5, "BBS0, not taken"},
    {"", "89 00", 2, "BIT #"},
    {"", "34 10", 4, "BIT zp,X"},
    {"", "3C 00 03", 4, "BIT a,X"},
    {"", "D0 00", 3, "BNE, taken"},
    {"", "F0 00", 2, "BEQ, not taken"},
    {"", "80 80", 4, "BRA to another page"},
    {"", "48", 3, "PHA"},
    {"", "68", 4, "PLA"},
    {"", "DA", 3, "PHX"},
    {"", "7A", 4, "PLY"},
    {"", "08", 3, "PHP"},
    {"", "28", 4, "PLP"},
    {"", "20 00 03", 6, "JSR"},
    {"A9 02 48 A9 40 48", "60", 6, "RTS"},
    {"A9 02 48 A9 40 48 08", "40", 6, "RTI"},
    {"", "00 00", 7, "BRK"},
    {"", "4C 00 03", 3, "JMP a"},
    {"", "6C 10 00", 6, "JMP (a)"},
    {"", "7C 10 00", 6, "JMP (a,X)"},
    {"", "EA", 2, "NOP"},
    {"", "AA", 2, "TAX"},
    {"F8", "69 00", 3, "ADC # in decimal mode"},
    {"F8", "E5 10", 4, "SBC zp in decimal mode"},
    {"", "02 00", 2, "unused 02"},
    {"", "03", 1, "unused 03"},
    {"", "44 00", 3, "unused 44"},
    {"", "54 00", 4, "unused 54"},
    {"", "5C 00 00", 8, "unused 5C"},
    {"", "DC 00 00", 4, "unused DC"},
};

int failures = 0;

void expect(bool ok, const char *what) {
    if (!ok) {
        std::printf("%s\n", what);
        failures++;
    }
}

void warnings(Rig &rig, const char *what) {
    for (const Warning &w : rig.sim.warnings()) {
        std::printf("%s: %s\n", what, w.message.c_str());
        failures++;
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const std::string modules = argv[1];

    // Cycles of each instruction: from its opcode fetch to the next one.
    for (const Case &c : kCases) {
        std::vector<std::uint8_t> code = bytes(kSetup);
        const std::vector<std::uint8_t> before = bytes(c.before), tested = bytes(c.code);
        code.insert(code.end(), before.begin(), before.end());
        const auto at = static_cast<std::uint16_t>(0x200 + code.size());
        code.insert(code.end(), tested.begin(), tested.end());
        Rig rig(modules, code);
        rig.run(200);
        const std::vector<std::size_t> f = rig.fetches();
        int cycles = -1;
        for (std::size_t i = 0; i + 1 < f.size(); i++)
            if (rig.memory->cycles[f[i]].address == at) {
                cycles = static_cast<int>(f[i + 1] - f[i]);
                break;
            }
        if (cycles != c.cycles) {
            std::printf("%-30s %-10s takes %d cycles, not %d\n", c.text, c.code, cycles, c.cycles);
            failures++;
        }
        warnings(rig, c.text);
    }

    {
        // RESB: seven cycles with RWB high, the last two reading the vector with VPB low.
        Rig rig(modules, bytes("EA"));
        rig.run(20);
        const auto &y = rig.memory->cycles;
        const std::vector<std::size_t> f = rig.fetches();
        std::size_t v = 0; // the first vector read
        while (v < y.size() && !y[v].vector)
            v++;
        expect(v >= 5 && !f.empty() && f[0] == v + 2, "reset: the first opcode does not come after seven cycles");
        bool reads = v >= 5 && v + 2 <= y.size();
        for (std::size_t i = v - 5; reads && i < v + 2; i++)
            reads = !y[i].write && y[i].vector == (i >= v);
        expect(reads, "reset: its cycles are not reads, with VPB low for the vector");
        expect(v + 1 < y.size() && y[v].address == 0xfffc && y[v + 1].address == 0xfffd, "reset: the vector is not read");
        expect((rig.reg("P") & 0x0c) == 0x04, "reset: I is not set, or D not clear");
        warnings(rig, "reset");
    }
    {
        // MLB: low over the read, the second read and the write of ASL a.
        Rig rig(modules, bytes("0E 00 03 EA"));
        rig.run(30);
        const auto &y = rig.memory->cycles;
        const std::vector<std::size_t> f = rig.fetches();
        bool ok = f.size() >= 2;
        for (std::size_t i = f[0]; ok && i < f[1]; i++)
            ok = y[i].lock == (i >= f[0] + 3);
        expect(ok, "MLB: not low over the last three cycles of ASL a");
        warnings(rig, "MLB");
    }
    {
        // RDY: low over three falling edges stretches LDA a by three cycles. The reset sequence begins at the falling
        // edge of 3.5 us, so the third cycle of LDA a runs from 12.5 to 13.5 us.
        const Time t = 12 * kClock + 3 * kClock / 4;
        Rig rig(modules, bytes("AD 00 03 EA"), {{t, Lines::RDY, false}, {t + 3 * kClock, Lines::RDY, true}});
        rig.run(30);
        const std::vector<std::size_t> f = rig.fetches();
        expect(f.size() >= 2 && f[1] - f[0] == 7, "RDY: LDA a is not three cycles longer");
        warnings(rig, "RDY");
    }
    {
        // IRQB: taken after CLI and the instruction after it, with B clear in the P it pushes and VPB low for the
        // vector at FFFE. CLI lets one more instruction run.
        auto code = bytes("58 EA EA EA 80 FE");
        Rig rig(modules, code, {{3 * kClock, Lines::IRQB, false}});
        rig.memory->mem[0x400] = 0xdb; // STP
        rig.run(40);
        const auto &y = rig.memory->cycles;
        std::size_t vector = 0;
        for (std::size_t i = 0; i < y.size(); i++)
            if (y[i].vector && y[i].address == 0xfffe)
                vector = i;
        expect(vector && y[vector - 1].write && !(y[vector - 1].data & 0x10), "IRQ: P is not pushed with B clear");
        expect(rig.reg("PC") == 0x400, "IRQ: the handler does not run");
        expect(vector >= 3 && y[vector - 3].data == 0x02 && y[vector - 2].data == 0x02,
               "IRQ: CLI does not let one instruction run"); // the address pushed is 0202
        warnings(rig, "IRQ");
    }
    {
        // NMIB: a falling edge, even with I set, goes to the vector at FFFA.
        Rig rig(modules, bytes("78 EA EA EA EA EA EA"), {{12 * kClock, Lines::NMIB, false}});
        rig.memory->mem[0x500] = 0xdb;
        rig.run(40);
        expect(rig.reg("PC") == 0x500, "NMI: the handler does not run");
        warnings(rig, "NMI");
    }
    {
        // SOB: its falling edge sets V, which ends a loop of BVC.
        Rig rig(modules, bytes("B8 50 FE DB"), {{20 * kClock, Lines::SOB, false}});
        rig.run(40);
        expect(rig.reg("P") & 0x40, "SOB: V is not set");
        expect(rig.reg("PC") == 0x203, "SOB: BVC does not see V");
        warnings(rig, "SOB");
    }
    {
        // WAI: RDY low until IRQB comes; with I set the program goes on without the handler. Then STP.
        Rig rig(modules, bytes("78 CB EA DB"), {{20 * kClock, Lines::IRQB, false}});
        rig.run(17);
        const bool waiting = rig.sim.net_level(rig.sim.find_net("RDY")) == Level::Low;
        rig.run(28);
        expect(waiting, "WAI: RDY is not low while waiting");
        expect(rig.reg("PC") == 0x203, "WAI: does not go on to the next instruction");
        const std::size_t seen = rig.memory->cycles.size();
        rig.run(10);
        bool same = true;
        for (std::size_t i = seen; i < rig.memory->cycles.size(); i++)
            same &= rig.memory->cycles[i].address == 0x204 && !rig.memory->cycles[i].sync;
        expect(same, "STP: the CPU does not stop");
        warnings(rig, "WAI");
    }
    {
        // BE: low floats the address bus while the CPU goes on.
        Rig rig(modules, bytes("EA EA EA EA EA EA EA EA EA EA"), {{12 * kClock, Lines::BE, false}});
        rig.run(13);
        expect(rig.sim.net_level(rig.sim.find_net("A0")) == Level::Z, "BE: the address bus does not float");
    }

    std::printf("%s\n", failures ? "FAILED" : "w65c02s ok");
    return failures != 0;
}
