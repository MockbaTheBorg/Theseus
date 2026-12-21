// The 80C31, 80C32, 87C51 and the Atmel chips on a bus with ideal memory: instructions against the examples and rules of the
// Intel manual, then the timing of the bus, timers, interrupts and the serial port.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <bit>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "circuit.h"

using namespace theseus;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

Library *lib;
constexpr Time kCycle = kUs, kClock = kCycle / 12; // at 12 MHz
using Bytes = std::vector<std::uint8_t>;

long cycles(Time t) { return std::lround(static_cast<double>(t) / kCycle); }

// Memory without delays on the multiplexed bus. It also writes down when the control signals move.
class Memory : public Module {
  public:
    enum { AD = 0, A8 = 8, ALE = 16, PSEN, RD, WR, COUNT };
    Bytes code = Bytes(65536), data = Bytes(65536);
    struct Move {
        Time at;
        int pin;
        bool level;
        int address;
    };
    std::vector<Move> moves;
    bool record = false;

    void start() override { sensitive(ALE, 4, Edge::Both); }
    void on_change() override {
        if (changed(ALE) && !bit(ALE))
            low_ = static_cast<int>(bus(AD, 8));
        const auto a = static_cast<std::uint16_t>(bus(A8, 8) << 8 | low_);
        if (record)
            for (int p = ALE; p <= WR; p++)
                if (changed(p))
                    moves.push_back({now(), p, bit(p), a});
        if (changed(PSEN) || changed(RD)) {
            if (!bit(PSEN))
                drive_bus(AD, 8, code[a], 0);
            else if (!bit(RD))
                drive_bus(AD, 8, data[a], 0);
            else
                fill_bus(AD, 8, Level::Z, 0);
        }
        if (changed(WR) && bit(WR))
            data[a] = static_cast<std::uint8_t>(bus(AD, 8));
    }

  private:
    int low_ = 0;
};

// Drives pins when the test says so. Resets the chip by itself.
struct Hand : Module {
    enum { RST, EA, P1 = 2, P3 = 10, COUNT = 18 };
    bool inside = false;
    void start() override {
        Module::drive(RST, true, 0);
        Module::drive(EA, inside, 0);
        schedule(10 * kUs);
    }
    void on_event(std::uint32_t) override { Module::drive(RST, false, 0); }
    using Module::bit;
    using Module::drive;
    using Module::in;
};

struct Rig {
    Simulator sim;
    Memory *memory;
    Hand *hand;
    Module *chip;
    CpuDebug *cpu;

    explicit Rig(const char *type, const std::function<void(Bytes &)> &program, const std::string &image = {}, Corner corner = Corner::Typ)
        : sim({.corner = corner}) {
        const ModuleInfo &info = lib->info(type);
        Params p;
        for (const ParamInfo &d : info.params)
            p.values[d.name] = d.value;
        if (!image.empty())
            p.values["image"] = image;
        const int id = sim.add_module("CPU", lib->create(info, p), static_cast<int>(info.pins.size()), info.buses);
        auto m = std::make_unique<Memory>();
        memory = m.get();
        program(memory->code);
        const int mem = sim.add_module("MEM", std::move(m), Memory::COUNT);
        auto h = std::make_unique<Hand>();
        hand = h.get();
        hand->inside = !image.empty();
        const int fingers = sim.add_module("HAND", std::move(h), Hand::COUNT);
        Params clock;
        clock.values["frequency"] = "12000000";
        const int clk = sim.add_module("CLK", make_primitive("clock", clock), 1);
        auto wire = [&](const std::string &pin, std::initializer_list<std::pair<int, int>> others) {
            const int n = sim.add_net(pin);
            sim.connect(id, info.find_pin(pin), n);
            for (const auto &[module, other] : others)
                sim.connect(module, other, n);
        };
        for (int i = 0; i < 8; i++) {
            const std::string n = std::to_string(i);
            wire("P0." + n, {{mem, Memory::AD + i}});
            wire("P2." + n, {{mem, Memory::A8 + i}});
            wire("P1." + n, {{fingers, Hand::P1 + i}});
            if (i < 6)
                wire("P3." + n, {{fingers, Hand::P3 + i}});
        }
        wire("ALE", {{mem, Memory::ALE}});
        wire("PSEN", {{mem, Memory::PSEN}});
        wire("P3.6", {{mem, Memory::WR}, {fingers, Hand::P3 + 6}});
        wire("P3.7", {{mem, Memory::RD}, {fingers, Hand::P3 + 7}});
        wire("XTAL1", {{clk, 0}});
        wire("RST", {{fingers, Hand::RST}});
        wire("EA", {{fingers, Hand::EA}});
        chip = &sim.module(id);
        cpu = chip->debug();
        sim.start();
        sim.run_until(10 * kUs);
    }
    void run(Time t) { sim.run_until(sim.now() + t); }
    // To the fetch of the next instruction, when the one before has done its work.
    bool step(int n = 1) {
        for (; n; n--) {
            const std::uint64_t before = cpu->instructions();
            const Time limit = sim.now() + 20 * kCycle;
            while (cpu->instructions() == before && sim.now() < limit)
                sim.run_until(sim.now() + kClock);
            if (cpu->instructions() == before)
                return false;
        }
        return true;
    }
    // Runs until the program reaches an address; the time that took, or -1.
    Time until(unsigned address, Time limit = 100 * kMs) {
        const Time start = sim.now();
        while (sim.now() < start + limit)
            if (step(); cpu->pc() == address)
                return sim.now() - start;
        return -1;
    }
    int reg(const std::string &name) const {
        for (const RegisterView &r : cpu->registers())
            if (r.name == name)
                return static_cast<int>(r.value);
        return -1;
    }
    std::uint8_t &ram(int a) { return chip->memories()[0].bytes[static_cast<std::size_t>(a)]; }
    int count(const std::string &code) {
        int n = 0;
        for (const Warning &w : sim.warnings())
            n += w.code == code;
        return n;
    }
    void quiet() {
        for (const Warning &w : sim.warnings()) {
            failures++;
            std::printf("%s: %s\n", w.code.c_str(), w.message.c_str());
        }
    }
};

