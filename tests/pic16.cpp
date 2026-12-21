// The PIC16F873: instructions, then its ports, timers, serial ports, converter, memories and sleep. Programs are
// written with a tiny assembler: one function for an instruction. SPDX-License-Identifier: AGPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "circuit.h"

using namespace theseus;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))
#define EQUAL(a, b) equal(__LINE__, #a, a, b)
void equal(int line, const char *what, long a, long b) {
    if (a != b)
        failures++, std::printf("line %d: %s is %ld (%lx), not %ld (%lx)\n", line, what, a, a, b, b);
}

#define NEARLY(a, b, by) nearly(__LINE__, #a, static_cast<double>(a), b, by)
void nearly(int line, const char *what, double a, double b, double by) {
    if (!(std::abs(a - b) <= by))
        failures++, std::printf("line %d: %s is %g, not %g\n", line, what, a, b);
}

Library *lib;
constexpr Time kCycle = kUs; // at 4 MHz
using Words = std::vector<int>;
Words operator+(Words a, const Words &b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

enum { W = 0, F = 1 };
int movlw(int k) { return 0x3000 | k; }
int retlw(int k) { return 0x3400 | k; }
int iorlw(int k) { return 0x3800 | k; }
int andlw(int k) { return 0x3900 | k; }
int xorlw(int k) { return 0x3a00 | k; }
int sublw(int k) { return 0x3c00 | k; }
int addlw(int k) { return 0x3e00 | k; }
int file(int op, int f, int d) { return op << 8 | d << 7 | (f & 0x7f); }
int movwf(int f) { return file(0, f, 1); }
int clrf(int f) { return file(1, f, 1); }
int subwf(int f, int d) { return file(2, f, d); }
int decf(int f, int d) { return file(3, f, d); }
int iorwf(int f, int d) { return file(4, f, d); }
int andwf(int f, int d) { return file(5, f, d); }
int xorwf(int f, int d) { return file(6, f, d); }
int addwf(int f, int d) { return file(7, f, d); }
int movf(int f, int d) { return file(8, f, d); }
int comf(int f, int d) { return file(9, f, d); }
int incf(int f, int d) { return file(10, f, d); }
int decfsz(int f, int d) { return file(11, f, d); }
int rrf(int f, int d) { return file(12, f, d); }
int rlf(int f, int d) { return file(13, f, d); }
int swapf(int f, int d) { return file(14, f, d); }
int incfsz(int f, int d) { return file(15, f, d); }
int bcf(int f, int b) { return 0x1000 | b << 7 | (f & 0x7f); }
int bsf(int f, int b) { return 0x1400 | b << 7 | (f & 0x7f); }
int btfsc(int f, int b) { return 0x1800 | b << 7 | (f & 0x7f); }
int btfss(int f, int b) { return 0x1c00 | b << 7 | (f & 0x7f); }
int call(int a) { return 0x2000 | (a & 0x7ff); }
int go(int a) { return 0x2800 | (a & 0x7ff); }
constexpr int kNop = 0, kReturn = 8, kRetfie = 9, kClrw = 0x100, kSleep = 0x63, kClrwdt = 0x64;
const Words kBank1{0x1683, 0x1303}, kBank0{0x1283, 0x1303}, kBank2{0x1283, 0x1703}, kBank3{0x1683, 0x1703};
// Puts a value into a register, with the bank.
Words put(int a, int v) {
    static const Words *banks[] = {&kBank0, &kBank1, &kBank2, &kBank3};
    return *banks[a >> 7] + Words{movlw(v), movwf(a)} + kBank0;
}
Words fetch(int a) {
    static const Words *banks[] = {&kBank0, &kBank1, &kBank2, &kBank3};
    return *banks[a >> 7] + Words{movf(a, W)} + kBank0;
}
// Waits until a bit of a register in bank 0 is set, or clear.
Words until_set(int at, int f, int b) { return {btfss(f, b), go(at)}; }

constexpr int kPlain = 0x3f3a; // HS oscillator, nothing else

struct Hand : Module {
    void start() override {}
    using Module::bit;
    using Module::drive;
    using Module::in;
};

struct Setup {
    int config = kPlain;
    theseus::Json params = theseus::Json::object();
    theseus::Json more = theseus::Json::object(); // components
    theseus::Json nets = theseus::Json::object(); // more members
    std::vector<std::pair<int, Words>> places = {}; // code somewhere else
    std::vector<int> eeprom = {};
    const char *clock = "4000000";
    bool reset = false; // MCLR is a pin of the hand
    Corner corner = Corner::Typ;
    const char *module = "pic16f873";
};

struct Rig {
    Simulator sim;
    Hand *hand;
    Module *chip;
    CpuDebug *cpu;
    const ModuleInfo &info;

    explicit Rig(const Words &program, const Setup &s = {}) : sim({.corner = s.corner}), info(lib->info(s.module)) {
        std::vector<std::uint8_t> image(0x4300, 0xff);
        auto store = [&](int a, int v) { image[2 * a] = v & 255, image[2 * a + 1] = v >> 8; };
        for (std::size_t i = 0; i < program.size(); i++)
            store(static_cast<int>(i), program[i]);
        for (const auto &[a, words] : s.places)
            for (std::size_t i = 0; i < words.size(); i++)
                store(a + static_cast<int>(i), words[i]);
        for (std::size_t i = 0; i < s.eeprom.size(); i++)
            store(0x2100 + static_cast<int>(i), s.eeprom[i]);
        store(0x2007, s.config);
        std::ofstream("pic16-test.bin", std::ios::binary).write(reinterpret_cast<const char *>(image.data()), image.size());

        theseus::Json params = s.params;
        params["image"] = "pic16-test.bin";
        theseus::Json c{{"theseus", 1}};
        c["components"] = {{"B", {{"module", "battery"}, {"params", {{"volts", "5"}}}}}, {"G", {{"module", "gnd"}}},
                           {"U1", {{"module", s.module}, {"params", params}}}};
        c["components"].update(s.more);
        c["nets"] = {{"VCC", {"B.+", "U1.VDD"}}, {"GND", {"B.-", "G.1"}}};
        for (const PinInfo &p : info.pins)
            if (p.type == "ground")
                c["nets"]["GND"].push_back("U1." + p.name);
        for (const PinInfo &p : info.pins)
            if (p.type != "power" && p.type != "ground")
                c["nets"][p.name == "MCLR" && !s.reset ? "VCC" : p.name].push_back("U1." + p.name);
        if (s.clock) {
            c["components"]["X"] = {{"module", "clock"}, {"params", {{"frequency", s.clock}}}};
            c["nets"]["OSC1"].push_back("X.OUT");
        }
        for (const auto &[net, members] : s.nets.items())
            for (const auto &m : members)
                c["nets"][net].push_back(m);
        for (const Warning &w : load_circuit(c, "", *lib, {}, sim))
            if (w.code != "floating-input") // the hand comes later
                failures++, std::printf("%s: %s %s\n", w.source.c_str(), w.code.c_str(), w.message.c_str());
        auto own = std::make_unique<Hand>();
        hand = own.get();
        const int id = sim.add_module("HAND", std::move(own), static_cast<int>(info.pins.size()));
        for (std::size_t i = 0; i < info.pins.size(); i++) {
            const std::string &n = info.pins[i].name;
            if (n[0] == 'R' || (n == "MCLR" && s.reset))
                sim.connect(id, static_cast<int>(i), sim.find_net(n));
        }
        chip = &sim.module(sim.find_module("U1"));
        cpu = chip->debug();
        sim.start();
        if (s.reset)
            set("MCLR", false);
    }
    void run(Time t) { sim.run_until(sim.now() + t); }
    void set(const std::string &pin, bool v) { hand->drive(info.find_pin(pin), v, 0); }
    void open(const std::string &pin) { hand->drive(info.find_pin(pin), Level::Z, 0); }
    char at(const std::string &pin) {
        const Level l = hand->in(info.find_pin(pin));
        return l == Level::Low ? '0' : l == Level::High ? '1' : l == Level::Z ? 'z' : 'x';
    }
    int port(const std::string &name, int n = 8) {
        int v = 0;
        for (int i = 0; i < n; i++)
            v |= (at(name + std::to_string(i)) == '1') << i;
        return v;
    }
    int reg(const std::string &name) {
        for (const RegisterView &r : cpu->registers())
            if (r.name == name)
                return static_cast<int>(r.value);
        return -1;
    }
    std::uint8_t &ram(int a) { return chip->memories()[1].bytes[(a & 0x80 ? 96 : 0) + (a & 0x7f) - 0x20]; }
    std::uint8_t &eeprom(int a) { return chip->memories()[0].bytes[a]; }
    // Runs until the program fetches from an address; the time that took, or -1.
    Time until(int address, Time limit = 100 * kMs) {
        const Time from = sim.now();
        while (sim.now() < from + limit) {
            const auto n = cpu->instructions();
            while (cpu->instructions() == n && sim.now() < from + limit)
                sim.run_until(sim.now() + kCycle / 4);
            if (static_cast<int>(cpu->pc()) == address)
                return sim.now() - from;
        }
        return -1;
    }
    // The time until a pin has a level, looked at every 50 ns.
    Time wait(const std::string &pin, char level, Time limit = 50 * kMs) {
        const Time from = sim.now();
        while (sim.now() < from + limit) {
            if (at(pin) == level)
                return sim.now() - from;
            run(50 * kNs);
        }
        return -1;
    }
    int count(const std::string &code) {
        int n = 0;
        for (const Warning &w : sim.warnings())
            n += w.code == code;
        return n;
    }
    void quiet(int line) {
        for (const Warning &w : sim.warnings())
            failures++, std::printf("line %d: %s %s\n", line, w.code.c_str(), w.message.c_str());
    }
};
#define QUIET(r) (r).quiet(__LINE__)

// ---- instructions

enum { C = 1, DC = 2, Z = 4 };

void instructions() {
    struct Case {
        const char *name;
        int op, w, v, flags;        // W, the register 20h and the flags before
        int w_after, v_after, flags_after;
    };
    const Case cases[] = {
        {"ADDLW", addlw(0x15), 0x10, 0, 7, 0x25, 0, 0}, // examples of the datasheet where it has numbers
        {"ADDLW", addlw(0xf8), 0x08, 0, 0, 0, 0, Z | C | DC},
        {"ADDWF", addwf(0x20, W), 0x17, 0xc2, 7, 0xd9, 0xc2, 0},
        {"ADDWF", addwf(0x20, F), 0x99, 0x77, 4, 0x99, 0x10, C | DC},
        {"ANDLW", andlw(0x5f), 0xa3, 0, Z | C, 0x03, 0, C},
        {"ANDWF", andwf(0x20, F), 0x17, 0xc2, 0, 0x17, 0x02, 0},
        {"ANDWF", andwf(0x20, W), 0x0f, 0xf0, DC, 0, 0xf0, Z | DC},
        {"CLRF", clrf(0x20), 1, 0x5a, C, 1, 0, Z | C},
        {"CLRW", kClrw, 0x5a, 1, 0, 0, 1, Z},
        {"COMF", comf(0x20, W), 0, 0x13, Z, 0xec, 0x13, 0},
        {"COMF", comf(0x20, F), 9, 0xff, 0, 9, 0, Z},
        {"DECF", decf(0x20, F), 9, 1, C, 9, 0, Z | C},
        {"DECF", decf(0x20, W), 9, 0, Z, 0xff, 0, 0},
        {"INCF", incf(0x20, F), 9, 0xff, 0, 9, 0, Z},
        {"INCF", incf(0x20, W), 9, 0x0f, 7, 0x10, 0x0f, C | DC},
        {"IORLW", iorlw(0x35), 0x9a, 0, Z, 0xbf, 0, 0},
        {"IORWF", iorwf(0x20, W), 0x91, 0x13, 0, 0x93, 0x13, 0},
        {"MOVLW", movlw(0x5a), 0, 0, 7, 0x5a, 0, 7},
        {"MOVF", movf(0x20, W), 5, 0, 0, 0, 0, Z},
        {"MOVF", movf(0x20, F), 5, 0x80, Z | C, 5, 0x80, C},
        {"MOVWF", movwf(0x20), 0x4f, 0xff, 5, 0x4f, 0x4f, 5},
        {"RLF", rlf(0x20, W), 0, 0xe6, 0, 0xcc, 0xe6, C},
        {"RLF", rlf(0x20, F), 0, 0x40, C | Z, 0, 0x81, Z},
        {"RRF", rrf(0x20, W), 0, 0xe6, C, 0xf3, 0xe6, 0},
        {"RRF", rrf(0x20, F), 0, 0x01, 0, 0, 0, C},
        {"SUBLW", sublw(2), 1, 0, 0, 1, 0, C | DC},
        {"SUBLW", sublw(2), 2, 0, 0, 0, 0, C | DC | Z},
        {"SUBLW", sublw(2), 3, 0, 7, 0xff, 0, 0},
        {"SUBWF", subwf(0x20, F), 2, 3, 0, 2, 1, C | DC},
        {"SUBWF", subwf(0x20, W), 2, 0x11, 0, 0x0f, 0x11, C},
        {"SUBWF", subwf(0x20, F), 2, 1, 7, 2, 0xff, 0},
        {"SWAPF", swapf(0x20, W), 0, 0xa5, 5, 0x5a, 0xa5, 5},
        {"XORLW", xorlw(0xaf), 0xb5, 0, 0, 0x1a, 0, 0},
        {"XORWF", xorwf(0x20, F), 0xb5, 0xaf, 0, 0xb5, 0x1a, 0},
        {"BCF", bcf(0x20, 7), 0, 0xc7, 0, 0, 0x47, 0},
        {"BSF", bsf(0x20, 7), 0, 0x0a, 0, 0, 0x8a, 0},
    };
    for (const Case &c : cases) {
        Words p = put(0x20, c.v) + Words{movlw(c.flags), movwf(3), movlw(c.w), c.op};
        const int end = static_cast<int>(p.size());
        Rig r(p + Words{go(end)});
        const bool there = r.until(end) >= 0;
        if (!there || r.reg("W") != c.w_after || r.ram(0x20) != c.v_after || (r.reg("STATUS") & 7) != c.flags_after) {
            failures++;
            std::printf("%s: W %02x, register %02x, flags %x\n", c.name, r.reg("W"), r.ram(0x20), r.reg("STATUS") & 7);
        }
        QUIET(r);
    }
    { // CLRF STATUS leaves 000u u1uu
        Rig r({movlw(0x83), movwf(3), clrf(3), go(3)});
        r.until(3);
        EQUAL(r.reg("STATUS"), 0x18 | Z | C | DC);
    }
    { // with W as destination, a sum that reads STATUS keeps all its bits (STATUS is 0001 1001 here)
        Rig r({movlw(C), movwf(3), movlw(6), addwf(3, W), go(4)});
        r.until(4);
        EQUAL(r.reg("W"), 0x1f);
        EQUAL(r.reg("STATUS") & 7, 0);
    }
    { // skips, with and without a jump, and their cycles
        Rig r(put(0x20, 1) + put(0x21, 0xff) +
              Words{decfsz(0x20, F), go(0), decfsz(0x20, F), go(18), go(0), kNop, incfsz(0x21, W), go(0), btfsc(0x20, 0), btfss(0x20, 1), go(0), go(23)});
        // put() has six words: the skips begin at 12.
        r.until(12);
        const Time t = r.sim.now();
        EQUAL(r.until(14) / kCycle, 2);
        EQUAL(r.until(15) / kCycle, 1);
        EQUAL(r.until(18) / kCycle, 2);
        EQUAL(r.until(20) / kCycle, 2);
        EQUAL(r.until(21) / kCycle, 1);
        EQUAL(r.until(23) / kCycle, 2);
        CHECK(r.sim.now() - t == 10 * kCycle);
        EQUAL(r.ram(0x20), 0xff);
    }
    { // calls, a table, the pages, and indirect access to the second bank
        const Words main = Words{call(0x20), movwf(0x30), movlw(0xa5), movwf(4), movlw(0x3c), movwf(0), bsf(10, 3), call(0x10)} +
                           Words{bcf(10, 3), go(9)};
        Rig r(main, {.places = {{0x20, {movlw(2), addwf(2, F), retlw(1), retlw(2), retlw(3), retlw(4)}},
                                {0x810, {movlw(0x77), movwf(0x31), kReturn}}}});
        r.until(9);
        EQUAL(r.ram(0x30), 3);
        EQUAL(r.ram(0xa5), 0x3c);
        EQUAL(r.ram(0x31), 0x77);
        QUIET(r);
    }
    { // nine calls inside each other are one too many
        Words p;
        for (int i = 0; i < 9; i++)
            p.push_back(call(i + 1));
        Rig r(p + Words{go(9)});
        r.until(9);
        EQUAL(r.count("stack"), 1);
    }
}

// ---- ports and reset

void ports() {
    {
        Rig r(put(0x9f, 6) + put(0x85, 0) + put(0x86, 0x0f) + put(0x87, 0) + put(5, 0x3a) + put(6, 0xa5) + put(7, 0x3c) +
              Words{movf(6, W), movwf(0x20), bsf(7, 0), go(45)});
        for (int i = 0; i < 4; i++)
            r.set("RB" + std::to_string(i), i & 1);
        r.until(45);
        r.run(3 * kCycle);
        CHECK(r.at("RA4") == 'z'); // an open drain never drives high
        EQUAL(r.port("RA", 4), 0x0a);
        CHECK(r.at("RA5") == '1');
        EQUAL(r.ram(0x20), 0xaa);
        EQUAL(r.port("RC"), 0x3d);
        QUIET(r);
    }
    { // inputs after a reset: port A reads zero where it is analog; pull-ups only when asked
        Rig r(Words{movf(5, W), movwf(0x20)} + put(0x9f, 6) + fetch(5) + Words{movwf(0x21)} + put(0x81, 0x7f) + Words{kNop} + fetch(6) +
              Words{movwf(0x22), go(29)}, {.reset = true});
        for (int i = 0; i < 6; i++)
            r.set("RA" + std::to_string(i), true);
        r.run(10 * kCycle);
        CHECK(r.at("RB0") == 'z');
        r.set("MCLR", true);
        r.until(29);
        EQUAL(r.ram(0x20), 0x10);
        EQUAL(r.ram(0x21), 0x3f);
        EQUAL(r.ram(0x22), 0xff);
        r.set("MCLR", false);
        r.run(10 * kCycle);
        CHECK(r.at("RB0") == 'z');
        QUIET(r);
    }
    { // low-voltage programming keeps RB3 an input
        Rig r(put(0x86, 0) + put(6, 0xff) + Words{go(12)}, {.config = kPlain | 0x80});
        r.until(12);
        CHECK(r.at("RB3") == 'z' && r.at("RB2") == '1');
        EQUAL(r.count("low-voltage-programming"), 1);
    }
    { // the power-up timer, then 1024 clocks
        Rig r({go(0)}, {.config = kPlain & ~8});
        const double t = static_cast<double>(r.until(0, 200 * kMs)) / kMs;
        CHECK(t > 72.2 && t < 72.3);
    }
}

// ---- timers

void timers() {
    { // Timer 0: reads after a write, see figure 5-2 of the datasheet
        Rig r(put(0x81, 0x88) + Words{movlw(0x10), movwf(1), movf(1, W), movf(1, W), movf(1, W), movf(1, W), movf(1, W), go(13)});
        int seen[5];
        r.until(8);
        for (int &s : seen)
            r.until(static_cast<int>(r.cpu->pc()) + 1), s = r.reg("W");
        EQUAL(seen[0], 0x10), EQUAL(seen[2], 0x10), EQUAL(seen[3], 0x11), EQUAL(seen[4], 0x12);
    }
    { // its interrupt, every 256 * 4 cycles; the answer toggles RB0
        const Words isr{bcf(11, 2), movlw(1), xorwf(6, F), kRetfie};
        Rig r(Words{go(8), 0, 0, 0} + isr + put(0x81, 0x81) + put(0x86, 0xfe) + put(11, 0xa0) + Words{go(26)});
        r.wait("RB0", '1'), r.wait("RB0", '0');
        const Time t = r.wait("RB0", '1');
        NEARLY(static_cast<double>(t) / kUs, 1024, 1.1);
        QUIET(r);
    }
    { // counting at RA4 with falling edges
        Rig r(put(0x81, 0xf8) + Words{clrf(1), go(7)});
        r.set("RA4", true);
        r.until(7), r.run(5 * kCycle);
        for (int i = 0; i < 5; i++)
            r.set("RA4", false), r.run(2 * kUs), r.set("RA4", true), r.run(2 * kUs);
        EQUAL(r.reg("TMR0"), 5);
    }
    { // Timer 1 with CCP1 in the special event mode: 1000 cycles from match to match
        const Words isr{bcf(12, 2), movlw(1), xorwf(6, F), kRetfie};
        Rig r(Words{go(8), 0, 0, 0} + isr + put(0x86, 0xfe) + put(0x8c, 4) + put(0x15, 999 & 255) + put(0x16, 999 >> 8) +
              put(0x17, 11) + put(14, 0) + put(15, 0) + put(0x10, 1) + put(11, 0xc0) + Words{go(62)});
        r.wait("RB0", '1'), r.wait("RB0", '0');
        const Time t = r.wait("RB0", '1');
        NEARLY(static_cast<double>(t) / kUs, 1000, 1.1);
        QUIET(r);
    }
    { // PWM at RC2: PR2 = 99, 10 bits of duty = 123 of 400 clocks
        Rig r(put(0x92, 99) + put(0x15, 123 >> 2) + put(0x17, 0x0c | (123 & 3) << 4) + put(0x87, 0xfb) + put(0x12, 4) + Words{go(30)});
        r.wait("RC2", '1'), r.wait("RC2", '0');
        const Time low = r.wait("RC2", '1'), high = r.wait("RC2", '0');
        NEARLY(static_cast<double>(low + high) / kUs, 100, 0.11);
        NEARLY(static_cast<double>(high) / kUs, 30.75, 0.06);
        QUIET(r);
    }
    { // capture at RC2: a pulse of 300 us between a rising and a falling edge
        const Words first = put(0x17, 5) + put(0x10, 1);
        const int at = static_cast<int>(first.size());
        Rig r(first + until_set(at, 12, 2) + Words{movf(0x15, W), movwf(0x20), movf(0x16, W), movwf(0x21)} + put(0x17, 4) +
              Words{bcf(12, 2), btfss(12, 2), go(at + 13), movf(0x20, W), subwf(0x15, W), movwf(0x22), movf(0x16, W), movwf(0x23), go(at + 20)});
        r.set("RC2", false), r.run(400 * kUs);
        r.set("RC2", true), r.run(300 * kUs);
        r.set("RC2", false);
        r.until(at + 20);
        EQUAL(r.ram(0x22), 300 & 255);
        QUIET(r);
    }
}

// ---- interrupts and sleep

void sleeping() {
    { // INT: between three and four cycles from the edge to the first instruction at 4
        for (int part = 0; part < 4; part++) {
            Rig r(Words{go(8), 0, 0, 0, go(4), 0, 0, 0} + put(11, 0x90) + Words{kNop, go(14)});
            r.set("RB0", false);
            r.until(14), r.run(7 * kCycle + part * kCycle / 4 + 10 * kNs);
            r.set("RB0", true);
            const double t = static_cast<double>(r.until(4)) / kCycle;
            if (t < 2.9 || t > 4.1)
                failures++, std::printf("latency of %.2f cycles\n", t);
        }
    }
    { // a change at RB4..RB7 wakes it; without GIE it goes on after SLEEP
        Rig r(Words{movf(6, W)} + put(11, 8) + Words{kSleep, incf(0x20, F), go(9)});
        for (int i = 4; i < 8; i++)
            r.set("RB" + std::to_string(i), true);
        r.until(7), r.run(100 * kUs);
        const auto n = r.cpu->instructions();
        r.run(10 * kMs);
        CHECK(r.cpu->instructions() == n);
        EQUAL(r.reg("STATUS") & 0x18, 0x10);
        r.set("RB5", false);
        const Time t = r.until(8);
        CHECK(t > 256 * kUs && t < 260 * kUs); // 1024 clocks
        CHECK(r.reg("INTCON") & 1);
        QUIET(r);
    }
    { // the watchdog wakes it after 18 ms, and resets it when it runs without end
        Rig r(Words{btfss(3, 4), go(0x40)} + put(0x81, 0x88) + Words{kSleep, btfsc(3, 4), go(9), bsf(0x20, 0), bsf(3, 4), go(13)},
              {.config = kPlain | 4, .places = {{0x40, {go(0x40)}}}});
        const double t = static_cast<double>(r.until(9)) / kMs;
        CHECK(t > 18 && t < 18.6);
        EQUAL(r.reg("STATUS") & 0x18, 0);
        const double again = static_cast<double>(r.until(0x40)) / kMs;
        NEARLY(again, 17.75, 0.05); // counted since it woke
        EQUAL(r.reg("STATUS") & 0x18, 8);
        QUIET(r);
    }
}

// ---- memories

Words unlock() { return {movlw(0x55), movwf(0x18d), movlw(0xaa), movwf(0x18d), bsf(0x18c, 1)}; }

void memories() {
    { // the EEPROM: from the HEX file, a write that takes 4 ms, a reading
        const Words write = put(0x10d, 5) + put(0x10c, 0x9c) + kBank3 + Words{bcf(0x18c, 7), bsf(0x18c, 2)} + unlock();
        const int loop = static_cast<int>(write.size());
        const Words rest = Words{btfsc(0x18c, 1), go(loop)} + put(0x10d, 2) + kBank3 + Words{bsf(0x18c, 0)} + fetch(0x10c) +
                           Words{movwf(0x20)};
        const int end = loop + static_cast<int>(rest.size());
        Rig r(write + rest + Words{go(end)}, {.eeprom = {10, 11, 12, 13}});
        EQUAL(r.eeprom(1), 11);
        r.until(loop);
        const double t = static_cast<double>(r.until(loop + 2)) / kMs;
        CHECK(t > 3.9 && t < 4.1);
        r.until(end);
        EQUAL(r.eeprom(5), 0x9c);
        EQUAL(r.ram(0x20), 12);
        QUIET(r);
    }
    for (const char *type : {"16F873A", "16F873"}) { // flash: four words for the A type, one for the other
        const bool block = type[6] == 'A';
        Words p = put(0x10f, 3);
        for (int i = block ? 0 : 3; i < 4; i++)
            p = p + put(0x10d, i) + put(0x10c, 0x40 + i) + put(0x10e, 0x34) + kBank3 + Words{bsf(0x18c, 7), bsf(0x18c, 2)} + unlock() +
                Words{kNop, kNop} + kBank0;
        p = p + kBank3 + Words{bsf(0x18c, 0), kNop, kNop} + fetch(0x10e) + Words{movwf(0x21), bsf(10, 0), bsf(10, 1), call(0x303), movwf(0x20)};
        const int end = static_cast<int>(p.size());
        Rig r(p + Words{go(end)}, {.params = {{"type", type}}, .places = {{0x300, {0, 0, 0, 0}}}});
        const Time t = r.until(end);
        CHECK(t > 4 * kMs && t < 5 * kMs);
        EQUAL(r.ram(0x20), 0x43);
        EQUAL(r.ram(0x21), 0x34);
        QUIET(r);
    }
}

// ---- the 16F84A

void small() {
    const Setup s{.module = "pic16f84a"};
    auto ram = [](Rig &r, int a) { return r.chip->memories()[1].bytes[(a & 0x7f) - 0x0c]; };
    { // RAM from 0Ch, the same in both banks; nothing above 4Fh; port A has five bits
        const Words p = put(0x0c, 0x5a) + fetch(0x8c) + Words{movwf(0x0d)} + put(0x50, 0x77) + fetch(0x50) + Words{movwf(0x0e)} +
                        put(0x85, 0) + put(5, 0xef) + fetch(5) + Words{movwf(0x0f)};
        const int end = static_cast<int>(p.size());
        Rig r(p + Words{go(end)}, s);
        r.until(end);
        EQUAL(ram(r, 0x0d), 0x5a);
        EQUAL(ram(r, 0x0e), 0);
        EQUAL(ram(r, 0x0f), 0x0f);
        QUIET(r);
    }
    { // the EEPROM at 08h, 09h, 88h and 89h; EEIF is in EECON1 and EEIE in INTCON
        const Words isr = kBank1 + Words{bcf(0x88, 4)} + kBank0 + Words{incf(0x10, F), kRetfie};
        const Words write = Words{clrf(0x10)} + put(9, 3) + put(8, 0xa5) + kBank1 + Words{bsf(0x88, 2), movlw(0x55), movwf(0x89),
                            movlw(0xaa), movwf(0x89), bsf(0x88, 1)} + kBank0 + put(11, 0xc0);
        const int start = 4 + static_cast<int>(isr.size()), loop = start + static_cast<int>(write.size());
        const Words rest = Words{btfss(0x10, 0), go(loop)} + kBank1 + Words{bsf(0x88, 0)} + kBank0 + Words{movf(8, W), movwf(0x11)};
        const int end = loop + static_cast<int>(rest.size());
        Rig r(Words{go(start), 0, 0, 0} + isr + write + rest + Words{go(end)}, s);
        r.until(loop);
        const double t = static_cast<double>(r.until(loop + 2)) / kMs;
        CHECK(t > 3.9 && t < 4.2);
        r.until(end);
        EQUAL(r.eeprom(3), 0xa5);
        EQUAL(ram(r, 0x11), 0xa5);
        EQUAL(ram(r, 0x10), 1);
        EQUAL(r.chip->memories()[0].bytes.size(), 64);
        QUIET(r);
    }
    { // 1K words of flash: 402h is 002h
        Rig r(Words{go(0x402), kNop, movlw(0x42), movwf(0x12), go(4), go(4)}, s);
        r.until(4);
        EQUAL(ram(r, 0x12), 0x42);
        QUIET(r);
    }
}

// ---- analog inputs

void analog() {
    { // 1.8 V at RA1, right justified
        const Words go_on = put(0x9f, 0x80) + put(0x1f, 0x49) + Words{movlw(10), movwf(0x2f), decfsz(0x2f, F), go(14), bsf(0x1f, 2)};
        const Words rest = Words{btfsc(0x1f, 2), go(17)} + fetch(0x9e) + Words{movwf(0x20)} + fetch(0x1e) + Words{movwf(0x21)};
        const int end = static_cast<int>(go_on.size() + rest.size());
        Rig r(go_on + rest + Words{go(end)},
              {.more = {{"R1", {{"module", "resistor"}, {"params", {{"ohms", "3200"}}}}}, {"R2", {{"module", "resistor"}, {"params", {{"ohms", "1800"}}}}}},
               .nets = {{"VCC", {"R1.1"}}, {"RA1", {"R1.2", "R2.1"}}, {"GND", {"R2.2"}}}});
        r.until(end);
        EQUAL(r.ram(0x21) << 8 | r.ram(0x20), static_cast<int>(1.8 / 5 * 1024));
        CHECK(r.reg("PIR1") & 0x40);
        QUIET(r);
    }
    { // the comparators with the reference: 3.125 V against 1.8 V
        const Words p = put(0x9d, 0xac | 3) + put(0x9c, 6) + Words{kNop, kNop, kNop} + fetch(0x9c) + Words{movwf(0x20)};
        const int end = static_cast<int>(p.size());
        Rig r(p + Words{go(end)},
              {.more = {{"R1", {{"module", "resistor"}, {"params", {{"ohms", "3200"}}}}}, {"R2", {{"module", "resistor"}, {"params", {{"ohms", "1800"}}}}}},
               .nets = {{"VCC", {"R1.1"}}, {"RA0", {"R1.2", "R2.1"}}, {"GND", {"R2.2"}}}});
        r.set("RA1", true);
        r.until(end);
        EQUAL(r.ram(0x20) & 0xc0, 0x40);
    }
}

// ---- serial ports

void serial() {
    const theseus::Json wire = {{"R1", {{"module", "resistor"}, {"params", {{"ohms", "100"}}}}}};
    {
        const Words p = put(0x99, 25) + put(0x98, 0x24) + put(0x18, 0x90) + put(0x19, 0xa7) + put(0x19, 0x31);
        const int at = static_cast<int>(p.size());
        Rig r(p + until_set(at, 12, 5) + Words{movf(0x1a, W), movwf(0x20)} + until_set(at + 4, 12, 5) +
                  Words{movf(0x1a, W), movwf(0x21), go(at + 8)},
              {.more = wire, .nets = {{"RC6", {"R1.1"}}, {"RC7", {"R1.2"}}}});
        r.wait("RC6", '1');
        const Time start = r.wait("RC6", '0');
        CHECK(start >= 0);
        const double bit = static_cast<double>(r.wait("RC6", '1')) / kUs; // the start bit before a 1
        NEARLY(bit, 104, 0.2);
        r.until(at + 8);
        EQUAL(r.ram(0x20), 0xa7);
        EQUAL(r.ram(0x21), 0x31);
        EQUAL(r.reg("PIR1") & 0x20, 0);
        QUIET(r);
    }
    for (const int mode : {0x00, 0x10, 0x40, 0x50}) // SPI: the four kinds of clock, output joined to input
        for (const int speed : {0, 1}) {
            const Words p = put(0x87, 0xd7) + put(0x94, mode & 0x40) + put(0x14, 0x20 | (mode & 0x10) | speed) + put(0x13, 0x96);
            const int at = static_cast<int>(p.size());
            Rig r(p + until_set(at, 12, 3) + Words{movf(0x13, W), movwf(0x20), go(at + 4)},
                  {.more = wire, .nets = {{"RC5", {"R1.1"}}, {"RC4", {"R1.2"}}}});
            r.until(at);
            const Time t = r.until(at + 4);
            CHECK(t < (speed ? 40 : 16) * kUs);
            EQUAL(r.ram(0x20), 0x96);
            CHECK(r.at("RC3") == (mode & 0x10 ? '1' : '0'));
            QUIET(r);
        }
    { // I2C: writes a byte into a 24C04, asks until it is done, reads it back
        Words p = put(0x93, 9) + put(0x14, 0x28);
        auto wait = [&] { const int at = static_cast<int>(p.size()); p = p + until_set(at, 12, 3) + Words{bcf(12, 3)}; };
        auto order = [&](int bit) { p = p + kBank1 + Words{bsf(0x91, bit)} + kBank0, wait(); };
        auto send = [&](int v) { p = p + Words{movlw(v), movwf(0x13)}, wait(); };
        order(0), send(0xa0), send(7), send(0x5e), order(2);
        const int again = static_cast<int>(p.size());
        order(0), send(0xa0);
        p = p + kBank1 + Words{btfss(0x91, 6)} + Words{0} + Words{bcf(3, 5)} + Words{go(again)};
        const int target = static_cast<int>(p.size());
        p[target - 3] = go(target);
        p = p + kBank0;
        send(7), order(1), send(0xa1), order(3);
        p = p + Words{movf(0x13, W), movwf(0x20)} + kBank1 + Words{bsf(0x91, 5)} + kBank0;
        order(4), order(2);
        const int end = static_cast<int>(p.size());
        const theseus::Json pull{{"module", "resistor"}, {"params", {{"ohms", "2200"}}}};
        Rig r(p + Words{go(end)}, {.more = {{"U2", {{"module", "24c04"}}}, {"R1", pull}, {"R2", pull}},
                                   .nets = {{"VCC", {"R1.1", "R2.1", "U2.VCC"}}, {"RC3", {"R1.2", "U2.SCL"}}, {"RC4", {"R2.2", "U2.SDA"}},
                                            {"GND", {"U2.GND", "U2.A1", "U2.A2", "U2.WP"}}}});
        r.wait("RC3", '0'), r.wait("RC3", '1'), r.wait("RC3", '0');
        r.wait("RC3", '1');
        const double t = static_cast<double>(r.wait("RC3", '0') + r.wait("RC3", '1')) / kUs;
        if (std::abs(t - 10) > 0.4)
            failures++, std::printf("I2C clock period %.2f us\n", t);
        CHECK(r.until(end) > 0);
        EQUAL(r.ram(0x20), 0x5e);
        QUIET(r);
    }
}

// ---- oscillators

void oscillators() {
    auto part = [](const char *module, const char *name, const char *value) {
        return theseus::Json{{"module", module}, {"params", {{name, value}}}};
    };
    { // a resistor and a capacitor
        Rig r(put(0x86, 0xfe) + Words{incf(6, F), go(6)},
              {.config = kPlain | 3, .more = {{"R1", part("resistor", "ohms", "10000")}, {"C1", part("capacitor", "farads", "100p")}},
               .nets = {{"VCC", {"R1.1"}}, {"OSC1", {"R1.2", "C1.1"}}, {"GND", {"C1.2"}}}, .clock = nullptr});
        r.run(200 * kUs);
        const auto n = r.cpu->instructions();
        r.run(2 * kMs);
        const double hertz = static_cast<double>(r.cpu->instructions() - n) / 2 * 3 * 4 / 2e-3; // INCF and GOTO: 3 cycles
        if (std::getenv("SHOW"))
            std::printf("RC oscillator: %.0f Hz\n", hertz);
        CHECK(hertz > 300e3 && hertz < 1.5e6);
        QUIET(r);
    }
    { // a crystal for the clock and a watch crystal at Timer 1
        Rig r(put(0x10, 0x0b) + Words{go(6)},
              {.more = {{"Y1", part("crystal", "frequency", "4000000")}, {"C1", part("capacitor", "farads", "22p")}, {"C2", part("capacitor", "farads", "22p")},
                        {"Y2", part("crystal", "frequency", "32768")}, {"C3", part("capacitor", "farads", "33p")}, {"C4", part("capacitor", "farads", "33p")}},
               .nets = {{"OSC1", {"Y1.1", "C1.1"}}, {"OSC2", {"Y1.2", "C2.1"}}, {"RC1", {"Y2.1", "C3.1"}}, {"RC0", {"Y2.2", "C4.1"}},
                        {"GND", {"C1.2", "C2.2", "C3.2", "C4.2"}}}, .clock = nullptr});
        r.until(6);
        const int before = r.reg("TMR1H") << 8 | r.reg("TMR1L");
        const auto n = r.cpu->instructions();
        r.run(20 * kMs);
        const int counted = ((r.reg("TMR1H") << 8 | r.reg("TMR1L")) - before) & 0xffff;
        NEARLY(counted, 655, 1);
        NEARLY(r.cpu->instructions() - n, 10000, 3);
        QUIET(r);
    }
}

// ---- the PIC18F4550, for what differs from the PIC16

// Runs PIC18 words from address 0 on a 4 MHz external clock, then gives STATUS.
int pic18_status(const Words &program) {
    std::string hex;
    auto record = [&](unsigned address, const std::vector<int> &bytes, int type = 0) {
        char line[80];
        unsigned sum = static_cast<unsigned>(bytes.size()) + (address >> 8 & 255) + (address & 255) + static_cast<unsigned>(type);
        std::snprintf(line, sizeof line, ":%02X%04X%02X", static_cast<unsigned>(bytes.size()), address & 0xffff, type);
        hex += line;
        for (int b : bytes) {
            std::snprintf(line, sizeof line, "%02X", b & 255);
            hex += line, sum += static_cast<unsigned>(b & 255);
        }
        std::snprintf(line, sizeof line, "%02X\n", (0x100 - (sum & 255)) & 255);
        hex += line;
    };
    std::vector<int> code;
    for (int w : program)
        code.push_back(w & 255), code.push_back(w >> 8);
    record(0, code);
    record(0, {0x00, 0x30}, 4); // the configuration at 300000h
    record(0, {0x00, 0x04, 0x01, 0x00, 0xff, 0x80, 0x81}); // EC with RA6 as port, no watchdog, MCLR on
    record(0, {}, 1);
    std::ofstream("pic18-test.hex") << hex;
    const ModuleInfo &info = lib->info("pic18f4550");
    theseus::Json c{{"theseus", 1}};
    c["components"] = {{"B", {{"module", "battery"}, {"params", {{"volts", "5"}}}}}, {"G", {{"module", "gnd"}}},
                       {"X", {{"module", "clock"}, {"params", {{"frequency", "4000000"}}}}},
                       {"U1", {{"module", "pic18f4550"}, {"params", {{"image", "pic18-test.hex"}}}}}};
    c["nets"] = {{"VCC", {"B.+", "U1.MCLR"}}, {"GND", {"B.-", "G.1"}}, {"OSC1", {"X.OUT", "U1.OSC1"}}};
    for (const PinInfo &p : info.pins)
        if (p.type == "power")
            c["nets"]["VCC"].push_back("U1." + p.name);
        else if (p.type == "ground")
            c["nets"]["GND"].push_back("U1." + p.name);
    Simulator sim({});
    load_circuit(c, "", *lib, {}, sim);
    sim.start();
    sim.run_until(100 * kUs);
    for (const RegisterView &r : sim.module(sim.find_module("U1")).debug()->registers())
        if (r.name == "STATUS")
            return static_cast<int>(r.value);
    return -1;
}

void pic18() {
    // Section 5.3.4: an instruction that sets flags does not write its result into STATUS. CLRF STATUS gives 000u u1uu.
    auto movlw = [](int k) { return 0x0e00 | k; };
    const int to_status = 0x6ed8, clrf_status = 0x6ad8, comf_status = 0x1ed8, bra_self = 0xd7ff;
    EQUAL(pic18_status({movlw(0x1b), to_status, clrf_status, bra_self}), 0x1f);
    EQUAL(pic18_status({movlw(0x03), to_status, comf_status, bra_self}), 0x13); // only N and Z change
    EQUAL(pic18_status({movlw(0x1b), to_status, bra_self}), 0x1b);              // MOVWF does write it
}

} // namespace

int main(int argc, char **argv) {
    Library l;
    l.scan(argc > 1 ? argv[1] : "build/modules");
    lib = &l;
    const std::pair<const char *, void (*)()> tests[] = {
        {"instructions", instructions}, {"ports", ports},   {"timers", timers}, {"sleeping", sleeping},
        {"memories", memories},         {"analog", analog}, {"serial", serial}, {"oscillators", oscillators},
        {"small", small},               {"pic18", pic18}};
    for (const auto &[name, test] : tests)
        if (argc < 3 || std::string(argv[2]) == name) {
            std::printf("%s\n", name);
            test();
        }
    std::printf(failures ? "%d failures\n" : "pic16 ok\n", failures);
    return failures != 0;
}