auto at(int address, Bytes bytes) {
    return [=](Bytes &code) { std::copy(bytes.begin(), bytes.end(), code.begin() + address); };
}

enum { CY = 0x80, AC = 0x40, OV = 4, PAR = 1 };

// ---- instructions

// One instruction on a chip with A, B, PSW, R0, R1, DPTR and the stack set beforehand.
struct Case {
    const char *name;
    Bytes code;
    int a, psw; // before
    int a_after, psw_after, cycles, pc; // address after it, from the place of the instruction
    std::vector<std::pair<int, int>> ram_after = {};
};

constexpr int kPlace = 0x1234;

void instructions() {
    // Before every case: B 12, R0 30, R1 31 of bank 0, DPTR 2000, SP 60, RAM 30: 40, 31: A5, 40: 7F, 20: 5A.
    const Case cases[] = {
        {"NOP", {0x00}, 1, 0, 1, PAR, 1, 1},
        {"ADD A,R0", {0x28}, 0xc3, 0, 0xf3, 0, 1, 1},
        {"ADD A,#AA", {0x24, 0xaa}, 0xc3, 0, 0x6d, CY | OV | PAR, 1, 2}, // the example of the manual
        {"ADDC A,#AA", {0x34, 0xaa}, 0xc3, CY, 0x6e, CY | OV | PAR, 1, 2},
        {"ADD A,30", {0x25, 0x30}, 0x4f, 0, 0x8f, OV | PAR, 1, 2},
        {"ADD A,@R1", {0x27}, 0x0b, 0, 0xb0, AC | PAR, 1, 1},
        {"SUBB A,#54", {0x94, 0x54}, 0xc9, CY, 0x74, OV, 1, 2}, // also from the manual
        {"SUBB A,40", {0x95, 0x40}, 0x01, 0, 0x82, CY | AC, 1, 2},
        {"INC A", {0x04}, 0xff, CY, 0, CY, 1, 1},
        {"DEC A", {0x14}, 0, 0, 0xff, 0, 1, 1},
        {"INC R0", {0x08}, 0, 0, 0, 0, 1, 1, {{0, 0x31}}},
        {"DEC @R0", {0x16}, 0, 0, 0, 0, 1, 1, {{0x30, 0x3f}}},
        {"INC 40", {0x05, 0x40}, 0, 0, 0, 0, 1, 2, {{0x40, 0x80}}},
        {"DEC 40", {0x15, 0x40}, 0, 0, 0, 0, 1, 2, {{0x40, 0x7e}}},
        {"ORL A,R0", {0x48}, 0x05, 0, 0x35, 0, 1, 1},
        {"ORL 30,A", {0x42, 0x30}, 0x05, 0, 5, 0, 1, 2, {{0x30, 0x45}}},
        {"ORL 30,#0F", {0x43, 0x30, 0x0f}, 0, 0, 0, 0, 2, 3, {{0x30, 0x4f}}},
        {"ANL A,@R1", {0x57}, 0xf0, 0, 0xa0, 0, 1, 1},
        {"ANL 31,A", {0x52, 0x31}, 0x0f, 0, 0x0f, 0, 1, 2, {{0x31, 5}}},
        {"ANL 31,#F0", {0x53, 0x31, 0xf0}, 0, 0, 0, 0, 2, 3, {{0x31, 0xa0}}},
        {"XRL A,31", {0x65, 0x31}, 0xff, 0, 0x5a, 0, 1, 2},
        {"XRL 31,A", {0x62, 0x31}, 0xff, 0, 0xff, 0, 1, 2, {{0x31, 0x5a}}},
        {"XRL 31,#05", {0x63, 0x31, 5}, 0, 0, 0, 0, 2, 3, {{0x31, 0xa0}}},
        {"RR A", {0x03}, 0xc5, 0, 0xe2, 0, 1, 1},
        {"RRC A", {0x13}, 0xc5, 0, 0x62, CY | PAR, 1, 1},
        {"RL A", {0x23}, 0xc5, 0, 0x8b, 0, 1, 1},
        {"RLC A", {0x33}, 0xc5, 0, 0x8a, CY | PAR, 1, 1},
        {"SWAP A", {0xc4}, 0xc5, 0, 0x5c, 0, 1, 1},
        {"CLR A", {0xe4}, 0xc5, 0, 0, 0, 1, 1},
        {"CPL A", {0xf4}, 0xc5, 0, 0x3a, 0, 1, 1},
        {"MUL AB", {0xa4}, 0x50, CY, 0xa0, OV, 4, 1}, // 50h * 12h = 5A0h
        {"DIV AB", {0x84}, 0xfb, CY, 0x0d, PAR, 4, 1}, // 251 / 18 = 13, 17 left
        {"DA A", {0xd4}, 0xbe, CY, 0x24, CY, 1, 1}, // from the manual: 56 + 67 + 1
        {"DA A of 9A", {0xd4}, 0x9a, 0, 0, CY, 1, 1},
        {"DA A with AC", {0xd4}, 0x12, AC, 0x18, AC, 1, 1},
        {"MOV A,#5A", {0x74, 0x5a}, 0, 0, 0x5a, 0, 1, 2},
        {"MOV A,31", {0xe5, 0x31}, 0, 0, 0xa5, 0, 1, 2},
        {"MOV A,@R0", {0xe6}, 0, 0, 0x40, PAR, 1, 1},
        {"MOV A,R1", {0xe9}, 0, 0, 0x31, PAR, 1, 1},
        {"MOV 50,A", {0xf5, 0x50}, 3, 0, 3, 0, 1, 2, {{0x50, 3}}},
        {"MOV @R0,A", {0xf6}, 3, 0, 3, 0, 1, 1, {{0x30, 3}}},
        {"MOV R7,A", {0xff}, 3, 0x18, 3, 0x18, 1, 1, {{0x1f, 3}}},
        {"MOV 50,#12", {0x75, 0x50, 0x12}, 0, 0, 0, 0, 2, 3, {{0x50, 0x12}}},
        {"MOV @R1,#12", {0x77, 0x12}, 0, 0, 0, 0, 1, 2, {{0x31, 0x12}}},
        {"MOV R5,#12", {0x7d, 0x12}, 0, 0, 0, 0, 1, 2, {{5, 0x12}}},
        {"MOV 50,40", {0x85, 0x40, 0x50}, 0, 0, 0, 0, 2, 3, {{0x50, 0x7f}}}, // source first
        {"MOV 50,@R0", {0x86, 0x50}, 0, 0, 0, 0, 2, 2, {{0x50, 0x40}}},
        {"MOV 50,R1", {0x89, 0x50}, 0, 0, 0, 0, 2, 2, {{0x50, 0x31}}},
        {"MOV @R0,40", {0xa6, 0x40}, 0, 0, 0, 0, 2, 2, {{0x30, 0x7f}}},
        {"MOV R3,40", {0xab, 0x40}, 0, 0, 0, 0, 2, 2, {{3, 0x7f}}},
        {"XCH A,@R0", {0xc6}, 0x3f, 0, 0x40, PAR, 1, 1, {{0x30, 0x3f}}},
        {"XCH A,40", {0xc5, 0x40}, 0x3f, 0, 0x7f, PAR, 1, 2, {{0x40, 0x3f}}},
        {"XCHD A,@R1", {0xd7}, 0x36, 0, 0x35, 0, 1, 1, {{0x31, 0xa6}}},
        {"PUSH 40", {0xc0, 0x40}, 0, 0, 0, 0, 2, 2, {{0x61, 0x7f}}},
        {"POP 50", {0xd0, 0x50}, 0, 0, 0, 0, 2, 2, {{0x50, 0x77}}}, // RAM 60 is 77
        {"CLR C", {0xc3}, 0, CY, 0, 0, 1, 1},
        {"SETB C", {0xd3}, 0, 0, 0, CY, 1, 1},
        {"CPL C", {0xb3}, 0, CY, 0, 0, 1, 1},
        {"SETB 00", {0xd2, 0x00}, 0, 0, 0, 0, 1, 2, {{0x20, 0x5b}}},
        {"CLR 01", {0xc2, 0x01}, 0, 0, 0, 0, 1, 2, {{0x20, 0x58}}},
        {"CPL 07", {0xb2, 0x07}, 0, 0, 0, 0, 1, 2, {{0x20, 0xda}}},
        {"MOV C,01", {0xa2, 0x01}, 0, 0, 0, CY, 1, 2},
        {"MOV 00,C", {0x92, 0x00}, 0, CY, 0, CY, 2, 2, {{0x20, 0x5b}}},
        {"ANL C,00", {0x82, 0x00}, 0, CY, 0, 0, 2, 2},
        {"ANL C,/00", {0xb0, 0x00}, 0, CY, 0, CY, 2, 2},
        {"ORL C,01", {0x72, 0x01}, 0, 0, 0, CY, 2, 2},
        {"ORL C,/01", {0xa0, 0x01}, 0, 0, 0, 0, 2, 2},
        {"MOV C,ACC.7", {0xa2, 0xe7}, 0x80, 0, 0x80, CY | PAR, 1, 2},
        {"JB 01", {0x20, 0x01, 0x10}, 0, 0, 0, 0, 2, 0x13},
        {"JB 00", {0x20, 0x00, 0x10}, 0, 0, 0, 0, 2, 3},
        {"JNB 00", {0x30, 0x00, 0xf0}, 0, 0, 0, 0, 2, -13},
        {"JBC 01", {0x10, 0x01, 0x10}, 0, 0, 0, 0, 2, 0x13, {{0x20, 0x58}}},
        {"JBC 00", {0x10, 0x00, 0x10}, 0, 0, 0, 0, 2, 3},
        {"JC", {0x40, 0x10}, 0, CY, 0, CY, 2, 0x12},
        {"JNC", {0x50, 0x10}, 0, CY, 0, CY, 2, 2},
        {"JZ", {0x60, 0x10}, 0, 0, 0, 0, 2, 0x12},
        {"JNZ", {0x70, 0x10}, 0, 0, 0, 0, 2, 2},
        {"SJMP", {0x80, 0xfe}, 0, 0, 0, 0, 2, 0},
        {"AJMP 1755", {0xe1, 0x55}, 0, 0, 0, 0, 2, 0x1755 - kPlace},
        {"LJMP 4321", {0x02, 0x43, 0x21}, 0, 0, 0, 0, 2, 0x4321 - kPlace},
        {"JMP @A+DPTR", {0x73}, 4, 0, 4, PAR, 2, 0x2004 - kPlace},
        {"ACALL 1155", {0x31, 0x55}, 0, 0, 0, 0, 2, 0x1155 - kPlace, {{0x61, 0x36}, {0x62, 0x12}}},
        {"LCALL 4321", {0x12, 0x43, 0x21}, 0, 0, 0, 0, 2, 0x4321 - kPlace, {{0x61, 0x37}, {0x62, 0x12}}},
        {"RET", {0x22}, 0, 0, 0, 0, 2, 0x7766 - kPlace},
        {"CJNE A,#", {0xb4, 5, 0x10}, 4, 0, 4, CY | PAR, 2, 0x13},
        {"CJNE A,# equal", {0xb4, 5, 0x10}, 5, CY, 5, 0, 2, 3},
        {"CJNE A,40", {0xb5, 0x40, 0x10}, 0x80, CY, 0x80, PAR, 2, 0x13},
        {"CJNE @R0,#", {0xb6, 0x41, 0x10}, 0, 0, 0, CY, 2, 0x13},
        {"CJNE R1,#", {0xb9, 0x30, 0x10}, 0, CY, 0, 0, 2, 0x13},
        {"DJNZ R0", {0xd8, 0x10}, 0, 0, 0, 0, 2, 0x12, {{0, 0x2f}}},
        {"DJNZ 41", {0xd5, 0x41, 0x10}, 0, 0, 0, 0, 2, 3, {{0x41, 0}}},
        {"MOVC A,@A+PC", {0x83}, 2, 0, 0x99, 0, 2, 1}, // the byte two after the next instruction
        {"MOVC A,@A+DPTR", {0x93}, 2, 0, 0x96, 0, 2, 1},
        {"MOVX A,@DPTR", {0xe0}, 0, 0, 0xc3, 0, 2, 1},
        {"MOVX A,@R0", {0xe2}, 0, 0, 0x3c, 0, 2, 1}, // port 2 holds FF
        {"INC DPTR", {0xa3}, 0, 0, 0, 0, 2, 1},
        {"MOV DPTR,#", {0x90, 0xab, 0xcd}, 0, 0, 0, 0, 2, 3},
        {"MOVX @DPTR,A", {0xf0}, 0x42, 0, 0x42, 0, 2, 1},
        {"MOVX @R1,A", {0xf3}, 0x42, 0, 0x42, 0, 2, 1},
    };
    for (const Case &c : cases) {
        Rig r("80c32", [&](Bytes &code) {
            Bytes s{0x75, 0xf0, 0x12, 0x78, 0x30, 0x79, 0x31, 0x90, 0x20, 0x00, 0x75, 0x81, 0x62,
                    0x74, static_cast<std::uint8_t>(c.a), 0x75, 0xd0, static_cast<std::uint8_t>(c.psw),
                    0x02, kPlace >> 8, kPlace & 0xff};
            if (std::string(c.name) != "RET")
                s[12] = 0x60;
            std::copy(s.begin(), s.end(), code.begin());
            code[kPlace + 3] = 0x99, code[0x2002] = 0x96;
            std::copy(c.code.begin(), c.code.end(), code.begin() + kPlace);
        });
        r.memory->data[0x2000] = 0xc3, r.memory->data[0xff30] = 0x3c;
        r.ram(0x30) = 0x40, r.ram(0x31) = 0xa5, r.ram(0x40) = 0x7f, r.ram(0x20) = 0x5a, r.ram(0x41) = 1;
        r.ram(0x60) = 0x77, r.ram(0x61) = 0x66, r.ram(0x62) = 0x77;
        for (int i = 0; i < 8; i++) // bank 3 is used once; the others keep what the program gives them
            r.ram(0x18 + i) = 0;
        if (r.until(kPlace, 100 * kCycle) < 0) {
            CHECK(!"the program does not arrive");
            return;
        }
        std::vector<int> before(256);
        for (int i = 0; i < 256; i++)
            before[i] = r.ram(i);
        const Time t = r.sim.now();
        r.step();
        for (const auto &[a, v] : c.ram_after)
            before[a] = v;
        bool good = r.reg("A") == c.a_after && r.reg("PSW") == c.psw_after && (r.reg("PC") & 0xffff) == kPlace + c.pc &&
                    cycles(r.sim.now() - t) == c.cycles;
        for (int i = 0; i < 256; i++)
            good &= before[i] == r.ram(i);
        const std::string n = c.name;
        good &= r.reg("B") == (n == "MUL AB" ? 5 : n == "DIV AB" ? 17 : 0x12);
        good &= r.reg("DPTR") == (n == "INC DPTR" ? 0x2001 : n == "MOV DPTR,#" ? 0xabcd : 0x2000);
        good &= r.memory->data[0x2000] == (n == "MOVX @DPTR,A" ? 0x42 : 0xc3);
        good &= r.memory->data[0xff31] == (n == "MOVX @R1,A" ? 0x42 : 0);
        good &= r.reg("SP") == (n == "PUSH 40" ? 0x61 : n.find("CALL") != n.npos ? 0x62 : n == "POP 50" ? 0x5f : 0x60);
        if (!good) {
            failures++;
            std::printf("%s: A %02X PSW %02X B %02X SP %02X PC %04X, %g cycles\n", c.name, r.reg("A"), r.reg("PSW"),
                        r.reg("B"), r.reg("SP"), r.reg("PC"), double(r.sim.now() - t) / kCycle);
            for (int i = 0; i < 256; i++)
                if (before[i] != r.ram(i))
                    std::printf("  RAM %02X is %02X instead of %02X\n", i, r.ram(i), before[i]);
        }
        r.quiet();
    }
}

// Every pair of operands through ADDC, SUBB, MUL, DIV and DA, against plain arithmetic.
void arithmetic() {
    // loop: MOVX A,@DPTR; MOV B,A; INC DPTR; MOVX A,@DPTR; CLR/SETB C; op; JMP loop, with the data changed here.
    for (const int op : {0x35, 0x95, 0xa4, 0x84, 0xd4}) {
        const bool direct = op == 0x35 || op == 0x95;
        Bytes loop{0x90, 0x00, 0x00, 0xe0, 0xf5, 0xf0, 0xa3, 0xe0, 0x13, 0xe0};
        if (op == 0xd4)
            loop.insert(loop.end(), {0x25, 0xf0, 0xd4, 0x00}); // of a sum
        else if (direct)
            loop.insert(loop.end(), {static_cast<std::uint8_t>(op), 0xf0, 0x00});
        else
            loop.insert(loop.end(), {static_cast<std::uint8_t>(op), 0x00});
        const unsigned end = static_cast<unsigned>(loop.size()) - 1;
        loop.insert(loop.end(), {0x02, 0x00, 0x00});
        Rig r("80c32", at(0, loop));
        int wrong = 0;
        const int most = op == 0xd4 ? 99 : 255, stride = 3;
        for (int a = 0; a <= most; a += stride)
            for (int b = 0; b <= most; b += op == 0xd4 ? 1 : 5) {
                auto bcd = [&](int v) { return op == 0xd4 ? v / 10 << 4 | v % 10 : v; };
                r.memory->data[0] = static_cast<std::uint8_t>(bcd(b)), r.memory->data[1] = static_cast<std::uint8_t>(bcd(a));
                r.until(end);
                const int c = a & 1, A = r.reg("A"), B = r.reg("B"), p = r.reg("PSW") & (CY | OV);
                int want = 0, flags = 0, high = b;
                if (op == 0x35) {
                    want = a + b + c;
                    const int s = std::int8_t(a) + std::int8_t(b) + c;
                    flags = (want > 255 ? CY : 0) | (s < -128 || s > 127 ? OV : 0);
                } else if (op == 0x95) {
                    want = a - b - c;
                    const int s = std::int8_t(a) - std::int8_t(b) - c;
                    flags = (want < 0 ? CY : 0) | (s < -128 || s > 127 ? OV : 0);
                } else if (op == 0xa4) {
                    want = a * b, high = want >> 8, flags = high ? OV : 0;
                } else if (op == 0x84) {
                    if (!b) {
                        wrong += !(p & OV);
                        continue;
                    }
                    want = a / b, high = a % b;
                } else {
                    want = (a + b) / 10 % 10 << 4 | (a + b) % 10;
                    wrong += A != want || ((p & CY) != 0) != (a + b > 99);
                    continue;
                }
                wrong += A != (want & 255) || p != flags || B != high;
            }
        if (wrong) {
            failures++;
            std::printf("instruction %02X: %d wrong results\n", op, wrong);
        }
        r.quiet();
    }
}

// ---- the bus

void bus_timing() {
    // MOV DPTR,#1234; MOVX A,@DPTR; MOVX @DPTR,A; SJMP -4, in all corners.
    for (const Corner corner : {Corner::Min, Corner::Typ, Corner::Max}) {
        Rig r("80c32", at(0, {0x90, 0x12, 0x34, 0xe0, 0xf0, 0x80, 0xfc}), {}, corner);
        r.run(20 * kCycle);
        r.memory->record = true;
        r.run(60 * kCycle); // ten loops
        const auto &m = r.memory->moves;
        Time ale = -1, low = -1, psen = -1, data = -1;
        int pulses = 0, codes = 0, reads = 0, writes = 0;
        auto near = [](Time t, int clocks) { return std::llabs(t - clocks * kClock) < ns(3); };
        for (const Memory::Move &e : m) {
            if (e.pin == Memory::ALE && e.level) {
                ale = e.at;
            } else if (e.pin == Memory::ALE) {
                pulses++, low = e.at;
                if (ale >= 0)
                    CHECK(near(e.at - ale, 2));
            } else if (e.pin == Memory::PSEN && !e.level) {
                codes++, psen = e.at;
                if (low >= 0)
                    CHECK(near(e.at - low, 1));
            } else if (e.pin == Memory::PSEN) {
                if (psen >= 0)
                    CHECK(near(e.at - psen, 3));
            } else if (!e.level) {
                data = e.at;
                (e.pin == Memory::RD ? reads : writes)++;
                CHECK(e.address == 0x1234);
                if (low >= 0) // tLLWL may differ by 50 ns
                    CHECK(std::llabs(e.at - low - 3 * kClock) <= ns(50));
            } else if (data >= 0) {
                CHECK(std::llabs(e.at - data - 6 * kClock) <= ns(50));
            }
        }
        // Six cycles have twelve pulses, less one for each MOVX, and two reads of code less.
        CHECK(std::abs(pulses - 100) <= 1 && std::abs(codes - 80) <= 1 && reads == 10 && writes == 10);
        r.quiet();
    }
}

// ---- timers, ports and interrupts

Time period(Rig &r, int pin, int edges, Time limit = 400 * kMs) { // of a pin of the hand, in falling edges
    Time first = -1, last = -1;
    bool was = r.hand->bit(pin);
    int n = 0;
    for (const Time end = r.sim.now() + limit; r.sim.now() < end && n <= edges;) {
        r.run(kClock);
        const bool is = r.hand->bit(pin);
        if (was && !is) {
            (n++ ? last : first) = r.sim.now();
        }
        was = is;
    }
    return n > edges ? (last - first) / edges : -1;
}

void timers() {
    {
        // Timer 0 in mode 2 reloads 9C (100 cycles) and interrupts; the routine inverts P1.0.
        Bytes main{0x75, 0x89, 0x02, 0x75, 0x8c, 0x9c, 0x75, 0x8a, 0x9c, 0x75, 0xa8, 0x82, 0xd2, 0x8c, 0x80, 0xfe};
        Rig r("80c32", [&](Bytes &c) {
            at(0, {0x80, 0x1e})(c), at(0x0b, {0xb2, 0x90, 0x32})(c), at(0x20, main)(c);
        });
        CHECK(cycles(period(r, Hand::P1, 10)) == 200);
        CHECK((r.reg("TCON") & 0x20) == 0); // the hardware has cleared TF0
        r.quiet();
    }
    {
        // Timer 1 in mode 1 from FFF0: sixteen cycles after TR1 the flag appears.
        Rig r("80c32", at(0, {0x75, 0x89, 0x10, 0x75, 0x8d, 0xff, 0x75, 0x8b, 0xf0, 0xd2, 0x8e, 0x30, 0x8f, 0xfd, 0x80, 0xfe}));
        r.until(0x0b);
        const Time t = r.until(0x0e);
        CHECK(cycles(t) >= 16 && cycles(t) <= 19);
        CHECK(r.reg("TH1") == 0);
    }
    {
        // Timer 0 counts falling edges at T0, with the gate at INT0.
        Rig r("80c31", at(0, {0x75, 0x89, 0x0d, 0xd2, 0x8c, 0x80, 0xfe}));
        r.run(50 * kCycle);
        auto pulses = [&](int n) {
            for (int i = 0; i < n; i++) {
                r.hand->drive(Hand::P3 + 4, false, 0), r.run(3 * kCycle);
                r.hand->drive(Hand::P3 + 4, true, 0), r.run(3 * kCycle);
            }
        };
        pulses(7);
        CHECK(r.reg("TL0") == 7);
        r.hand->drive(Hand::P3 + 2, false, 0), r.run(3 * kCycle);
        pulses(5);
        CHECK(r.reg("TL0") == 7);
        r.quiet();
    }
    {
        // Timer 2 reloads FF38 (200 cycles). Its routine clears TF2 and inverts P1.7.
        Bytes main{0x75, 0xcb, 0xff, 0x75, 0xca, 0x38, 0x75, 0xa8, 0xa0, 0xd2, 0xca, 0x80, 0xfe};
        Rig r("80c32", [&](Bytes &c) {
            at(0, {0x80, 0x3e})(c), at(0x2b, {0xc2, 0xcf, 0xb2, 0x97, 0x32})(c), at(0x40, main)(c);
        });
        CHECK(cycles(period(r, Hand::P1 + 7, 5)) == 400);
        r.quiet();
    }
    {
        // Timer 2 makes a clock at P1.0: 12 MHz / (4 * 10).
        Rig r("80c32", at(0, {0x75, 0xcb, 0xff, 0x75, 0xca, 0xf6, 0x75, 0xc9, 0x02, 0xd2, 0xca, 0x80, 0xfe}));
        r.run(100 * kCycle);
        CHECK(std::llabs(period(r, Hand::P1, 20) - 40 * kClock) < kClock / 10);
        r.quiet();
    }
}

void interrupts() {
    // INT0 (edge, low priority) writes 1, waits and writes 2 to a list; INT1 (level, high priority) writes 3.
    // MOV R0,#40; TCON = 1; IP = 4; IE = 85; SJMP $
    Bytes main{0x78, 0x40, 0x75, 0x88, 0x01, 0x75, 0xb8, 0x04, 0x75, 0xa8, 0x85, 0x80, 0xfe};
    Rig r("80c32", [&](Bytes &c) {
        at(0, {0x80, 0x4e})(c), at(0x50, main)(c);
        at(0x03, {0x02, 0x00, 0x80})(c);
        at(0x80, {0x76, 0x01, 0x08, 0x7f, 0x14, 0xdf, 0xfe, 0x76, 0x02, 0x08, 0x32})(c);
        at(0x13, {0x76, 0x03, 0x08, 0x32})(c);
    });
    r.run(50 * kCycle);
    r.hand->drive(Hand::P3 + 2, false, 0);
    const Time t = r.until(0x03);
    CHECK(cycles(t) >= 3 && cycles(t) <= 9); // the manual promises this much
    r.run(10 * kCycle);
    r.hand->drive(Hand::P3 + 3, false, 0); // in the middle of the first routine
    r.until(0x13);
    r.hand->drive(Hand::P3 + 3, true, 0);
    r.run(100 * kCycle);
    CHECK(r.ram(0x40) == 1 && r.ram(0x41) == 3 && r.ram(0x42) == 2);
    CHECK(r.ram(0) == 0x43 && r.reg("SP") == 7); // the edge counted once
    r.quiet();
    // One instruction runs between RETI and the next interrupt: a level that stays gives single steps.
    r.hand->drive(Hand::P3 + 3, false, 0);
    r.until(0x16);
    r.step();
    CHECK(r.cpu->pc() == 0x5b);
    r.step(2);
    CHECK(r.cpu->pc() == 0x13);
}

void ports() {
    // P1 = 0F; A = P1; 30 = A; CPL P1.7 (reads the latch); 31 = P1; P3.5 = 0
    Rig r("80c32", at(0, {0x75, 0x90, 0x0f, 0xe5, 0x90, 0xf5, 0x30, 0xb2, 0x97, 0x85, 0x90, 0x31, 0xc2, 0xb5, 0x80, 0xfe}));
    r.hand->drive(Hand::P1 + 1, false, 0); // pulls a weak high level down
    r.run(30 * kCycle);
    CHECK(r.ram(0x30) == 0x0d && r.ram(0x31) == 0x8d);
    CHECK(r.reg("P1") == 0x8f);
    CHECK(r.hand->in(Hand::P1 + 0) == Level::High && r.hand->in(Hand::P1 + 4) == Level::Low);
    CHECK(r.hand->in(Hand::P3 + 5) == Level::Low);
    r.quiet();
    r.hand->drive(Hand::RST, true, 0);
    r.run(kClock); // the ports do not wait for the clock
    CHECK(r.hand->in(Hand::P3 + 5) == Level::High && r.hand->in(Hand::P1 + 4) == Level::High);
}

void exchange() {
    // XCH A,P1 reads the pins, as MOV does, not the latch: A = 0; XCH A,P1; 30 = A
    Rig r("80c32", at(0, {0xe4, 0xc5, 0x90, 0xf5, 0x30, 0x80, 0xfe}));
    r.hand->drive(Hand::P1 + 1, false, 0);
    r.run(20 * kCycle);
    CHECK(r.ram(0x30) == 0xfd && r.reg("P1") == 0);
    r.quiet();
}

void power() {
    // Idle until INT0, then P1 = 5; power-down until INT0, then P1 = 6.
    Bytes main{0x75, 0xa8, 0x81, 0x43, 0x87, 0x01, 0x75, 0x90, 0x05, 0x43, 0x87, 0x02, 0x75, 0x90, 0x06, 0x80, 0xfe};
    Rig r("80c31", [&](Bytes &c) { at(0, {0x80, 0x1e})(c), at(3, {0x32})(c), at(0x20, main)(c); });
    auto kick = [&] {
        r.hand->drive(Hand::P3 + 2, false, 0), r.run(6 * kCycle);
        r.hand->drive(Hand::P3 + 2, true, 0), r.run(40 * kCycle);
    };
    r.run(40 * kCycle);
    const std::uint64_t n = r.cpu->instructions();
    r.memory->record = true;
    r.run(100 * kCycle);
    CHECK(r.cpu->instructions() == n && r.memory->moves.empty() && r.reg("P1") == 0xff);
    kick();
    CHECK(r.reg("P1") == 5 && (r.reg("PCON") & 3) == 2);
    r.run(100 * kCycle);
    CHECK(r.reg("P1") == 5);
    kick();
    CHECK(r.reg("P1") == 6 && (r.reg("PCON") & 3) == 0);
    r.quiet();
}

// ---- serial port

void serial() {
    {
        // Mode 1 with timer 1: FD and SMOD = 0 give 12 MHz / 12 / 3 / 32. The program sends back what it gets.
        Bytes main{0x75, 0x89, 0x20, 0x75, 0x8d, 0xfd, 0xd2, 0x8e, 0x75, 0x98, 0x50,
                   0x30, 0x98, 0xfd, 0xc2, 0x98, 0xe5, 0x99, 0x04, 0xf5, 0x99, 0x80, 0xf4};
        Rig r("80c32", at(0, main));
        const Time bit = 96 * kCycle;
        r.run(300 * kCycle); // the timer counts once from 0 before it reloads
        for (const int byte : {0x55, 0x00, 0xfe, 0x31}) {
            int got = -1, n = 0;
            bool stop = false;
            Time edge = -1;
            bool was = true;
            const Time start = r.sim.now();
            while (r.sim.now() < start + 22 * bit) {
                const auto place = static_cast<int>((r.sim.now() - start) / bit);
                r.hand->drive(Hand::P3, place == 0 ? false : place <= 8 ? byte >> (place - 1) & 1 : true, 0);
                r.run(kCycle);
                const bool is = r.hand->bit(Hand::P3 + 1);
                if (edge < 0 && was && !is)
                    edge = r.sim.now(), got = 0;
                was = is;
                if (edge >= 0 && n < 9 && r.sim.now() >= edge + bit / 2 * 3 + n * bit) {
                    n < 8 ? (void)(got |= is << n) : (void)(stop = is);
                    n++;
                }
            }
            CHECK(got == ((byte + 1) & 0xff) && stop);
        }
        r.quiet();
    }
    {
        // Timer 2 as the clock of mode 3: FFF6 gives 12 MHz / 32 / 10. P1.0 follows TI.
        Rig r("80c32", at(0, {0x75, 0xcb, 0xff, 0x75, 0xca, 0xf6, 0x75, 0xc8, 0x34, 0x75, 0x98, 0xc8, 0x75, 0x99, 0xaa, 0x80, 0xfe}));
        std::string line;
        const Time bit = 320 * kClock;
        while (r.hand->bit(Hand::P3 + 1) && r.sim.now() < 12 * kMs) // from 0 first
            r.run(kClock);
        for (int i = 0; i < 12; i++) {
            r.run(i ? bit : bit / 2);
            line += r.hand->bit(Hand::P3 + 1) ? '1' : '0';
        }
        CHECK(line == "001010101111"); // start, AA from below, the ninth bit, stop
        CHECK(r.reg("SCON") & 2);
        r.quiet();
    }
    {
        // Mode 0 shifts out A6 and then reads eight bits, one in each cycle.
        Rig r("80c32", at(0, {0x75, 0x99, 0xa6, 0x30, 0x99, 0xfd, 0x75, 0x98, 0x10, 0x30, 0x98, 0xfd, 0x85, 0x99, 0x30, 0x80, 0xfe}));
        std::string out;
        bool clock = true;
        int rising = 0;
        while (r.sim.now() < 80 * kCycle) {
            r.run(kClock);
            const bool c = r.hand->bit(Hand::P3 + 1);
            if (c && !clock && rising++ < 8)
                out += r.hand->bit(Hand::P3) ? '1' : '0';
            else if (c && !clock && rising < 16) // a 74HC165 puts the next bit out after the edge
                r.hand->drive(Hand::P3, 0x35 >> (rising - 8) & 1, 0);
            if (rising == 8 && c)
                r.hand->drive(Hand::P3, 0x35 & 1, 0);
            clock = c;
        }
        CHECK(out == "01100101");
        CHECK(rising == 16 && r.ram(0x30) == 0x35);
    }
}

// The 87C51 runs from its own EPROM without the bus, and goes outside above 4K.
void own_memory() {
    const std::string file = "mcs51_test.hex";
    // P0 = 3C; P2 = A5; LJMP 1000
    if (std::FILE *f = std::fopen(file.c_str(), "w")) {
        std::fputs(":0900000075803C75A0A5021000FA\n:00000001FF\n", f);
        std::fclose(f);
    }
    Rig r("87c51", at(0x1000, {0x75, 0x90, 0x77, 0x80, 0xfe}), file);
    r.memory->record = true;
    r.run(2 * kCycle);
    for (const Memory::Move &m : r.memory->moves)
        CHECK(m.pin == Memory::ALE);
    CHECK(r.until(0x1000) > 0);
    r.run(10 * kCycle);
    CHECK(r.reg("P1") == 0x77);
    CHECK(r.reg("P2") == 0xa5);
    r.quiet();
    std::remove(file.c_str());
}

// The Atmel chips: two data pointers, the watchdog, RAM that MOVX reaches inside, the PCA and X2.
void atmel() {
    {
        // MOV DPTR,#1234; AUXR1 = 1; MOV DPTR,#5678; AUXR1 = 0; MOV 30h,DP0L; MOV 31h,DP1L; MOV 32h,DP1H
        Rig r("at89s52", at(0, {0x90, 0x12, 0x34, 0x75, 0xa2, 0x01, 0x90, 0x56, 0x78, 0x75, 0xa2, 0x00, 0x85, 0x82, 0x30,
                                0x85, 0x84, 0x31, 0x85, 0x85, 0x32, 0x80, 0xfe}));
        CHECK(r.until(0x15) > 0);
        CHECK(r.ram(0x30) == 0x34 && r.ram(0x31) == 0x78 && r.ram(0x32) == 0x56);
        r.quiet();
    }
    {
        // The watchdog, once WDTRST has had 1E and E1, resets the chip after 16384 cycles.
        Rig r("at89s52", at(0, {0x00, 0x75, 0xa6, 0x1e, 0x75, 0xa6, 0xe1, 0x80, 0xfe}));
        CHECK(r.until(7) > 0);
        const Time t = r.until(0, 100 * kMs);
        CHECK(cycles(t) > 16380 && cycles(t) < 16400);
        r.quiet();
    }
    {
        // The AT89C52 has none.
        Rig r("at89c52", at(0, {0x75, 0xa6, 0x1e, 0x80, 0xfe}));
        r.until(3);
        CHECK(r.count("no-register") == 1);
    }
    {
        // MOVX to 0010h stays inside, to 0200h goes out; then it reads 0010h back.
        Rig r("at89c51rc2", at(0, {0x90, 0x00, 0x10, 0x74, 0x5a, 0xf0, 0x90, 0x02, 0x00, 0x74, 0x77, 0xf0, 0x90, 0x00, 0x10, 0xe4,
                                   0xe0, 0xf5, 0x30, 0x80, 0xfe}));
        CHECK(r.until(0x13) > 0);
        CHECK(r.memory->data[0x10] == 0 && r.memory->data[0x200] == 0x77);
        CHECK(r.ram(0x30) == 0x5a && r.chip->memories()[2].bytes[0x10] == 0x5a);
        r.quiet();
    }
    {
        // PWM at CEX0 (P1.3): 256 cycles, high from 40h on.
        Rig r("at89c51rc2", at(0, {0x75, 0xea, 0x40, 0x75, 0xfa, 0x40, 0x75, 0xda, 0x42, 0xd2, 0xde, 0x80, 0xfe}));
        CHECK(cycles(period(r, Hand::P1 + 3, 4)) == 256);
        int high = 0;
        for (int i = 0; i < 1024; i++)
            r.run(kCycle), high += r.hand->bit(Hand::P1 + 3);
        CHECK(high == 4 * 192);
        r.quiet();
    }
    {
        // A match of module 0 at 0100h calls 33h, where 30h is counted.
        Rig r("at89c51rc2", [&](Bytes &c) {
            at(0, {0x02, 0x00, 0x40})(c), at(0x33, {0x05, 0x30, 0xc2, 0xd8, 0x32})(c);
            at(0x40, {0x75, 0x30, 0x00, 0x75, 0xea, 0x00, 0x75, 0xfa, 0x01, 0x75, 0xda, 0x49, 0x75, 0xa8, 0xc0, 0xd2, 0xde, 0x80, 0xfe})(c);
        });
        CHECK(r.until(0x51) > 0);
        const Time t = r.until(0x33);
        CHECK(cycles(t) > 250 && cycles(t) < 262);
        r.run(300 * kCycle);
        CHECK(r.ram(0x30) == 1);
        r.quiet();
    }
    {
        // X2: timer 0 in mode 2 reloads 9C, now in 50 cycles of 12 MHz; the routine inverts P1.0.
        Bytes main{0x75, 0x8f, 0x01, 0x75, 0x89, 0x02, 0x75, 0x8c, 0x9c, 0x75, 0x8a, 0x9c, 0x75, 0xa8, 0x82, 0xd2, 0x8c, 0x80, 0xfe};
        Rig r("at89c51rc2", [&](Bytes &c) {
            at(0, {0x80, 0x1e})(c), at(0x0b, {0xb2, 0x90, 0x32})(c), at(0x20, main)(c);
        });
        CHECK(cycles(period(r, Hand::P1, 10)) == 100);
        r.quiet();
    }
}

} // namespace

int main(int argc, char **argv) {
    Library l;
    l.scan(argc > 1 ? argv[1] : "build/modules");
    lib = &l;
    const std::pair<const char *, void (*)()> tests[] = {
        {"instructions", instructions}, {"arithmetic", arithmetic}, {"bus", bus_timing}, {"timers", timers},
        {"interrupts", interrupts},     {"ports", ports}, {"exchange", exchange}, {"power", power},    {"serial", serial},
        {"own-memory", own_memory}, {"atmel", atmel}};
    for (const auto &[name, test] : tests)
        if (argc < 3 || std::string(argv[2]) == name) {
            std::printf("%s\n", name);
            test();
        }
    std::printf(failures ? "%d failures\n" : "mcs51 ok\n", failures);
    return failures != 0;
}
