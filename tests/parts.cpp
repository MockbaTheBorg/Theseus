// Analog and mixed circuits made of the parts in the drawers. SPDX-License-Identifier: AGPL-3.0-or-later
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>

#include "circuit.h"
#include "function.h"
#include "theseus/recorder.h"

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace theseus;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))
#define NEAR(x, want, part) near(__LINE__, #x, x, want, part)

Library *lib;
const bool show = std::getenv("SHOW");

void near(int line, const char *what, double is, double want, double part) {
    if (show)
        std::printf("    %-28s %.6g (%.6g)\n", what, is, want);
    if (!(std::abs(is - want) <= std::abs(want) * part)) {
        failures++;
        std::printf("line %d: %s is %g and not %g\n", line, what, is, want);
    }
}

// One part a line: "R1 resistor ohms=1k 1=VCC 2=OUT". Parameters have small letters, "pin=net" is the rest.
theseus::Json circuit(const std::string &text) {
    theseus::Json c{{"theseus", 1}, {"components", theseus::Json::object()}, {"nets", theseus::Json::object()}};
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream words(line);
        std::string ref, module, word;
        if (!(words >> ref >> module))
            continue;
        auto &part = c["components"][ref];
        part["module"] = module;
        while (words >> word) {
            const auto at = word.rfind('=');
            const std::string key = word.substr(0, at), value = word.substr(at + 1);
            const ModuleInfo &m = lib->modules().at(module);
            if (m.find_param(key) && m.find_pin(key) < 0)
                part["params"][key] = value;
            else
                c["nets"][value].push_back(ref + "." + key);
        }
    }
    return c;
}

struct Bench {
    Simulator sim;
    std::map<std::string, std::string> last;
    std::map<std::string, int> warned;
    explicit Bench(const std::string &text, Corner corner = Corner::Typ) : sim({.corner = corner}) {
        for (const Warning &w : load_circuit(circuit(text), "", *lib, {}, sim))
            warned[w.source + ":" + w.code]++;
        sim.on_emit = [this](int m, std::string_view, std::span<const std::uint8_t> b) {
            last[std::to_string(m)].assign(b.begin(), b.end());
        };
        sim.start();
    }
    void run(double seconds) { sim.run_until(sim.now() + static_cast<Time>(seconds * 1e12)); }
    double v(const char *net) { return sim.net_voltage(sim.find_net(net)); }
    Level level(const char *net) { return sim.net_level(sim.find_net(net)); }
    void input(const char *ref, const char *channel, const std::string &bytes) {
        sim.input(sim.find_module(ref), channel, {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
    }
    std::string look(const char *ref, double seconds) {
        input(ref, "look", "");
        run(seconds);
        input(ref, "look", "");
        run(1e-9);
        return last[std::to_string(sim.find_module(ref))];
    }
    ProbeReading read(const char *ref, double seconds) {
        const std::string s = look(ref, seconds);
        ProbeReading r{};
        if (s.size() == sizeof r)
            std::memcpy(&r, s.data(), sizeof r);
        return r;
    }
    int light(const char *ref, double seconds) {
        const std::string s = look(ref, seconds);
        return s.size() == 1 ? static_cast<unsigned char>(s[0]) : -1;
    }
    // How often a voltage rises through `level` in a second.
    double hertz(const char *net, double level, double seconds, int samples = 20000) {
        bool high = v(net) > level;
        double first = -1, newest = 0;
        int n = 0;
        for (int i = 0; i < samples; i++) {
            run(seconds / samples);
            const bool now = v(net) > level;
            if (now && !high) {
                newest = (i + 1) * seconds / samples;
                if (first < 0)
                    first = newest;
                else
                    n++;
            }
            high = now;
        }
        return n ? n / (newest - first) : 0;
    }
    bool told(const std::string &what) {
        for (const Warning &w : sim.warnings())
            warned[w.source + ":" + w.code]++;
        return warned.contains(what);
    }
    void quiet(int line, bool spare = false) {
        for (const Warning &w : sim.warnings())
            warned[w.source + ":" + w.code]++;
        for (const auto &[w, n] : warned) {
            if (w.ends_with(":floating-input") && spare)
                continue;
            failures++;
            std::printf("line %d: unexpected warning %s (%d times)\n", line, w.c_str(), n);
        }
    }
};
#define QUIET(b) b.quiet(__LINE__)
#define QUIET_BUT_SPARE_GATES(b) b.quiet(__LINE__, true)

const std::string k5V = "V vcc 1=VCC\nG gnd 1=GND\n";
const std::string k9V = "B battery volts=9 +=VCC -=GND\nG gnd 1=GND\n";

void dividers() {
    Bench b(k5V + R"(
        R1 resistor ohms=10k 1=VCC 2=MID
        R2 resistor ohms=10k 1=MID 2=GND
        R3 resistor ohms=1k 1=VCC 2=LOW
        R4 resistor ohms=150 1=LOW 2=GND
        R5 resistor ohms=22k 1=MID 2=FAR
        R6 resistor ohms=22k 1=FAR 2=GND
        VM voltmeter +=MID -=GND
        AM ammeter +=SUM -=GND
        R7 resistor ohms=1k 1=VCC 2=SUM
        U1 74hct04 VCC=VCC GND=GND 1A=LOW 1Y=Y 2A=MID 2Y=Y2 3A=GND 4A=GND 5A=GND 6A=GND
        U2 74ls00 VCC=VCC GND=GND 1A=PULL 1B=VCC 1Y=Y3 2A=GND 2B=GND 3A=GND 3B=GND 4A=GND 4B=GND
        R8 resistor ohms=1k 1=PULL 2=GND
        R9 resistor ohms=4k7 1=PULL 2=VCC)");
    b.run(1e-4);
    NEAR(b.v("MID"), 5 * 8.148 / 18.148, 0.002);
    NEAR(b.v("FAR"), 5 * 8.148 / 18.148 / 2, 0.002);
    NEAR(b.v("LOW"), 5 * 150 / 1150., 0.002);
    NEAR(b.read("VM", 1e-3).value, 5 * 8.148 / 18.148, 0.002);
    NEAR(b.read("AM", 1e-3).value, 5e-3, 0.002);
    CHECK(b.level("Y") == Level::High && b.level("Y2") == Level::Low);
    NEAR(b.v("PULL"), (5 / 4700. + 1.5 / 5500.) / (1 / 4700. + 1 / 1000. + 1 / 5500.), 0.02);
    b.run(0.01);
    CHECK(b.told("U2:weak-level"));
}

void transistors() {
    Bench blinker(k9V + R"(
        R1 resistor ohms=470 1=VCC 2=A1
        R2 resistor ohms=470 1=VCC 2=A2
        D1 led colour=red A=A1 K=C1
        D2 led colour=green A=A2 K=C2
        R3 resistor ohms=47k 1=VCC 2=B1
        R4 resistor ohms=47k 1=VCC 2=B2
        C1 electrolytic farads=1u +=C1 -=B2
        C2 electrolytic farads=1u +=C2 -=B1
        Q1 2n3904 C=C1 B=B1 E=GND
        Q2 2n3904 C=C2 B=B2 E=GND)");
    blinker.run(0.5);
    NEAR(blinker.hertz("C1", 4, 1), 1 / (2 * 0.592 * 47e3 * 1e-6), 0.06); // the bases only go to -6 V, where they conduct
    CHECK(blinker.light("D1", 0.2) > 100 && blinker.light("D2", 0.2) > 100);
    CHECK(!blinker.told("Q1:overload"));

    Bench ujt(R"(
        B battery volts=12 +=VCC -=GND
        G gnd 1=GND
        R1 resistor ohms=10k 1=VCC 2=E
        C1 capacitor farads=100n 1=E 2=GND
        R2 resistor ohms=330 1=VCC 2=B2
        R3 resistor ohms=47 1=B1 2=GND
        Q1 2n2646 E=E B1=B1 B2=B2)");
    ujt.run(0.01);
    NEAR(ujt.hertz("E", 5, 0.02), 1 / (10e3 * 100e-9 * std::log(1 / (1 - 0.65))), 0.2);

    // LEDs with a resistor inside, directly at a supply; a plain one there gets too much.
    Bench lamps(k5V + R"(
        B battery volts=12 +=P12 -=GND
        D1 led colour=red resistor=5V A=VCC K=GND
        D2 led colour=white resistor=12V A=P12 K=GND
        D3 led colour=white resistor=5V A=VCC K=GND)");
    lamps.run(0.01);
    CHECK(lamps.light("D1", 0.01) > 100 && lamps.light("D2", 0.01) > 100 && lamps.light("D3", 0.01) > 60);
    QUIET(lamps);
    Bench plain(k5V + R"(
        D1 led colour=red A=VCC K=GND)");
    plain.run(0.01);
    CHECK(plain.told("D1:overcurrent"));

    Bench fets(k5V + R"(
        X clock frequency=1k OUT=IN
        Q1 2n7000 G=IN D=LOAD S=GND
        R1 resistor ohms=220 1=VCC 2=A
        D1 led A=A K=LOAD
        Q2 bs250 G=IN S=VCC D=TOP
        R2 resistor ohms=1k 1=TOP 2=GND)");
    fets.run(0.0002);
    CHECK(fets.v("LOAD") > 3 && fets.v("TOP") > 4.8);
    fets.run(0.0005);
    CHECK(fets.v("LOAD") < 0.2 && fets.v("TOP") < 0.1);
    CHECK(fets.light("D1", 0.01) > 100);
    QUIET(fets);
}

void timers() {
    Bench t(k5V + R"(
        U1 ne555 VCC=VCC GND=GND TR=T THR=T DIS=D R=VCC Q=Q CV=CV
        C2 capacitor farads=10n 1=CV 2=GND
        R1 resistor ohms=1k 1=VCC 2=D
        R2 resistor ohms=10k 1=D 2=T
        C1 capacitor farads=10n 1=T 2=GND
        U2 cd4017 VDD=VCC VSS=GND CLK=Q EN=GND RESET=GND Q0=Q0
        R3 resistor ohms=1k 1=Q0 2=A0
        D1 led A=A0 K=GND)");
    t.run(1e-3);
    const double f = 1 / (0.693 * 21e3 * 10e-9);
    NEAR(t.hertz("Q", 2, 0.02), f, 0.03);
    NEAR(t.hertz("Q0", 2, 0.02), f / 10, 0.05);
    CHECK(t.light("D1", 0.01) > 40);
    QUIET(t);

    Bench c(k5V + R"(
        U1 cd40106 VDD=VCC VSS=GND 1A=S 1Y=SY 2A=GND 3A=GND 4A=GND 5A=GND 6A=GND
        R1 resistor ohms=100k 1=SY 2=S
        C1 capacitor farads=10n 1=S 2=GND
        U2 cd4060 VDD=VCC VSS=GND RESET=GND OSC1=I OSC2=J OSC3=K Q4=Q4 Q14=Q14
        R2 resistor ohms=10k 1=J 2=M
        C2 capacitor farads=10n 1=K 2=M
        R3 resistor ohms=100k 1=I 2=M
        U3 cd4011 VDD=VCC VSS=GND 1A=P 1B=P 1Y=N 2A=N 2B=N 2Y=O 3A=GND 3B=GND 4A=GND 4B=GND
        R4 resistor ohms=47k 1=N 2=W
        C3 capacitor farads=10n 1=O 2=W
        R5 resistor ohms=470k 1=W 2=P)");
    c.run(0.01);
    const double h = std::log(0.68 / 0.32);
    NEAR(c.hertz("SY", 2, 0.05), 1 / (2 * h * 100e3 * 10e-9), 0.05);
    NEAR(c.hertz("J", 2, 0.02), 1 / (2.2 * 10e3 * 10e-9), 0.15);
    NEAR(c.hertz("Q4", 2, 0.1), 1 / (2.2 * 10e3 * 10e-9) / 16, 0.15);
    NEAR(c.hertz("O", 2, 0.05), 1 / (2.2 * 47e3 * 10e-9), 0.15);
}

// Each position connects the common pin to its contact alone, also when it is turned while the circuit runs.
void selectors() {
    Bench b(R"(
        V vcc net=VCC 1=VCC
        G gnd 1=GND
        R1 resistor ohms=1k 1=VCC 2=C1
        R2 resistor ohms=1k 1=C1 2=GND
        R3 resistor ohms=1k 1=VCC 2=C2
        R4 resistor ohms=3k 1=C2 2=GND
        S1 selector-switch 1=C1 2=C2 6=GND COM=OUT
        L1 resistor ohms=10M 1=OUT 2=GND
        S2 changeover-switch position=2 A=C1 C=C2 B=OUT2
        L2 resistor ohms=10M 1=OUT2 2=GND)");
    b.run(1e-3);
    NEAR(b.v("OUT"), 2.5, 1e-3);
    NEAR(b.v("OUT2"), 3.75, 1e-3);
    for (const auto &[position, volts] : {std::pair{"2", 3.75}, {"3", 0.0}, {"6", 0.0}, {"1", 2.5}}) {
        b.input("S1", "set", std::string("position=") + position);
        b.run(1e-3);
        CHECK(std::abs(b.v("OUT") - volts) < 5e-2);
    }
    b.input("S2", "set", "position=1");
    b.run(1e-3);
    NEAR(b.v("OUT2"), 2.5, 1e-3);
}

// A 7805 with a fixed output holds it with any load.
void fixed_regulator() {
    Bench b("B battery volts=9 +=IN -=GND\nG gnd 1=GND\nU 7805 output=fixed IN=IN OUT=OUT GND=GND\nR resistor ohms=10 watts=5 1=OUT 2=GND\n");
    b.run(1e-3);
    NEAR(b.v("OUT"), 5, 1e-9);
}

void regulators() {
    const std::string board = R"(
        G gnd 1=GND
        U1 7805 IN=IN OUT=V5 GND=GND
        C1 capacitor farads=330n 1=IN 2=GND
        C2 capacitor farads=100n 1=V5 2=GND
        U2 74hct04 VCC=V5 GND=GND 1A=CK 1Y=Y 2A=GND 3A=GND 4A=GND 5A=GND 6A=GND
        X clock frequency=10k OUT=CK
        U3 lm317 IN=IN OUT=V33 ADJ=ADJ
        R1 resistor ohms=240 1=V33 2=ADJ
        R2 resistor ohms=390 1=ADJ 2=GND
        C3 electrolytic farads=1u +=V33 -=GND)";
    Bench good("B battery volts=9 +=IN -=GND\n" + board);
    good.run(1e-3);
    NEAR(good.v("V5"), 5, 0.01);
    NEAR(good.v("V33"), 1.25 * (1 + 390 / 240.) + 390 * 50e-6, 0.01);
    NEAR(good.hertz("Y", 2, 0.002), 10e3, 0.01);
    QUIET(good);
    Bench low("B battery volts=5.5 +=IN -=GND\n" + board);
    low.run(0.03);
    CHECK(low.v("V5") < 4.2 && low.told("U2:undervoltage") && low.told("U1:dropout"));

    Bench hot(R"(
        B battery volts=24 +=IN -=GND
        G gnd 1=GND
        U1 7805 IN=IN OUT=V5 GND=GND
        C1 capacitor farads=330n 1=IN 2=GND
        C2 capacitor farads=100n 1=V5 2=GND
        R1 resistor ohms=22 watts=5 1=V5 2=GND)");
    hot.run(0.5);
    CHECK(hot.told("U1:overheat"));
}

// A bench supply with a current limit: voltage while the load allows it, else current. It tells both, and the
// limit and voltage turn while the circuit runs.
void current_limit() {
    Bench b(R"(
        G gnd 1=GND
        P bench-supply volts_1=12 limit_1=0.1 volts_2=5 OUT1+=A OUT1-=GND OUT2+=B OUT2-=GND
        R1 resistor ohms=1k 1=A 2=GND
        R2 resistor ohms=100 1=B 2=GND)");
    auto reading = [&] {
        const std::string s = b.look("P", 5e-3);
        SupplyReading r{};
        if (s.size() == sizeof r)
            std::memcpy(&r, s.data(), sizeof r);
        return r;
    };
    b.run(5e-3);
    NEAR(b.v("A"), 12, 0.002);
    NEAR(b.v("B"), 5, 1e-6); // no limit: ideal
    SupplyReading r = reading();
    CHECK(r.limited[0] == 1 && r.limited[1] == 0);
    NEAR(r.amperes[0], 0.012, 0.01);
    b.input("P", "set", "volts_1=40"); // more than it has: ignored
    b.input("P", "set", "limit_1=0.005");
    b.run(60e-3); // the capacitor at the output empties into the load
    r = reading();
    CHECK(r.limited[0] == 2);
    NEAR(r.amperes[0], 0.005, 0.06);
    NEAR(b.v("A"), 5, 0.06);
    b.input("P", "set", "output_1=false");
    b.run(20e-3);
    CHECK(std::abs(b.v("A")) < 0.01);
    b.input("P", "set", "output_1=true");
    b.input("P", "set", "limit_1=1");
    b.input("P", "set", "volts_1=3.3");
    b.run(20e-3);
    NEAR(b.v("A"), 3.3, 0.002);
    QUIET(b);
}

// The bridge of a terminal: bytes from a pseudo terminal go out on TX, come back on RX and return. Windows has no
// pseudo terminals.
void serial_bridge() {
#ifndef _WIN32
    const std::string link = std::filesystem::absolute("bridge-test-tty").string();
    {
        Bench b("T serial-terminal bridge=pty link=" + link + " handshake=false TX=LOOP RX=LOOP CTS=GND\nG gnd 1=GND");
        const int fd = open(link.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
        CHECK(fd >= 0);
        CHECK(::write(fd, "hello", 5) == 5);
        b.run(10e-3);
        char back[16] = {};
        CHECK(::read(fd, back, sizeof back) == 5 && std::string(back) == "hello");
        close(fd);
        QUIET(b);
    }
    CHECK(!std::filesystem::exists(link) && !std::filesystem::is_symlink(link)); // gone with the run
#endif
}

void amplifiers() {
    Bench b(R"(
        P bench-supply volts_1=15 volts_2=15 OUT1+=VP OUT1-=GND OUT2+=GND OUT2-=VN
        G gnd 1=GND
        SG signal-generator hertz=1k amplitude=0.5 +=IN -=GND
        U1 lm741 V+=VP V-=VN +=GND -=M OUT=O
        R1 resistor ohms=10k 1=IN 2=M
        R2 resistor ohms=100k 1=M 2=O
        VM voltmeter +=O -=GND
        U2 lm339 V+=VP V-=GND 1+=O 1-=REF 1OUT=C 2+=GND 2-=GND 3+=GND 3-=GND 4+=GND 4-=GND
        RV potentiometer ohms=10k 1=VP W=REF 3=GND
        R3 resistor ohms=4k7 1=VP 2=C)");
    b.run(5e-3);
    NEAR(b.read("VM", 10e-3).ripple, 0.5 * 10 / std::sqrt(2), 0.02);
    NEAR(b.v("REF"), 7.5, 0.01);
    CHECK(b.hertz("C", 7, 5e-3) == 0); // 5 V never reach 7.5 V
    b.input("RV", "set", "position=20");
    NEAR(b.hertz("C", 7, 10e-3), 1000, 0.02);
    NEAR(b.v("REF"), 3, 0.01);
    b.input("SG", "set", "hertz=2k");
    NEAR(b.hertz("C", 7, 10e-3), 2000, 0.02);
    b.input("SG", "set", "shape=square"); // its wave changes too: the RMS of a square is its peak
    b.read("VM", 2e-3);
    NEAR(b.read("VM", 10e-3).ripple, 0.5 * 10, 0.05);
}

void couplers() {
    Bench b(k5V + R"(
        P battery volts=12 +=IP -=IN
        X clock frequency=1k OUT=CK
        R1 resistor ohms=330 1=CK 2=A
        U1 pc817 A=A K=GND C=COL E=IN
        R2 resistor ohms=4k7 1=IP 2=COL
        U2 6n137 A=A2 K=GND VCC=VCC GND=GND VO=F EN=VCC
        R3 resistor ohms=330 1=CK 2=A2
        R4 resistor ohms=350 1=VCC 2=F)");
    b.run(1e-3);
    double low = 1e9, high = -1e9;
    for (int i = 0; i < 2000; i++) {
        b.run(1e-6);
        const double v = b.v("COL") - b.v("IN");
        low = std::min(low, v);
        high = std::max(high, v);
    }
    CHECK(low < 0.3 && high > 11.9);
    NEAR(b.hertz("F", 2, 5e-3), 1000, 0.02);

    Bench s(k5V + R"(
        U1 cd4066 VDD=VCC VSS=GND 1A=IN 1B=OUT 1C=EN 2C=GND 3C=GND 4C=GND
        S1 switch A=VCC B=EN
        R1 resistor ohms=10k 1=EN 2=GND
        SG signal-generator hertz=10k amplitude=1 offset=2.5 +=IN -=GND
        R2 resistor ohms=10k 1=OUT 2=GND)");
    s.run(1e-3);
    CHECK(std::abs(s.v("OUT")) < 0.01);
    s.input("S1", "press", std::string(1, '\1'));
    s.run(1e-3);
    NEAR(s.hertz("OUT", 2.4, 1e-3), 10e3, 0.02);
    s.input("S1", "press", std::string(1, '\0'));
    s.run(1e-3);
    CHECK(std::abs(s.v("OUT")) < 0.01);
}

// The datasheet's first circuit: a small difference of two voltages far from ground, measured from ground.
void switched_capacitors() {
    const std::string text = R"(
        P bench-supply volts_1=5 volts_2=5 OUT1+=VP OUT1-=GND OUT2+=GND OUT2-=VN
        G gnd 1=GND
        U1 ltc1043 V+=VP V-=VN S1A=A S3A=B S2A=OUT S4A=GND CA+=C1 CA-=C2 COSC=OSC
        CS capacitor farads=100n 1=C1 2=C2
        CH capacitor farads=100n 1=OUT 2=GND
        R1 resistor ohms=20k 1=VP 2=A
        R2 resistor ohms=1k 1=A 2=B
        R3 resistor ohms=20k 1=B 2=VN
        CO capacitor farads=1n 1=OSC 2=VN
        VM voltmeter +=OUT -=GND)";
    Bench b(text);
    b.run(0.05);
    NEAR(b.v("OUT"), 10 * 1 / 41., 0.01);
    NEAR(b.hertz("OSC", 0, 0.01), 4100, 0.1);
    QUIET(b);
}

// Plays the CPU at 4 MHz, and the devices at the ports of a PIO.
struct PioRig {
    struct Master : Module {
        void start() override {}
        using Module::bus;
        using Module::drive;
        using Module::drive_bus;
        using Module::fill_bus;
        using Module::in;
    };
    enum { D = 0, BA = 8, CD, CE, M1, IORQ, RD, CLK, INT, IEI, IEO, PA = 18, ARDY = 26, ASTB, PB = 28, BRDY = 36, BSTB };
    Simulator sim{{}};
    Master *m;

    PioRig() {
        const ModuleInfo &info = lib->modules().at("z80-pio");
        Params params;
        for (const ParamInfo &p : info.params)
            params.values[p.name] = p.value;
        auto master = std::make_unique<Master>();
        m = master.get();
        const int a = sim.add_module("U1", lib->create(info, params), 40), b = sim.add_module("CPU", std::move(master), 40);
        for (int i = 0; i < 38; i++) {
            const int n = sim.add_net(info.pins[i].name);
            sim.connect(a, i, n);
            sim.connect(b, i, n);
        }
        sim.start();
        for (int i : {int(BA), int(CD), int(CE), int(M1), int(IORQ), int(RD), int(IEI), int(ASTB), int(BSTB)})
            m->drive(i, true, 0);
        m->drive(CLK, false, 0);
        ticks(4);
    }
    void wait(double ns) { sim.run_until(sim.now() + static_cast<Time>(ns * 1000)); }
    // Half clocks; the clock stays low after an even number.
    void ticks(int n) {
        for (int i = 0; i < 2 * n; i++) {
            m->drive(CLK, i % 2 == 0, 0);
            wait(125);
        }
    }
    void select(int port) {
        m->drive(BA, bool(port & 1), 0);
        m->drive(CD, bool(port & 2), 0);
        m->drive(CE, false, 0);
        wait(60);
    }
    void write(int port, int v) {
        select(port);
        m->drive_bus(D, 8, static_cast<std::uint64_t>(v), 0);
        m->drive(IORQ, false, 0);
        ticks(2);
        m->drive(IORQ, true, 0);
        wait(20);
        m->fill_bus(D, 8, Level::Z, 0);
        m->drive(CE, true, 0);
        ticks(2);
    }
    int read(int port) {
        select(port);
        m->drive(IORQ, false, 0);
        m->drive(RD, false, 0);
        ticks(2);
        const int v = static_cast<int>(m->bus(D, 8));
        m->drive(IORQ, true, 0);
        m->drive(RD, true, 0);
        m->drive(CE, true, 0);
        ticks(2);
        return v;
    }
    void fetch(int opcode) {
        m->drive(M1, false, 0);
        m->drive(RD, false, 0);
        m->drive_bus(D, 8, static_cast<std::uint64_t>(opcode), 0);
        ticks(2);
        m->drive(M1, true, 0);
        m->drive(RD, true, 0);
        wait(20);
        m->fill_bus(D, 8, Level::Z, 0);
        ticks(2);
    }
    int acknowledge() {
        m->drive(M1, false, 0);
        ticks(2);
        m->drive(IORQ, false, 0);
        ticks(2);
        const int v = static_cast<int>(m->bus(D, 8));
        m->drive(IORQ, true, 0);
        m->drive(M1, true, 0);
        ticks(2);
        return v;
    }
    void strobe(int pin) {
        m->drive(pin, false, 0);
        wait(300);
        m->drive(pin, true, 0);
        wait(20);
    }
    bool high(int pin) { return is_high(m->in(pin)); }
    bool interrupt() { return m->in(INT) == Level::Low; }
};

void pio() {
    using R = PioRig;
    R r;
    CHECK(r.m->in(R::PA) == Level::Z && !r.high(R::ARDY) && r.high(R::IEO) && !r.interrupt());

    // Output with handshake on port A.
    r.write(2, 0x0f);
    r.write(2, 0x20); // vector
    r.write(2, 0x83); // interrupts on
    r.write(0, 0x5a);
    CHECK(r.m->bus(R::PA, 8) == 0x5a && r.high(R::ARDY));
    r.strobe(R::ASTB); // not enabled before the next M1
    r.ticks(4);
    CHECK(!r.high(R::ARDY) && !r.interrupt());
    r.fetch(0);
    r.write(0, 0xc3);
    CHECK(r.m->bus(R::PA, 8) == 0xc3 && r.high(R::ARDY) && r.read(0) == 0xc3);
    r.strobe(R::ASTB);
    r.ticks(4);
    CHECK(!r.high(R::ARDY) && r.interrupt() && !r.high(R::IEO));

    // Input on port B, which waits behind port A.
    r.write(3, 0x4f);
    r.write(3, 0x30);
    r.write(3, 0x83);
    r.fetch(0);
    r.read(1);
    CHECK(r.high(R::BRDY));
    r.m->drive_bus(R::PB, 8, 0x77, 0);
    r.strobe(R::BSTB);
    r.m->fill_bus(R::PB, 8, Level::Z, 0);
    r.ticks(4);
    CHECK(!r.high(R::BRDY));
    CHECK(r.acknowledge() == 0x20 && !r.interrupt());
    r.fetch(0x00);
    r.fetch(0xcb); // not the prefix of RETI
    r.fetch(0xed);
    r.fetch(0x4d);
    CHECK(!r.interrupt());
    r.fetch(0xed);
    r.fetch(0x4d);
    CHECK(r.interrupt() && r.acknowledge() == 0x30 && !r.high(R::IEO));
    CHECK(r.read(1) == 0x77 && r.high(R::BRDY));
    r.m->drive(R::IEI, false, 0);
    r.fetch(0xed);
    r.fetch(0x4d); // meant for a chip of higher priority
    r.m->drive(R::IEI, true, 0);
    r.ticks(2);
    CHECK(!r.high(R::IEO));
    r.fetch(0xed);
    r.fetch(0x4d);
    CHECK(r.high(R::IEO) && !r.interrupt());

    // Both directions on port A, with port B for its input handshake.
    r.write(3, 0xcf);
    r.write(3, 0xff);
    r.write(2, 0x8f);
    r.write(0, 0x99);
    CHECK(r.m->in(R::PA) == Level::Z && r.high(R::ARDY));
    r.m->drive(R::ASTB, false, 0);
    r.wait(300);
    CHECK(r.m->bus(R::PA, 8) == 0x99);
    r.m->drive(R::ASTB, true, 0);
    r.ticks(4);
    CHECK(r.m->in(R::PA) == Level::Z && !r.high(R::ARDY) && r.interrupt() && r.acknowledge() == 0x20);
    r.fetch(0xed);
    r.fetch(0x4d);
    r.read(0);
    CHECK(r.high(R::BRDY));
    r.m->drive_bus(R::PA, 8, 0x12, 0);
    r.strobe(R::BSTB);
    r.m->fill_bus(R::PA, 8, Level::Z, 0);
    r.ticks(4);
    CHECK(!r.high(R::BRDY) && r.read(0) == 0x12);

    // Single bits on port B: an interrupt when pins 0 and 1 are both high.
    r.m->drive(R::M1, false, 0); // reset
    r.ticks(4);
    r.m->drive(R::M1, true, 0);
    r.ticks(1);
    CHECK(!r.high(R::ARDY) && !r.high(R::BRDY) && !r.interrupt() && r.high(R::IEO));
    r.m->drive_bus(R::PB, 2, 0, 0);
    r.write(3, 0x40);
    r.write(3, 0xcf);
    r.write(3, 0x0f);
    r.write(1, 0xa5);
    r.write(3, 0xf7);
    r.write(3, 0xfc);
    r.fetch(0);
    CHECK(r.m->bus(R::PB + 4, 4) == 0xa && (r.read(1) & 0xf3) == 0xa0);
    r.m->drive(R::PB, true, 0);
    r.ticks(4);
    CHECK(!r.interrupt());
    r.m->drive(R::PB + 1, true, 0);
    r.ticks(4);
    CHECK(r.interrupt() && r.acknowledge() == 0x40);
    r.fetch(0xed);
    r.fetch(0x4d);
    CHECK(!r.interrupt()); // only a new match counts
    r.write(1, 0x50);
    CHECK(r.m->bus(R::PB + 4, 4) == 5);
    for (const Warning &w : r.sim.warnings())
        std::printf("pio: %s %s\n", w.code.c_str(), w.message.c_str()), failures++;
}

// A contact that closes between two supplies, or two contacts in a row, is reported while it is closed.
void shorts() {
    for (const char *text : {"V vcc 1=P\nG gnd 1=GND\nS button 1=P 2=GND\nT button 1=P 2=GND\n",
                             "V vcc 1=P\nG gnd 1=GND\nS button 1=P 2=N\nT button 1=N 2=GND\n",
                             "B bench-supply OUT1+=P OUT1-=GND\nG gnd 1=GND\nS button 1=P 2=GND\nT button 1=P 2=GND\n"}) {
        Bench b(text);
        auto warned = [&] {
            for (const Warning &w : b.sim.warnings())
                if (w.code == "short-circuit")
                    return true;
            return false;
        };
        b.run(10e-3);
        CHECK(!warned());
        b.input("S", "press", "\1");
        b.input("T", "press", "\1");
        b.run(10e-3);
        CHECK(warned());
    }
    Bench r("B battery +=IN -=GND\nG gnd 1=GND\nX 7805 IN=IN GND=GND OUT=OUT\nR resistor 1=OUT 2=GND ohms=1M\n");
    r.run(5e-3);
    NEAR(r.v("OUT"), 5, 0.05); // with nearly no load
    for (const Warning &w : r.sim.warnings())
        std::printf("regulator without load: %s\n", w.message.c_str()), failures++;
}

// Prints voltages of a circuit from a file: FILE SECONDS STEPS NET...
void trace(char **a, int n) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::ifstream in(a[0]);
    Bench b(std::string(std::istreambuf_iterator<char>(in), {}));
    for (int i = 0, steps = std::atoi(a[2]); i < steps; i++) {
        std::printf("%10.3f us", static_cast<double>(b.sim.now()) * 1e-6);
        for (int k = 3; k < n; k++)
            std::printf(" %8.4f", b.v(a[k]));
        std::printf("\n");
        b.run(std::atof(a[1]) / steps);
    }
    for (const Warning &w : b.sim.warnings())
        b.warned[w.source + ":" + w.code + " " + w.message]++;
    for (const auto &[w, count] : b.warned)
        std::printf("%s\n", w.c_str());
}

// Buttons with pull-down resistors stand for a computer: each gives a level to one pin.
struct Hands : Bench {
    static std::string keys(std::initializer_list<const char *> pins, const char *ohms = "1k") {
        std::string s;
        for (const std::string p : pins)
            s += "S" + p + " button 1=VCC 2=" + p + "\nR" + p + " resistor ohms=" + ohms + " 1=" + p + " 2=GND\n";
        return s;
    }
    using Bench::Bench;
    void set(const std::string &pin, bool on, double wait = 2e-6) {
        input(("S" + pin).c_str(), "press", std::string(1, on ? '\1' : '\0'));
        run(wait);
    }
};

void analog_switches() {
    { // Crosspoints are written one by one, and stay.
        Hands b(k5V + Hands::keys({"AX0", "AX1", "AY0", "AY1", "AY2", "DATA", "STR", "RES"}) + R"(
            U1 mt8806 ohms=120 VDD=VCC VSS=GND VEE=GND CS=VCC AX0=AX0 AX1=AX1 AY0=AY0 AY1=AY1 AY2=AY2 DATA=DATA STROBE=STR RESET=RES
            U1 mt8806 X0=VCC X3=X3 Y0=Y0 Y7=Y7 X1=X1 X2=X2 Y1=Y1 Y2=Y2 Y3=Y3 Y4=Y4 Y5=Y5 Y6=Y6
            R1 resistor ohms=10k 1=Y0 2=GND
            R2 resistor ohms=10k 1=Y7 2=GND
            R3 resistor ohms=10k 1=X3 2=GND)");
        auto write = [&](int x, int y, bool on) {
            b.set("AX0", x & 1), b.set("AX1", x & 2), b.set("AY0", y & 1), b.set("AY1", y & 2), b.set("AY2", y & 4);
            b.set("DATA", on), b.set("STR", true), b.set("STR", false);
        };
        b.set("RES", true), b.set("RES", false);
        CHECK(b.v("Y0") < 0.01 && b.v("Y7") < 0.01);
        write(0, 0, true);
        NEAR(b.v("Y0"), 5 * 10e3 / 10120, 0.001);
        CHECK(b.v("Y7") < 0.01);
        write(0, 7, true), write(3, 7, true);
        NEAR(b.v("Y7"), 5 * 5030 / (5030. + 120), 0.001);
        CHECK(b.v("X3") > 4.6);
        write(0, 0, false);
        CHECK(b.v("Y0") < 0.01 && b.v("X3") > 4.6);
        b.set("RES", true);
        CHECK(b.v("X3") < 0.01);
        QUIET(b);
    }
    Hands b(k5V + Hands::keys({"IN"}) + R"(
        P bench-supply volts_1=15 volts_2=15 OUT1+=VP OUT1-=GND OUT2+=GND OUT2-=VN
        SG signal-generator hertz=1k amplitude=10 offset=0 +=SIG -=GND
        U1 adg411 ohms=25 VDD=VP VSS=VN VL=VCC GND=GND IN1=IN IN2=VCC IN3=VCC IN4=VCC S1=SIG D1=OUT
        R1 resistor ohms=1k 1=OUT 2=GND
        U2 mp7512 VDD=VP VSS=VN GND=GND A1=IN A2=GND S1=VP S2=VN OUT1=BOTH S3=VP S4=SIG OUT2=OTHER
        R2 resistor ohms=100k 1=BOTH 2=GND
        R3 resistor ohms=100k 1=OTHER 2=GND)");
    auto swing = [&](const char *net) {
        double most = -1e9, least = 1e9;
        for (int i = 0; i < 400; i++)
            b.run(5e-6), most = std::max(most, b.v(net)), least = std::min(least, b.v(net));
        return most - least;
    };
    b.run(1e-4);
    NEAR(swing("OUT"), 20 * 1000 / 1075., 0.01); // the generator has 50 ohms
    NEAR(b.v("BOTH"), -15, 0.01);
    CHECK(swing("OTHER") > 19);
    b.set("IN", true, 1e-4);
    CHECK(swing("OUT") < 0.01);
    NEAR(b.v("BOTH"), 15, 0.01);
    QUIET(b);
}

void function_generator() {
    const auto between = [](double v, double low, double high) { return v >= low && v <= high; };
    // The mathematics: a corner is where the wave breaks, no matter how the frequency moves, and the phase never jumps.
    for (const char *shape : {"square", "ramp", "pulse", "prbs", "noise"})
        for (const char *how : {"none", "am shape=square rate=130 depth=100", "fm shape=triangle rate=100 deviation=900", "pm shape=sine rate=70 degrees=180",
                                "pwm shape=ramp rate=90 percent=30", "fsk rate=100 hop=3k", "sweep from=100 to=10k seconds=20m spacing=log",
                                "sweep from=5k to=200 seconds=30m spacing=linear", "burst cycles=3 period=7m"}) {
            Function f;
            CHECK(f.set("shape", shape, 0) && f.set("modulation", how, 0) && f.set("edge", "50u", 0) && f.set("phase", "30", 0));
            CHECK(f.set("hertz", "1.3k", 1e-3));
            int corners = 0;
            double t = 1e-3;
            while (t < 60e-3 && corners < 20000) {
                const double next = f.next_corner(t);
                CHECK(next > t);
                // Between two corners the second difference is small: no jump and no kink hides there.
                const double end = std::min(next, 60e-3), h = (end - t) / 40;
                double most = 0;
                for (int i = 1; i < 39; i++)
                    most = std::max(most, std::abs(f.volts(t + (i - 0.9) * h) - 2 * f.volts(t + i * h) + f.volts(t + (i + 0.9) * h)));
                if (!(most < 0.12)) {
                    CHECK(!"a corner was missed");
                    std::printf("%s %s at %g, to %g: %g\n", shape, how, t, next, most);
                    break;
                }
                t = next + 1e-12;
                corners++;
            }
            CHECK(corners < 20000);
        }
    for (const char *text : {"am shape=ramp rate=100 depth=80", "fsk rate=10 hop=2000", "sweep from=100 to=10000 seconds=0.1 spacing=linear trigger=external",
                             "burst cycles=5 period=0.01 trigger=gate", "none"}) {
        FunctionSettings a;
        CHECK(a.set_modulation(text) && a.modulation() == text);
    }
    FunctionSettings bad;
    CHECK(!bad.set_modulation("fm rate") && !bad.set_modulation("xm") && !bad.set_modulation("fm rate=x") && !bad.set("wave", "1 2 z") && bad.mode == FunctionSettings::Plain);

    Bench b(k5V + R"(
        FG function-generator hertz_1=1k amplitude_1=4 offset_1=1 shape_2=square hertz_2=10k amplitude_2=5 offset_2=2.5 duty_2=20 CH1=A CH2=B SYNC=S TRIG=T GND=GND
        R1 resistor ohms=50 1=A 2=GND
        R2 resistor ohms=100k 1=B 2=GND
        SW1 button 1=VCC 2=T)");
    const auto set = [&](const std::string &what) { b.input("FG", "set", what); };
    struct Seen {
        double low = 1e9, high = -1e9, mean = 0;
    };
    const auto watch = [&](const char *net, double seconds, int n = 2000) {
        Seen s;
        for (int i = 0; i < n; i++) {
            b.run(seconds / n);
            const double v = b.v(net);
            s.low = std::min(s.low, v), s.high = std::max(s.high, v), s.mean += v / n;
        }
        return s;
    };
    // 50 ohms halve what is set for an open load, and the setting for 50 ohms makes up for it.
    Seen s = watch("A", 5e-3);
    NEAR(s.high, 1.5, 0.01);
    NEAR(s.low, -0.5, 0.02);
    set("load_1=50");
    s = watch("A", 5e-3);
    NEAR(s.high, 3, 0.01);
    NEAR(s.low, -1, 0.02);
    NEAR(s.mean, 1, 0.02);
    NEAR(b.hertz("A", 1, 20e-3), 1000, 0.01);
    NEAR(b.hertz("S", 1.5, 20e-3), 1000, 0.01);
    NEAR(b.hertz("B", 2.5, 2e-3), 10000, 0.01);
    s = watch("B", 2e-3);
    NEAR(s.high, 5, 0.01);
    NEAR(s.mean, 1, 0.03);
    // Sync follows the other channel too.
    set("sync=ch2");
    NEAR(b.hertz("S", 1.5, 2e-3), 10000, 0.01);
    set("sync=ch1");
    // The output goes off by a relay.
    set("output_1=false");
    b.run(1e-3);
    CHECK(std::abs(b.v("A")) < 1e-3);
    set("output_1=true");
    // AM: from the whole amplitude to nothing.
    set("offset_1=0");
    set("hertz_1=20k");
    set("modulation_1=am shape=sine rate=500 depth=100");
    s = watch("A", 4e-3, 20000);
    CHECK(between(s.high, 1.95, 2.01));
    set("modulation_1=am shape=square rate=500 depth=100");
    int still = 0;
    for (int i = 0; i < 2000; i++)
        b.run(1e-6 * 2.03), still += std::abs(b.v("A")) < 1e-3;
    CHECK(between(still, 900, 1150));
    // FM keeps the mean frequency; FSK gives the mean of both.
    set("modulation_1=fm shape=sine rate=500 deviation=10k");
    NEAR(b.hertz("A", 0, 10e-3), 20000, 0.02);
    set("modulation_1=fsk rate=1000 hop=40k");
    NEAR(b.hertz("A", 0, 10e-3), 30000, 0.03);
    // A burst that waits for the trigger input: three cycles for each press, no more.
    set("hertz_1=10k");
    set("modulation_1=burst cycles=3 trigger=external");
    const auto count = [&](double seconds) {
        int n = 0;
        bool high = false;
        for (int i = 0; i < 4000; i++) {
            b.run(seconds / 4000);
            const bool now = high ? b.v("A") > 0.1 : b.v("A") > 0.3;
            n += now && !high;
            high = now;
        }
        return n;
    };
    CHECK(count(2e-3) == 0);
    b.input("SW1", "press", "\1");
    CHECK(count(2e-3) == 3);
    b.input("SW1", "press", std::string(1, '\0'));
    CHECK(count(2e-3) == 0);
    // As long as the gate is open, in whole cycles.
    set("modulation_1=burst cycles=3 trigger=gate");
    b.input("SW1", "press", "\1");
    CHECK(between(count(1.05e-3), 10, 11));
    b.input("SW1", "press", std::string(1, '\0'));
    CHECK(count(2e-3) <= 1);
    set("modulation_1=burst cycles=5 trigger=manual");
    CHECK(count(1e-3) == 0);
    set("fire=1");
    CHECK(count(2e-3) == 5);
    set("modulation_1=burst cycles=2 period=1m trigger=internal");
    CHECK(between(count(10e-3), 19, 21));
    // Both channels start together when they are aligned.
    set("modulation_1=none");
    set("shape_1=square");
    set("hertz_1=3.3k");
    set("shape_2=square");
    set("duty_2=50");
    set("hertz_2=3.3k");
    set("align=1");
    int same = 0;
    for (int i = 0; i < 1000; i++)
        b.run(1.7e-6), same += (b.v("A") > 0) == (b.v("B") > 2.5);
    CHECK(same > 995);
    // A drawn wave.
    set("shape_1=arb");
    set("wave_1=-100 0 100 0");
    set("hertz_1=3k"); // whole cycles, for the mean
    s = watch("A", 2e-3);
    NEAR(s.high, 2, 0.02);
    CHECK(std::abs(s.mean) < 0.05);
    QUIET(b);
}

void encoders() {
    Hands b(k5V + R"(
        SW1 rotary-encoder-button A=A B=B C=GND S1=S S2=GND
        R1 resistor ohms=10k 1=VCC 2=A
        R2 resistor ohms=10k 1=VCC 2=B
        R3 resistor ohms=10k 1=VCC 2=S)");
    b.run(1e-3);
    auto count = [&](const char *clicks) { // as a program does: at each fall of A, B tells the direction
        b.input("SW1", "turn", clicks);
        int n = 0;
        bool was = true;
        for (int i = 0; i < 80; i++) {
            b.run(0.5e-3);
            const bool a = b.v("A") > 2.5;
            if (was && !a)
                n += b.v("B") > 2.5 ? 1 : -1;
            was = a;
        }
        return n;
    };
    CHECK(count("3") == 3);
    CHECK(count("-2") == -2);
    CHECK(b.v("A") > 4.9 && b.v("B") > 4.9 && b.v("S") > 4.9);
    b.input("SW1", "press", "\1");
    b.run(1e-3);
    CHECK(b.v("S") < 0.01 && b.v("A") > 4.9);
    b.input("SW1", "press", std::string(1, '\0'));
    b.run(1e-3);
    CHECK(b.v("S") > 4.9);
    QUIET(b);
}

void relays() {
    for (const char *name : {"reed-relay-5v", "reed-relay-12v"}) {
        const bool twelve = std::strstr(name, "12");
        Hands b(k5V + Hands::keys({"GO"}) + "P battery volts=" + (twelve ? "12" : "5") + " +=VP -=GND\n" +
                "K1 " + name + " bounce=false C1=VP C2=LOW 1=LOAD 7=VCC 14=COPY\nQ 2n3904 C=LOW B=BASE E=GND\n"
                "D 1n4007 A=LOW K=VP\nRQ resistor ohms=1k 1=GO 2=BASE\nR1 resistor ohms=1k 1=LOAD 2=GND\nR2 resistor ohms=10k 1=COPY 2=GND");
        b.run(5e-3);
        CHECK(b.v("LOAD") < 0.01);
        b.set("GO", true, 5e-3);
        CHECK(b.v("LOAD") > 4.99 && b.v("COPY") > 4.99);
        b.set("GO", false, 5e-3);
        CHECK(b.v("LOAD") < 0.01);
        QUIET(b);
    }
    Bench weak(k5V + "K1 reed-relay-5v C1=VCC C2=LOW 1=LOAD 7=VCC\nRS resistor ohms=470 1=LOW 2=GND\nR1 resistor ohms=1k 1=LOAD 2=GND");
    weak.run(5e-3);
    CHECK(weak.v("LOAD") < 0.01); // too little current

    // A solid state relay switches both directions, and takes its time.
    Hands b(k5V + Hands::keys({"GO"}) + R"(
        SG signal-generator hertz=50 amplitude=10 offset=0 +=SIG -=GND
        R0 resistor ohms=560 1=GO 2=LED
        U1 aqv257 A=LED K=GND D1=SIG D2=LOAD
        R1 resistor ohms=1k 1=LOAD 2=GND)");
    auto swing = [&] {
        double most = -1e9, least = 1e9;
        for (int i = 0; i < 400; i++)
            b.run(1e-4), most = std::max(most, b.v("LOAD")), least = std::min(least, b.v("LOAD"));
        return most - least;
    };
    b.run(5e-3);
    CHECK(swing() < 0.05);
    b.set("GO", true, 1.2e-3);
    CHECK(std::abs(b.v("LOAD")) < 0.05);
    b.run(5e-3);
    NEAR(swing(), 20 * 1000 / 1052.6, 0.01);
    b.set("GO", false, 1e-3);
    CHECK(swing() < 0.05);
    QUIET(b);

    // A changeover reed relay: the normally closed contact opens as the other one closes.
    Hands c(k5V + Hands::keys({"GO"}) + R"(
        K1 w172dip-141 bounce=false C1=VCC C2=LOW 7=VCC 14=NO 1=NC
        Q 2n3904 C=LOW B=BASE E=GND
        D 1n4007 A=LOW K=VCC
        RQ resistor ohms=1k 1=GO 2=BASE
        R1 resistor ohms=1k 1=NO 2=GND
        R2 resistor ohms=1k 1=NC 2=GND)");
    c.run(5e-3);
    CHECK(c.v("NO") < 0.01 && c.v("NC") > 4.99);
    c.set("GO", true, 5e-3);
    CHECK(c.v("NO") > 4.99 && c.v("NC") < 0.01);
    c.set("GO", false, 5e-3);
    CHECK(c.v("NO") < 0.01 && c.v("NC") > 4.99);
    QUIET(c);

    // The Teledyne 643-1 turns on in half a microsecond and off in three.
    Hands t(k5V + Hands::keys({"GO"}, "1") + R"(
        P battery volts=20 +=VP -=GND
        U1 643-1 IN+=GO IN-=GND OUT+=OUT OUT-=GND
        R1 resistor ohms=100 watts=5 1=VP 2=OUT)");
    t.run(1e-4);
    CHECK(t.v("OUT") > 19.9);
    t.set("GO", true, 0.2e-6);
    CHECK(t.v("OUT") > 19);
    t.run(2e-6);
    NEAR(t.v("OUT"), 20 * 4 / 104., 0.05);
    t.set("GO", false, 1e-6);
    CHECK(t.v("OUT") < 1);
    t.run(1e-5);
    CHECK(t.v("OUT") > 19.9);
    QUIET(t);
}

void phase_locked_loop() {
    // The oscillator alone. Without R2 it goes from zero to 1 / (R1 (C1 + 32 pF)).
    for (const double volts : {5., 10., 15.}) {
        const std::string on = "B battery volts=" + std::to_string(volts) + " +=VCC -=GND\nG gnd 1=GND\n";
        auto hertz = [&](const char *in, const std::string &more, double seconds) {
            Bench b(on + "R3 resistor ohms=10k 1=VCC 2=HALF\nR4 resistor ohms=10k 1=HALF 2=GND\nC1 capacitor farads=10n 1=A 2=B\n" +
                    "R1 resistor ohms=100k 1=R1 2=GND\nU1 cd4046 VDD=VCC VSS=GND INH=GND COMPIN=GND SIGIN=GND VCOIN=" + in +
                    " C1A=A C1B=B R1=R1 VCOUT=F\n" + more);
            b.run(seconds / 10);
            const double f = b.hertz("F", volts / 2, seconds);
            QUIET(b);
            return f;
        };
        const double most = hertz("VCC", "", 0.02), middle = hertz("HALF", "", 0.04);
        if (show)
            std::printf("    %g V: %g Hz, %g Hz in the middle\n", volts, most, middle);
        NEAR(most, 1000, 0.35); // the datasheet has 0.6 and 1.2 MHz for 5 and 10 V
        CHECK(middle > most * 0.25 && middle < most * 0.5);
        CHECK(hertz("GND", "", 0.02) == 0);
        const double least = hertz("GND", "R2 resistor ohms=100k 1=R2 2=GND\nU1 cd4046 R2=R2\n", 0.02);
        NEAR(least, most, 0.03);
    }
    // Locked with comparator II: the same frequency and phase. A divider by 16 behind the oscillator multiplies.
    Bench b(k5V + R"(
        X clock frequency=1k OUT=REF
        U1 cd4046 VDD=VCC VSS=GND INH=GND SIGIN=REF COMPIN=BACK PC2=PC VCOIN=VC C1A=A C1B=B R1=R1 VCOUT=F PCP=LOCK DEMO=DEMO
        C1 capacitor farads=1n 1=A 2=B
        R1 resistor ohms=22k 1=R1 2=GND
        R3 resistor ohms=100k 1=PC 2=VC
        R4 resistor ohms=10k 1=VC 2=LOW
        C2 capacitor farads=100n 1=LOW 2=GND
        R5 resistor ohms=10k 1=DEMO 2=GND
        U2 cd4040 CLK=F RESET=GND Q4=BACK VDD=VCC VSS=GND)");
    b.run(0.2);
    NEAR(b.hertz("F", 2.5, 0.02), 16000, 0.005);
    CHECK(b.v("DEMO") > 0.2 && b.v("DEMO") < b.v("VC"));
    int locked = 0;
    for (int i = 0; i < 1000; i++)
        b.run(1e-5), locked += b.v("LOCK") > 2.5;
    CHECK(locked > 900);
    QUIET(b);
    // A weak signal through a capacitor is enough.
    Bench ac(k5V + R"(
        SG signal-generator hertz=5k amplitude=0.5 offset=0 +=SIG -=GND
        C1 capacitor farads=1n 1=SIG 2=IN
        U1 cd4046 VDD=VCC VSS=GND INH=VCC SIGIN=IN COMPIN=GND PC1=OUT VCOIN=GND)");
    ac.run(0.03);
    NEAR(ac.hertz("OUT", 2.5, 0.01), 5000, 0.01);
}

void keyboard() {
    std::string text = k5V + "U1 74c923 VCC=VCC GND=GND OE=OE OSC=OSC KBM=KBM A=A B=B C=C D=D E=E DA=DA "
                             "Y1=Y1 Y2=Y2 Y3=Y3 Y4=Y4 Y5=Y5 X1=X1 X2=X2 X3=X3 X4=X4\n"
                             "C1 capacitor farads=10n 1=OSC 2=GND\nC2 capacitor farads=100n 1=KBM 2=GND\n" + Hands::keys({"OE"});
    for (int k = 0; k < 20; k++)
        text += "K" + std::to_string(k) + " button 1=X" + std::to_string(k % 4 + 1) + " 2=Y" + std::to_string(k / 4 + 1) + "\n";
    for (Corner c : {Corner::Min, Corner::Max}) {
        Bench b(text, c);
        auto press = [&](int k, bool on) {
            b.input(("K" + std::to_string(k)).c_str(), "press", std::string(1, on ? '\1' : '\0'));
        };
        auto code = [&] {
            int v = 0;
            for (int i = 0; i < 5; i++)
                v |= (b.v(std::string(1, char('A' + i)).c_str()) > 2.5) << i;
            return v;
        };
        b.run(5e-3);
        NEAR(b.hertz("OSC", 2.5, 0.01), 1 / (2 * 10e3 * 10e-9 * 0.9445), 0.1);
        for (int k = 0; k < 20; k++) {
            press(k, true), b.run(1e-4);
            CHECK(b.v("DA") < 1); // not yet
            b.run(6e-3);
            CHECK(b.v("DA") > 4 && code() == k);
            press(k, false), b.run(6e-3);
            CHECK(b.v("DA") < 1 && code() == k); // remembered
        }
        press(6, true), b.run(6e-3), press(13, true), b.run(6e-3);
        CHECK(code() == 6);
        press(6, false), b.run(12e-3);
        CHECK(b.v("DA") > 4 && code() == 13); // the second key comes after the first
        b.input("SOE", "press", std::string(1, '\1')), b.run(1e-3);
        CHECK(b.level("A") == Level::Z);
        QUIET(b);
    }
}

void isolation() {
    const std::string text = R"(
        P bench-supply volts_1=15 volts_2=15 OUT1+=VP OUT1-=GND OUT2+=GND OUT2-=VN
        Q bench-supply volts_1=15 volts_2=15 OUT1+=VP2 OUT1-=COM OUT2+=COM OUT2-=VN2
        G gnd 1=GND
        G2 gnd net=COM 1=COM
        U1 iso102 VCC1=VP VEE1=VN COM1=GND REF1=REF OFS=REF VCC2=VP2 VEE2=VN2 COM2=COM DCOM=COM VOUT=OUT
        U1 iso102 VIN=IN
        R1 resistor ohms=2k 1=OUT 2=COM
)";
    for (const double v : {-10., -1., 0., 3., 10.}) {
        Bench b(text + "BT battery volts=" + std::to_string(std::max(std::abs(v), 0.1)) + (v < 0 ? " +=GND -=IN" : " +=IN -=GND"));
        b.run(1e-3);
        const double out = b.v("OUT") - b.v("COM");
        if (show)
            std::printf("    %g V gives %g V\n", v, out);
        CHECK(std::abs(out - (v == 0 ? 0.1 : v)) < 0.06);
        QUIET(b);
    }
    Bench b(text + "SG signal-generator hertz=70k amplitude=0.1 offset=0 ohms=1 +=IN -=GND");
    b.run(2e-4);
    double most = 0;
    for (int i = 0; i < 400; i++)
        b.run(1e-7), most = std::max(most, std::abs(b.v("OUT") - b.v("COM")));
    CHECK(most > 0.1 && most < 0.3); // the filter rings without capacitors at C1 and C2
}

void sound_generator() {
    const std::string chip = k5V + "U1 sn76477 VREG=VCC GND=GND OUT=OUT FB=FB AMP=AMP\nRF resistor ohms=33k 1=OUT 2=FB\n"
                                   "RG resistor ohms=150k 1=AMP 2=GND\nRA resistor ohms=10k 1=AT 2=GND\nU1 sn76477 ATTACK=AT\n";
    { // The slow oscillator gives a square wave of 0.64 / (R C), around 2.57 V.
        Bench b(chip + "U1 sn76477 ENV2=VCC MIXA=VCC SLFR=R SLFC=C INHIBIT=GND\nR1 resistor ohms=47k 1=R 2=GND\nC1 capacitor farads=1u 1=C 2=GND");
        b.run(0.1);
        NEAR(b.hertz("C", 1.3, 0.5), 1 / 0.0553, 0.05); // measured times: 28.6 and 26.7 ms
        double most = 0, least = 9;
        for (int i = 0; i < 200; i++)
            b.run(1e-3), most = std::max(most, b.v("OUT")), least = std::min(least, b.v("OUT"));
        NEAR(most, 2.57 + 1.527 * 0.55, 0.03); // 2.5 V at 150k, times 33k
        NEAR(least, 2.57 - 1.3 * 0.55, 0.03);
        QUIET(b);
    }
    { // The other one follows a voltage, over a range of 1 to 10, and may be swept by the first.
        auto hertz = [&](const std::string &more) {
            Bench b(chip + "R1 resistor ohms=100k 1=R 2=GND\nC1 capacitor farads=10n 1=C 2=GND\nU1 sn76477 VCOR=R VCOC=C ENV2=VCC INHIBIT=GND PITCH=VCC\n" + more);
            b.run(0.01);
            const double f = b.hertz("OUT", 2.57, 0.05);
            QUIET(b);
            return f;
        };
        NEAR(hertz("VX battery volts=2.3 +=IN -=GND\nU1 sn76477 EXTVCO=IN"), 640, 0.05);
        const double fast = hertz("VX battery volts=0.3 +=IN -=GND\nU1 sn76477 EXTVCO=IN");
        CHECK(fast > 3500 && fast < 5500);
    }
    { // One shot: 0.8 R C, with attack and decay.
        Hands b(chip + Hands::keys({"INH"}) + R"(
            U1 sn76477 INHIBIT=INH ENV1=VCC ADC=AD DECAY=DE OSR=OR OSC=OC MIXA=VCC SLFR=R SLFC=C
            R1 resistor ohms=47k 1=R 2=GND
            C1 capacitor farads=1n 1=C 2=GND
            R2 resistor ohms=100k 1=DE 2=GND
            C2 capacitor farads=100n 1=AD 2=GND
            R3 resistor ohms=100k 1=OR 2=GND
            C3 capacitor farads=1u 1=OC 2=GND)");
        b.set("INH", true, 0.01);
        NEAR(b.v("OUT"), 2.57, 0.02);
        b.set("INH", false, 0.5e-3);
        NEAR(b.v("AD"), 2.2, 0.15); // half of the attack of 1 ms
        b.run(0.07);
        NEAR(b.v("AD"), 4.45, 0.02);
        b.run(0.0157);
        NEAR(b.v("AD"), 2.2, 0.35); // 80 ms after the start the decay of 10 ms begins
        b.run(0.02);
        CHECK(b.v("AD") < 0.1 && std::abs(b.v("OUT") - 2.57) < 0.05);
        QUIET(b);
    }
    { // Noise, filtered.
        auto rate = [&](const char *farads) {
            Bench b(chip + "U1 sn76477 ENV2=VCC MIXB=VCC NRES=NR NFR=FR NFC=FC INHIBIT=GND\nR1 resistor ohms=47k 1=NR 2=GND\nR2 resistor ohms=100k 1=FR 2=GND\n"
                           "C1 capacitor farads=" + farads + " 1=FC 2=GND");
            b.run(1e-3);
            return b.hertz("OUT", 2.57, 0.05, 50000);
        };
        const double bright = rate("100p"), dull = rate("10n");
        if (show)
            std::printf("    noise: %g and %g Hz\n", bright, dull);
        CHECK(bright > 4000 && bright < 7500 && dull < bright / 3 && dull > 100);
    }
    // From 9 V, with its own regulator.
    Bench own("B battery volts=9 +=V9 -=GND\nG gnd 1=GND\nU1 sn76477 VCC=V9 VREG=REG GND=GND INHIBIT=GND\nC capacitor farads=100n 1=REG 2=GND\n"
              "R resistor ohms=1k 1=REG 2=GND");
    own.run(0.01);
    NEAR(own.v("REG"), 5, 0.02);
    QUIET(own);
}

void led_driver() {
    Hands b(k5V + Hands::keys({"DIN", "CLK", "EN"}) + [] {
        std::string s = "U1 mc14489 VDD=VCC VSS=GND DIN=DIN CLK=CLK EN=EN RX=RX BANK1=BANK1 BANK5=BANK5\n"
                        "U1 mc14489 a=a b=b c=c d=d e=e f=f g=g h=h\nRX resistor ohms=2k 1=RX 2=GND\n";
        for (const char c : std::string("abcdefgh"))
            for (const char *bank : {"BANK1", "BANK5"})
                s += std::string("L") + c + bank + " led A=" + c + " K=" + bank + "\n";
        return s;
    }());
    auto send = [&](unsigned v, int bits) {
        b.set("EN", false);
        for (int i = bits - 1; i >= 0; i--)
            b.set("DIN", v >> i & 1, 1e-6), b.set("CLK", true, 1e-6), b.set("CLK", false, 1e-6);
        b.set("EN", true, 5e-3);
    };
    b.set("EN", true);
    b.run(5e-3);
    CHECK(b.light("LaBANK1", 5e-3) == 0); // dark after power-up
    send(0x01, 8);
    send(0x800006, 24); // 6 at digit 1, 0 at digit 5, bright
    auto seen = [&](const char *bank) {
        unsigned v = 0;
        for (int i = 0; i < 8; i++)
            v |= (b.light(("L" + std::string(1, char('a' + i)) + bank).c_str(), 3e-3) > 10) << i;
        return v;
    };
    CHECK(seen("BANK1") == 0x7d && seen("BANK5") == 0x3f);
    send(0xd00006, 24); // the point of digit 5
    CHECK(seen("BANK5") == 0xbf && seen("BANK1") == 0x7d);
    const int bright = b.light("LaBANK1", 10e-3);
    send(0x500006, 24);
    const int dim = b.light("LaBANK1", 10e-3);
    if (show)
        std::printf("    light %d and %d\n", bright, dim);
    CHECK(dim > bright * 0.7 && dim < bright * 0.85); // the eye takes half the current for this
    send(0x43, 8); // special alphabet at digit 1
    CHECK(seen("BANK1") == 0x54);
    send(0x03, 8); // lamps at digit 1
    CHECK(seen("BANK1") == 0x06);
    send(0x00, 8);
    CHECK(seen("BANK1") == 0 && seen("BANK5") == 0);
    QUIET(b);
}

void displays() {
    // A digit of its own, and four that share their segments.
    Hands b(k5V + Hands::keys({"GO"}, "100") + R"(
        DS1 sa32-11srwa COM1=VCC a=A1 b=B1 g=G1
        R1 resistor ohms=330 1=A1 2=GND
        R2 resistor ohms=330 1=B1 2=GND
        R3 resistor ohms=330 1=G1 2=GO
        DS2 4-digit-cathode colour=green c=C2 f=F2 DP=P2 DIG1=GND DIG3=GND
        R4 resistor ohms=330 1=VCC 2=C2
        R5 resistor ohms=330 1=VCC 2=F2
        R6 resistor ohms=330 1=GO 2=P2)");
    auto seen = [&](const char *ref) {
        std::string s;
        for (const char c : b.look(ref, 1e-3))
            s += s.size() % 9 == 8 ? " " : "", s += static_cast<unsigned char>(c) > 60 ? "abcdefg."[s.size() % 9] : '-';
        return s;
    };
    CHECK(seen("DS1") == "ab----g-");
    CHECK(seen("DS2") == "--c--f-- -------- --c--f-- --------");
    b.set("GO", true, 1e-3);
    CHECK(seen("DS1") == "ab------");
    CHECK(seen("DS2") == "--c--f-. -------- --c--f-. --------");
    QUIET(b);
}

void sounds() {
    // Samples of 10 ms at a time, and the hum of 1 kHz that they make.
    for (const char *part : {"speaker ohms=8 loud=0.5", "piezo farads=20n loud=0.5"}) {
        Bench b(k5V + "S signal-generator shape=sine hertz=1k amplitude=0.25 offset=1 ohms=0.01 +=IN -=GND\nLS " + part + " +=IN -=GND");
        b.run(0.3);
        const std::string s = b.last[std::to_string(b.sim.find_module("LS"))];
        CHECK(s.size() == 960);
        int rises = 0, most = 0, least = 0;
        for (std::size_t i = 0; i + 3 < s.size(); i += 2) {
            std::int16_t one, two;
            std::memcpy(&one, &s[i], 2), std::memcpy(&two, &s[i + 2], 2);
            rises += one < 0 && two >= 0;
            most = std::max<int>(most, one), least = std::min<int>(least, one);
        }
        CHECK(rises == 9 || rises == 10); // one may fall between two blocks
        NEAR(double(most), 16384, 0.03);
        NEAR(double(-least), 16384, 0.03);
        QUIET(b);
    }
}

void pulse_width_outputs() {
    // With its own oscillator and a filter, the output is a voltage.
    Bench b(k5V + R"(
        P battery volts=12 +=VP -=GND
        U1 dac1600 VCC=VCC VDD=VP GND=GND CC=CC CS=VCC IS=GND MI=GND SD=VCC VO=VO SP=SP MO=MO SW1=GND
        U1 dac1600 CM1=GND CM2=GND CM3=GND UP1=GND DN1=GND SW4=GND SW5=GND SW6=GND
        R1 resistor ohms=22k 1=VP 2=CC
        C1 capacitor farads=100p 1=CC 2=GND)");
    b.run(2e-3);
    const double f = b.hertz("CC", 2.5, 2e-4);
    if (show)
        std::printf("    CC: %g Hz\n", f);
    CHECK(f > 0.6e6 && f < 1.5e6);
    NEAR(b.hertz("SP", 2, 0.01), f / 1024, 0.02);
    NEAR(b.hertz("VO", 4, 0.01), f / 1024, 0.02);
    double top = 0;
    for (int i = 0; i < 1000; i++)
        b.run(2e-6), top = std::max(top, b.v("VO"));
    CHECK(top > 11);
    QUIET(b);
}

} // namespace

void ttl_gates() {
    // Every gate of a chip with both of its inputs high, one low, and none connected.
    for (const char *m : {"7400", "74ls10", "7430", "74ls30"}) {
        const bool wide = std::string(m).ends_with("30"), three = std::string(m) == "74ls10";
        const std::string out = wide ? "Y" : "1Y";
        std::string high = k5V + "U1 " + m + " VCC=VCC GND=GND " + out + "=Y ", low = high;
        for (const char *pin : wide ? std::vector<const char *>{"A", "B", "C", "D", "E", "F", "G", "H"}
                              : three ? std::vector<const char *>{"1A", "1B", "1C"}
                                      : std::vector<const char *>{"1A", "1B"}) {
            high += std::string(pin) + "=VCC ";
            low += std::string(pin) + (pin == std::string(wide ? "G" : "1B") ? "=GND " : "=VCC ");
        }
        Bench a(high + "\n"), b(low + "\n"), open(k5V + "U1 " + m + " VCC=VCC GND=GND " + out + "=Y\n");
        a.run(1e-6), b.run(1e-6), open.run(1e-6);
        CHECK(a.level("Y") == Level::Low && b.level("Y") == Level::High);
        CHECK(open.level("Y") == Level::Low); // open TTL inputs are high
    }
}

// Open collectors: wired together, and a 7407 that lights a lamp on 12 V.
void open_collectors() {
    for (const bool one : {false, true}) {
        Bench b(k5V + "U1 74ls38 VCC=VCC GND=GND 1A=VCC 1B=GND 1Y=Y 2A=VCC 2B=" + (one ? "VCC" : "GND") +
                " 2Y=Y\nU2 74ls266 VCC=VCC GND=GND 1A=GND 1B=GND 1Y=Y 2A=VCC 2B=GND 2Y=Z\n"
                "R1 resistor ohms=1k 1=VCC 2=Y\nR2 resistor ohms=1k 1=VCC 2=Z\n");
        b.run(1e-6);
        CHECK(b.level("Y") == (one ? Level::Low : Level::High));
        CHECK(b.level("Z") == Level::Low);
    }
    const std::string two = k5V + "B battery volts=12 +=V12 -=GND\n";
    Bench lamp(two + "U1 7407 VCC=VCC GND=GND 1A=GND 1Y=Y 2A=VCC 2Y=Z\n"
                     "R1 resistor ohms=470 1=V12 2=A\nD1 led A=A K=Y\nR2 resistor ohms=10k 1=V12 2=Z\n"
                     "R3 resistor ohms=10k 1=Z 2=GND\n");
    lamp.run(1e-3);
    CHECK(lamp.v("Y") < 0.5);
    NEAR(lamp.v("Z"), 6, 0.03); // above the supply of the chip
    QUIET_BUT_SPARE_GATES(lamp);
    Bench digital(two + "U1 7407 VCC=VCC GND=GND 1A=VCC 1Y=Y\nR1 resistor ohms=10k 1=V12 2=Y\n");
    digital.run(1e-6);
    CHECK(digital.level("Y") == Level::High);
    QUIET_BUT_SPARE_GATES(digital);
    Bench low(two + "U1 74ls38 VCC=VCC GND=GND 1A=GND 1B=GND 1Y=Y\nR1 resistor ohms=10k 1=V12 2=Y\n");
    CHECK(low.told("R1:input-voltage"));
    Bench far(k5V + "B battery volts=40 +=V40 -=GND\nU1 7407 VCC=VCC GND=GND 1A=VCC 1Y=Y\nR1 resistor ohms=10k 1=V40 2=Y\n");
    CHECK(far.told("R1:overvoltage"));
}

void schmitt_oscillators() {
    // Classic blinker of one gate. The TTL input gives current, so the resistor has to be small.
    Bench a(k5V + "U1 7414 VCC=VCC GND=GND 1A=IN 1Y=OUT\nR1 resistor ohms=330 1=OUT 2=IN\nC1 capacitor farads=10u 1=IN 2=GND\n");
    a.run(0.02);
    const double f = a.hertz("OUT", 2, 0.1);
    CHECK(f > 100 && f < 450); // data books say about 0.8 / RC, 240 Hz
    Bench b(k5V + "U1 74ls14 VCC=VCC GND=GND 1A=IN 1Y=OUT\nR1 resistor ohms=330 1=OUT 2=IN\nC1 capacitor farads=10u 1=IN 2=GND\n");
    b.run(0.02);
    const double g = b.hertz("OUT", 2, 0.1);
    CHECK(g > 100 && g < 450);
    if (show)
        std::printf("    7414 %g Hz, 74LS14 %g Hz\n", f, g);
}

// Inverters without buffers amplify when a resistor holds them between the levels.
void linear_inverters() {
    struct Case {
        const char *module, *plus, *minus;
        double low, high;
    };
    for (const Case &c : {Case{"cd4069", "VDD", "VSS", 12, 60}, Case{"74hcu04", "VCC", "GND", 10, 60}}) {
        Bench b(k5V + "SG signal-generator hertz=10k amplitude=0.01 +=SIG -=GND\n"
                      "C1 capacitor farads=10n 1=SIG 2=IN\nRF resistor ohms=1M 1=IN 2=OUT\n"
                      "U1 " + c.module + " " + c.plus + "=VCC " + c.minus + "=GND 1A=IN 1Y=OUT\n");
        b.run(0.05);
        double low = 9, high = -9, sum = 0;
        for (int i = 0; i < 1000; i++) {
            b.run(0.3e-6);
            const double v = b.v("OUT");
            low = std::min(low, v), high = std::max(high, v), sum += v / 1000;
        }
        const double gain = (high - low) / 0.02;
        if (show)
            std::printf("    %s: gain %g around %g V\n", c.module, gain, sum);
        CHECK(gain > c.low && gain < c.high);
        CHECK(sum > 2 && sum < 3);
        QUIET_BUT_SPARE_GATES(b);
    }
    // The same chips as plain logic, with and without analog neighbours.
    Bench plain(k5V + "U1 cd4069 VDD=VCC VSS=GND 1A=GND 1Y=A 2A=A 2Y=B 3A=VCC 3Y=C\n"
                      "R1 resistor ohms=10k 1=A 2=T\nC1 capacitor farads=1n 1=T 2=GND\nU2 74hcu04 VCC=VCC GND=GND 1A=T 1Y=D\n");
    plain.run(1e-3);
    CHECK(plain.v("A") > 4.9 && plain.v("B") < 0.1 && plain.v("C") < 0.1 && plain.v("D") < 0.1);
    // An oscillator of two inverters.
    Bench ring(k9V + "U1 cd4069 VDD=VCC VSS=GND 1A=X 1Y=Y 2A=Y 2Y=Z\nRS resistor ohms=1M 1=X 2=N\n"
                     "RT resistor ohms=100k 1=Y 2=N\nC1 capacitor farads=10n 1=Z 2=N\n");
    ring.run(0.02);
    NEAR(ring.hertz("Z", 4.5, 0.05), 455, 0.15); // 1 / 2.2 RC
    QUIET_BUT_SPARE_GATES(ring);
}

// The CD4007 as an inverter, as a lone transistor and as a switch that conducts both ways.
void crystals() {
    // The usual circuit for CMOS: bias resistor, resistor to the crystal, two capacitors.
    const std::string around = "RF resistor ohms=10M 1=IN 2=OUT\nRS resistor ohms=1k 1=OUT 2=X\n"
                               "C1 capacitor farads=22p 1=IN 2=GND\nC2 capacitor farads=22p 1=X 2=GND\n";
    for (const char *chip : {"cd4069 VDD=VCC VSS=GND", "74hcu04 VCC=VCC GND=GND"}) {
        Bench b(k5V + "Y1 crystal frequency=1M 1=IN 2=X\n" + around + "U1 " + chip + " 1A=IN 1Y=OUT 2A=OUT 2Y=CK\n"
                "U2 cd4040 VDD=VCC VSS=GND CLK=CK RESET=GND Q12=Q12\n");
        NEAR(b.hertz("Q12", 2.5, 0.04), 1e6 / 4096, 0.001);
        QUIET_BUT_SPARE_GATES(b);
        Bench open(k5V + "Y1 crystal frequency=4M 1=IN 2=OUT\nU1 " + chip + " 1A=IN 1Y=OUT\n");
        CHECK(open.told("Y1:no-bias"));
    }
    Bench watch(k5V + "Y1 crystal frequency=32768 1=I 2=X\nR1 resistor ohms=10M 1=I 2=O\nR2 resistor ohms=330k 1=O 2=X\n"
                      "C1 capacitor farads=22p 1=I 2=GND\nC2 capacitor farads=22p 1=X 2=GND\n"
                      "U1 cd4060 VDD=VCC VSS=GND RESET=GND OSC1=I OSC2=O Q14=Q14\n");
    NEAR(watch.hertz("Q14", 2.5, 4), 2, 0.001);
    QUIET(watch);
    Bench divider(k5V + "Y1 crystal frequency=4.194304M 1=I 2=O\nR1 resistor ohms=10M 1=I 2=O\n"
                        "U1 mc14521 VDD=VCC VSS=GND VDD'=VCC VSS'=GND RESET=GND IN1=GND IN2=I OUT2=O Q22=Q22\n");
    NEAR(divider.hertz("Q22", 2.5, 4), 1, 0.001);
    // Two TTL inverters.
    Bench ttl(k5V + "Y1 crystal frequency=7.3728M 1=A 2=C\nR1 resistor ohms=1k 1=A 2=B\nR2 resistor ohms=1k 1=B 2=C\n"
                    "U1 74ls04 VCC=VCC GND=GND 1A=A 1Y=B 2A=B 2Y=C 3A=C 3Y=CK\nU2 cd4017 VDD=VCC VSS=GND CLK=CK EN=GND RESET=GND\n");
    NEAR(ttl.hertz("CK", 2, 1e-5, 10000), 7.3728e6, 0.02);
    Bench slow(k5V + "Y1 crystal frequency=20M 1=IN 2=X\n" + around + "U1 cd4069 VDD=VCC VSS=GND 1A=IN 1Y=OUT\n");
    CHECK(slow.told("Y1:too-fast"));
    Bench lost(k5V + "Y1 crystal frequency=100k 1=IN 2=GND\nR1 resistor ohms=1k 1=IN 2=VCC\n");
    CHECK(lost.told("Y1:no-oscillator"));

    // The physical model as a filter: it passes its series resonance only.
    for (const double f : {32764.5, 32768.0}) {
        Bench b(k5V + "SG signal-generator hertz=" + std::to_string(f) + " amplitude=1 +=IN -=GND\n"
                      "Y1 crystal frequency=32768 model=physical q=20000 load=12.5p 1=IN 2=OUT\nR1 resistor ohms=100k 1=OUT 2=GND\n");
        b.run(0.6);
        double most = 0;
        for (int i = 0; i < 400; i++)
            b.run(1e-6), most = std::max(most, b.v("OUT"));
        if (show)
            std::printf("    crystal at %g Hz passes %g V\n", f, most);
        CHECK(f < 32766 ? most > 0.4 : most < 0.3);
    }
    // And as a real oscillator that has to start by itself.
    Bench real(k5V + "Y1 crystal frequency=100k model=physical q=20000 load=11p 1=IN 2=X\nU1 cd4069 VDD=VCC VSS=GND 1A=IN 1Y=OUT 2A=OUT 2Y=CK\n"
                     "RF resistor ohms=10M 1=IN 2=OUT\nRS resistor ohms=47k 1=OUT 2=X\nC1 capacitor farads=22p 1=IN 2=GND\nC2 capacitor farads=22p 1=X 2=GND\n");
    real.run(0.3);
    NEAR(real.hertz("CK", 2.5, 0.002, 40000), 100e3, 0.002);

    for (const char *name : {"oscillator-dip14", "oscillator-dip8"}) {
        Bench b(k5V + "X1 " + name + " frequency=50M VCC=VCC GND=GND OUT=CK\nU1 74hc574 VCC=VCC GND=GND CLK=CK OE=GND D0=GND Q0=Q\n");
        NEAR(b.hertz("CK", 2.5, 1e-6, 2000), 50e6, 0.02);
    }
    Bench off("V vcc volts=5 1=VCC\nG gnd 1=GND\nSW switch closed=false 1=VCC 2=V2\nX1 oscillator-dip14 frequency=1M VCC=V2 GND=GND OUT=CK\nR1 resistor ohms=10k 1=CK 2=GND\n");
    off.run(1e-4);
    CHECK(off.hertz("CK", 2.5, 1e-4) == 0);
    off.input("SW", "press", std::string(1, '\1'));
    off.run(1e-3);
    NEAR(off.hertz("CK", 2.5, 1e-4), 1e6, 0.02);
    off.input("SW", "press", std::string(1, '\0'));
    off.run(1e-3);
    CHECK(off.hertz("CK", 2.5, 1e-4) == 0);
}

void cd4007() {
    const std::string u = "U1 cd4007 VDD=VCC VSS=GND ";
    Bench a(k5V + u + "G1=IN P1D=OUT N1D=OUT\nR1 resistor ohms=10k 1=IN 2=GND\nC1 capacitor farads=1n 1=OUT 2=GND\n");
    a.run(1e-3);
    CHECK(a.v("OUT") > 4.99);
    // The datasheet: an N transistor with 5 V at its gate takes 1 mA at 0.4 V.
    Bench n(k5V + u + "G2=VCC N2S=GND N2D=D\nR1 resistor ohms=4.6k 1=VCC 2=D\n");
    n.run(1e-3);
    NEAR(n.v("D"), 0.4, 0.15);
    // A transmission gate: a P and an N side by side pass any voltage, here a third of the supply.
    Bench t(k9V + u + "G3=VCC N3S=A G2=GND P2D=D P2S=A D3=D\nRA resistor ohms=100k 1=VCC 2=A\nRB resistor ohms=100k 1=D 2=GND\n");
    t.run(1e-3);
    NEAR(t.v("D"), 4.5, 0.03);
}

void mc14521() {
    // Figure 7 of the datasheet, at 10 V: 7.8 kHz.
    Bench b("B battery volts=10 +=VCC -=GND\nG gnd 1=GND\n"
            "U1 mc14521 VDD=VCC VSS=GND VDD'=VCC VSS'=GND RESET=GND IN1=A OUT1=B IN2=B OUT2=C Q18=Q18 Q24=Q24\n"
            "RS resistor ohms=120k 1=A 2=N\nRT resistor ohms=56k 1=C 2=N\nC1 capacitor farads=1n 1=N 2=B\n");
    b.run(1e-3);
    NEAR(b.hertz("B", 5, 5e-3), 7800, 0.08);
    QUIET_BUT_SPARE_GATES(b);
    // Without RS the protection diodes of IN1 cut the swing short, and it is faster: 10.15 kHz.
    Bench bare("B battery volts=10 +=VCC -=GND\nG gnd 1=GND\n"
               "U1 mc14521 VDD=VCC VSS=GND VDD'=VCC VSS'=GND RESET=GND IN1=N OUT1=B IN2=B OUT2=C Q18=Q18 Q24=Q24\n"
               "RT resistor ohms=56k 1=C 2=N\nC1 capacitor farads=1n 1=N 2=B\n");
    bare.run(1e-3);
    NEAR(bare.hertz("B", 5, 5e-3), 10150, 0.16);
    Bench fast(k5V + "X1 clock frequency=4M OUT=CK\nU1 mc14521 VDD=VCC VSS=GND VDD'=VCC VSS'=GND RESET=R IN1=GND IN2=CK Q18=Q18\n"
                     "R1 resistor ohms=10k 1=R 2=GND\n");
    fast.run(0.01);
    NEAR(fast.hertz("Q18", 2.5, 0.5, 100000), 4e6 / (1 << 18), 0.01);
    // A reset stops the oscillator.
    Bench held("B battery volts=10 +=VCC -=GND\nG gnd 1=GND\n"
               "U1 mc14521 VDD=VCC VSS=GND VDD'=VCC VSS'=GND RESET=VCC IN1=A OUT1=B IN2=B OUT2=C Q18=Q18 Q24=Q24\n"
               "RS resistor ohms=120k 1=A 2=N\nRT resistor ohms=56k 1=C 2=N\nC1 capacitor farads=1n 1=N 2=B\n");
    held.run(1e-3);
    CHECK(held.hertz("B", 5, 5e-3) == 0);
}

// A chip with a driver on every input, to walk through its function table.
struct Table {
    Simulator sim;
    Module *chip;
    const ModuleInfo &info;
    struct Pins : Module {
        void start() override {}
        using Module::drive;
    };
    Pins *hand;
    std::vector<int> nets, mine;
    std::string frame; // the last message of the chip, such as what a display shows
    explicit Table(const char *module, double volts = 5, const std::string &params = "")
        : sim({.corner = Corner::Typ}), info(lib->info(module)) {
        std::string text = "B battery volts=" + std::to_string(volts) + " +=VCC -=GND\nG gnd 1=GND\nU1 " + module;
        if (!params.empty())
            text += " " + params;
        for (const PinInfo &p : info.pins)
            text += " " + p.name + "=" + (p.type == "power" || p.name == "VDD'" ? "VCC" :
                                          p.type == "ground" || p.name == "VSS'" ? "GND" : net(p.name));
        load_circuit(circuit(text + "\n"), "", *lib, {}, sim);
        auto own = std::make_unique<Pins>();
        hand = own.get();
        sim.on_emit = [this](int, std::string_view, std::span<const std::uint8_t> b) { frame.assign(b.begin(), b.end()); };
        const int id = sim.add_module("HAND", std::move(own), static_cast<int>(info.pins.size()));
        for (std::size_t i = 0; i < info.pins.size(); i++)
            if (info.pins[i].type == "in" || info.pins[i].type == "bidir" || info.pins[i].type == "sense") // a bus pin is driven only when asked
                sim.connect(id, static_cast<int>(i), sim.find_net(net(info.pins[i].name)));
        sim.start();
        for (const PinInfo &p : info.pins)
            if (p.type == "in")
                set(p.name, 0);
        run();
    }
    static std::string net(std::string pin) { // a net name may not hold '='
        std::replace(pin.begin(), pin.end(), '=', 'E');
        return "N_" + pin;
    }
    void run(double seconds = 20e-6) { sim.run_until(sim.now() + static_cast<Time>(seconds * 1e12)); }
    void set(const std::string &pin, bool v) { hand->drive(info.find_pin(pin), v, 0); }
    void put(const std::string &pin, bool v) { set(pin, v), run(); }
    void let_go(const std::string &pin) { hand->drive(info.find_pin(pin), Level::Z, 0); }
    void clock(const std::string &pin) { put(pin, 1), put(pin, 0); }
    std::string look() {
        sim.input(sim.find_module("U1"), "look", {});
        run(1e-9);
        return frame;
    }
    void bits(const std::string &name, int first, int count, unsigned v) {
        for (int i = 0; i < count; i++)
            set(name + std::to_string(first + i), v >> i & 1);
    }
    char at(const std::string &pin) {
        const Level l = sim.net_level(sim.find_net(net(pin)));
        return l == Level::Low ? '0' : l == Level::High ? '1' : l == Level::Z ? 'z' : 'x';
    }
    unsigned number(const std::string &name, int first, int count) {
        unsigned v = 0;
        for (int i = 0; i < count; i++)
            v |= unsigned(at(name + std::to_string(first + i)) == '1') << i;
        return v;
    }
    int count(const char *code) {
        int n = 0;
        for (const Warning &w : sim.warnings())
            n += w.code == code;
        return n;
    }
};

// The bare static LCD: a segment against the backplane darkens, one in phase stays clear, and DC is reported.
void static_lcd() {
    Table t("lcd-static-2digit");
    for (int i = 0; i < 32; i++) { // 32 Hz for half a second
        const bool phase = i % 2;
        t.set("COM1", phase), t.set("a1", !phase), t.set("b1", phase), t.set("g2", !phase);
        t.run(1.0 / 64);
    }
    const std::string dark = t.look();
    CHECK(dark.size() == 16);
    if (dark.size() == 16) {
        CHECK(static_cast<unsigned char>(dark[0]) > 240);  // a1
        CHECK(dark[1] == 0 && dark[2] == 0);                // b1 in phase, c1 open
        CHECK(static_cast<unsigned char>(dark[14]) > 240); // g2
    }
    CHECK(t.count("lcd-dc") == 0);
    t.set("COM1", 0), t.set("a1", 1), t.run(1.2);
    CHECK(t.count("lcd-dc") > 0);
}

// The 1.8 inch TFT board: the ST7735S on its own SPI lines, the SD card on others.
void tft_and_card() {
    Table t("tft-st7735", 3.3, "init_ms=1 read_us=10 write_us=20");
    auto spi = [&](const char *cs, const char *clk, const char *out, std::uint8_t b, const char *in = nullptr) {
        std::uint8_t got = 0;
        t.set(cs, 0);
        for (int i = 7; i >= 0; i--) {
            t.set(out, b >> i & 1), t.run(200e-9);
            t.set(clk, 1), t.run(200e-9);
            if (in)
                got = static_cast<std::uint8_t>(got << 1 | (t.at(in) == '1'));
            t.set(clk, 0), t.run(200e-9);
        }
        return got;
    };
    auto command = [&](std::uint8_t c, std::initializer_list<std::uint8_t> data = {}) {
        t.set("A0", 0), spi("CS", "SCK", "SDA", c);
        t.set("A0", 1);
        for (const std::uint8_t d : data)
            spi("CS", "SCK", "SDA", d);
        t.set("CS", 1);
    };
    auto dot = [&](int x, int y) {
        const std::string f = t.look();
        CHECK(f.size() == 6 + 128 * 160 * 3);
        const std::size_t i = 6 + 3 * static_cast<std::size_t>(y * 128 + x);
        return f.size() > i + 2 ? std::array<int, 3>{static_cast<unsigned char>(f[i]), static_cast<unsigned char>(f[i + 1]),
                                                     static_cast<unsigned char>(f[i + 2])} : std::array<int, 3>{};
    };
    t.set("CS", 1), t.set("SD_CS", 1), t.set("RESET", 0), t.run(20e-6);
    t.set("RESET", 1), t.run(6e-3);
    CHECK((dot(5, 5) == std::array<int, 3>{255, 255, 255})); // asleep: the glass lets the light through
    command(0x11), command(0x3a, {5}), command(0x36, {0xc0});
    command(0x2a, {0, 0, 0, 1}), command(0x2b, {0, 0, 0, 0});
    command(0x2c, {0xf8, 0x00, 0x07, 0xe0}); // red, then green
    command(0x29);
    CHECK((dot(0, 0) == std::array<int, 3>{255, 0, 0}) && (dot(1, 0) == std::array<int, 3>{0, 255, 0}));
    command(0x36, {0xc8}), command(0x2c, {0xf8, 0x00}); // BGR order: the same bytes give blue
    CHECK((dot(0, 0) == std::array<int, 3>{0, 0, 255}));
    command(0x21);
    CHECK((dot(1, 0) == std::array<int, 3>{255, 0, 255})); // inverted green
    CHECK(t.count("busy") == 0 && t.count("j1-closed") == 0);

    // The card: 80 clocks with CS high, CMD0, CMD8, ACMD41 until ready, then a block written and read back.
    t.set("SD_MOSI", 1);
    for (int i = 0; i < 80; i++)
        t.set("SD_SCK", 1), t.run(2e-6), t.set("SD_SCK", 0), t.run(2e-6);
    auto card = [&](std::uint8_t cmd, std::uint32_t arg, std::uint8_t crc, int extra = 0) {
        std::string r;
        for (const std::uint8_t b : {static_cast<std::uint8_t>(0x40 | cmd), static_cast<std::uint8_t>(arg >> 24),
                                     static_cast<std::uint8_t>(arg >> 16), static_cast<std::uint8_t>(arg >> 8),
                                     static_cast<std::uint8_t>(arg), crc})
            spi("SD_CS", "SD_SCK", "SD_MOSI", b);
        std::uint8_t got = 0xff;
        for (int i = 0; i < 8 && got == 0xff; i++)
            got = spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff, "SD_MISO");
        r += static_cast<char>(got);
        for (int i = 0; i < extra; i++)
            r += static_cast<char>(spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff, "SD_MISO"));
        return r;
    };
    CHECK(card(0, 0, 0x95) == "\x01");
    CHECK(card(8, 0x1aa, 0x87, 4) == std::string("\x01\0\0\x01\xaa", 5));
    std::string r;
    for (int i = 0; i < 50 && r != std::string(1, '\0'); i++) {
        card(55, 0, 0x01);
        r = card(41, 0x40000000, 0x01);
        t.run(100e-6);
    }
    CHECK(r == std::string(1, '\0'));
    CHECK(static_cast<unsigned char>(card(58, 0, 0x01, 4)[1]) == 0xc0); // ready, and SDHC
    CHECK(card(24, 7, 0x01) == std::string(1, '\0'));
    spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff), spi("SD_CS", "SD_SCK", "SD_MOSI", 0xfe);
    for (int i = 0; i < 512; i++)
        spi("SD_CS", "SD_SCK", "SD_MOSI", static_cast<std::uint8_t>(i * 7));
    spi("SD_CS", "SD_SCK", "SD_MOSI", 0), spi("SD_CS", "SD_SCK", "SD_MOSI", 0);
    CHECK((spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff, "SD_MISO") & 0x1f) == 0x05);
    int busy = 0;
    while (spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff, "SD_MISO") == 0 && busy < 1000)
        busy++;
    CHECK(busy > 0 && busy < 1000);
    CHECK(card(17, 7, 0x01) == std::string(1, '\0'));
    std::uint8_t token = 0xff;
    for (int i = 0; i < 200 && token == 0xff; i++)
        token = spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff, "SD_MISO");
    CHECK(token == 0xfe);
    bool same = true;
    for (int i = 0; i < 512; i++)
        same = same && spi("SD_CS", "SD_SCK", "SD_MOSI", 0xff, "SD_MISO") == static_cast<std::uint8_t>(i * 7);
    CHECK(same);
    t.set("SD_CS", 1), t.run(1e-6);
    CHECK(t.at("SD_MISO") == 'z');
    if (std::getenv("SHOW"))
        for (const Warning &w : t.sim.warnings())
            std::printf("%s %s\n", w.code.c_str(), w.message.c_str());
    CHECK(t.count("sd-power-up") == 0 && t.count("sd-clock") > 0); // 1.7 MHz before the card was ready

    // The card alone, in its socket, answers CMD0 and keeps DO free while CS is high.
    Table c("sd-card", 3.3);
    c.set("CS", 1), c.set("DI", 1);
    for (int i = 0; i < 80; i++)
        c.set("CLK", 1), c.run(3e-6), c.set("CLK", 0), c.run(3e-6);
    CHECK(c.at("DO") == 'z');
    std::uint8_t got = 0xff;
    c.set("CS", 0);
    for (const std::uint8_t b : {0x40, 0, 0, 0, 0, 0x95, 0xff, 0xff})
        for (int i = 7; i >= 0; i--) {
            c.set("DI", b >> i & 1), c.run(3e-6);
            c.set("CLK", 1), c.run(3e-6);
            got = static_cast<std::uint8_t>(got << 1 | (c.at("DO") == '1'));
            c.set("CLK", 0), c.run(3e-6);
        }
    CHECK(got == 0x01 && c.count("sd-power-up") == 0);
}

void tables() {
    for (const char *name : {"74ls76", "74ls112"}) {
        Table t(name);
        t.set("1PRE", 1), t.put("1CLR", 0);
        CHECK(t.at("1Q") == '0' && t.at("1QN") == '1');
        t.put("1CLR", 1), t.set("1J", 1), t.put("1K", 1);
        t.put("1CLK", 1);
        CHECK(t.at("1Q") == '0'); // nothing happens before the falling edge
        t.put("1CLK", 0);
        CHECK(t.at("1Q") == '1');
        t.clock("1CLK");
        CHECK(t.at("1Q") == '0');
        t.put("1K", 0), t.clock("1CLK"), t.clock("1CLK");
        CHECK(t.at("1Q") == '1');
        t.put("1J", 0), t.clock("1CLK");
        CHECK(t.at("1Q") == '1');
        t.put("1K", 1), t.clock("1CLK");
        CHECK(t.at("1Q") == '0');
        t.put("1CLR", 0), t.put("1PRE", 0);
        CHECK(t.at("1Q") == '1' && t.at("1QN") == '1');
    }
    {
        Table t("74ls157");
        for (int i = 1; i <= 4; i++)
            t.set(std::to_string(i) + "A", i & 1), t.set(std::to_string(i) + "B", i > 2);
        t.run();
        CHECK(t.at("1Y") == '1' && t.at("2Y") == '0' && t.at("3Y") == '1' && t.at("4Y") == '0');
        t.put("SELECT", 1);
        CHECK(t.at("1Y") == '0' && t.at("2Y") == '0' && t.at("3Y") == '1' && t.at("4Y") == '1');
        t.put("STROBE", 1);
        CHECK(t.at("3Y") == '0' && t.at("4Y") == '0');
    }
    {
        Table t("74hc574");
        t.bits("D", 0, 8, 0xa5), t.run(), t.clock("CLK"), t.bits("D", 0, 8, 0), t.run();
        CHECK(t.number("Q", 0, 8) == 0xa5);
        t.put("OE", 1);
        CHECK(t.at("Q0") == 'z');
        t.bits("D", 0, 8, 0x3c), t.run(), t.clock("CLK"), t.put("OE", 0); // it stores while it is off
        CHECK(t.number("Q", 0, 8) == 0x3c);
    }
    // Gate chips: every input pattern of gate 1, and that gate 2 is a second copy.
    struct GateChip {
        const char *name, *inputs;
        unsigned (*want)(unsigned, int); // output for the pattern of n inputs; 2 stands for off
    };
    const GateChip gate_chips[] = {
        {"74ls02", "AB", [](unsigned v, int) { return unsigned(v == 0); }},
        {"74ls08", "AB", [](unsigned v, int n) { return unsigned(v == (1u << n) - 1); }},
        {"74ls11", "ABC", [](unsigned v, int n) { return unsigned(v == (1u << n) - 1); }},
        {"74ls20", "ABCD", [](unsigned v, int n) { return unsigned(v != (1u << n) - 1); }},
        {"74ls27", "ABC", [](unsigned v, int) { return unsigned(v == 0); }},
        {"74ls86", "AB", [](unsigned v, int) { return unsigned(std::popcount(v) & 1); }},
        {"74ls132", "AB", [](unsigned v, int n) { return unsigned(v != (1u << n) - 1); }},
        {"74ls05", "A", [](unsigned v, int) { return v ? 0u : 2u; }}, // open collector: high is off
        {"74ls21", "ABCD", [](unsigned v, int n) { return unsigned(v == (1u << n) - 1); }},
        {"74ls03", "AB", [](unsigned v, int n) { return v == (1u << n) - 1 ? 0u : 2u; }},
        {"75452", "AB", [](unsigned v, int n) { return v == (1u << n) - 1 ? 0u : 2u; }},
        {"74c00", "AB", [](unsigned v, int n) { return unsigned(v != (1u << n) - 1); }},
        {"7406", "A", [](unsigned v, int) { return v ? 0u : 2u; }},
        {"74hc00", "AB", [](unsigned v, int n) { return unsigned(v != (1u << n) - 1); }},
        {"74hc14", "A", [](unsigned v, int) { return unsigned(v == 0); }},
        {"cd4070", "AB", [](unsigned v, int) { return unsigned(std::popcount(v) & 1); }},
        {"cd4081", "AB", [](unsigned v, int n) { return unsigned(v == (1u << n) - 1); }},
        {"cd4049", "A", [](unsigned v, int) { return unsigned(v == 0); }},
        {"cd4050", "A", [](unsigned v, int) { return v; }},
    };
    for (const GateChip &g : gate_chips) {
        Table t(g.name);
        const int n = static_cast<int>(std::strlen(g.inputs));
        bool good = true;
        for (unsigned v = 0; v < 1u << n; v++) {
            for (int i = 0; i < n; i++)
                t.set(std::string("1") + g.inputs[i], v >> i & 1), t.set(std::string("2") + g.inputs[i], ~v >> i & 1);
            t.run();
            const unsigned w = g.want(v, n), w2 = g.want(~v & ((1u << n) - 1), n);
            good &= t.at("1Y") == "01z"[w] && t.at("2Y") == "01z"[w2];
        }
        if (!good)
            std::printf("%s: ", g.name);
        CHECK(good);
    }
    for (const char *name : {"74ls125", "74ls126"}) {
        Table t(name);
        const bool on = name[6] == '6'; // the level of OE that turns a buffer on
        t.set("1OE", on), t.set("2OE", !on), t.set("1A", 1), t.put("2A", 1);
        CHECK(t.at("1Y") == '1' && t.at("2Y") == 'z');
        t.put("1A", 0);
        CHECK(t.at("1Y") == '0');
        t.put("1OE", !on);
        CHECK(t.at("1Y") == 'z');
    }
    {
        Table t("74ls90");
        t.set("R01", 1), t.put("R02", 1);
        CHECK(t.at("QA") == '0' && t.at("QD") == '0');
        t.put("R01", 0);
        for (int i = 0; i < 7; i++)
            t.clock("CKB");
        CHECK(t.at("QB") == '0' && t.at("QC") == '1' && t.at("QD") == '0'); // 7 counts of five make 2
        t.clock("CKA");
        CHECK(t.at("QA") == '1');
        t.clock("CKB"), t.clock("CKB"), t.clock("CKB");
        CHECK(t.at("QB") == '0' && t.at("QC") == '0' && t.at("QD") == '0'); // past 4 it starts again
        t.set("R91", 1), t.put("R92", 1);
        CHECK(t.at("QA") == '1' && t.at("QB") == '0' && t.at("QC") == '0' && t.at("QD") == '1');
    }
    for (const char *name : {"74ls161", "74ls163"}) {
        Table t(name);
        t.clock("CLK"); // CLR is low: both clear at the clock, the 161 already before
        CHECK(t.at("QA") == '0' && t.at("QD") == '0');
        t.set("CLR", 1), t.set("LOAD", 1), t.set("ENP", 1), t.put("ENT", 1);
        for (int i = 0; i < 15; i++)
            t.clock("CLK");
        CHECK(t.at("QA") == '1' && t.at("QD") == '1' && t.at("RCO") == '1');
        t.put("ENT", 0);
        CHECK(t.at("RCO") == '0');
        t.clock("CLK");
        CHECK(t.at("QA") == '1'); // ENT low holds the count
        t.put("ENT", 1), t.clock("CLK");
        CHECK(t.at("QA") == '0' && t.at("QD") == '0');
        t.set("A", 1), t.set("D", 1), t.put("LOAD", 0), t.clock("CLK"), t.put("LOAD", 1);
        CHECK(t.at("QA") == '1' && t.at("QB") == '0' && t.at("QD") == '1');
        t.put("CLR", 0);
        CHECK(t.at("QA") == (name[6] == '1' ? '0' : '1')); // only the 161 clears at once
        t.clock("CLK");
        CHECK(t.at("QA") == '0' && t.at("QD") == '0');
    }
    {
        Table t("74ls164");
        t.set("CLR", 1), t.set("A", 1), t.put("B", 1);
        t.clock("CLK"), t.clock("CLK"), t.clock("CLK");
        CHECK(t.at("QA") == '1' && t.at("QC") == '1' && t.at("QD") == '0');
        t.put("B", 0), t.clock("CLK");
        CHECK(t.at("QA") == '0' && t.at("QD") == '1' && t.at("QE") == '0');
        t.put("CLR", 0);
        CHECK(t.at("QD") == '0');
    }
    for (const char *name : {"74ls165", "74hc165"}) {
        Table t(name);
        const char *const in = "ABCDEFGH";
        for (int i = 0; i < 8; i++)
            t.set(std::string(1, in[i]), 0xa5 >> i & 1);
        t.run(); // SH/LD is low: the stages follow
        CHECK(t.at("QH") == '1' && t.at("QHN") == '0');
        t.put("SH/LD", 1), t.put("H", 0);
        CHECK(t.at("QH") == '1');
        t.clock("CLK");
        CHECK(t.at("QH") == '0'); // G
        t.put("CLK", 1); // CLKINH may rise only while CLK is high
        CHECK(t.at("QH") == '1'); // F
        t.put("CLKINH", 1), t.put("CLK", 0), t.clock("CLK");
        CHECK(t.at("QH") == '1'); // inhibited
        t.put("CLK", 1), t.put("CLKINH", 0), t.put("CLK", 0), t.clock("CLK");
        CHECK(t.at("QH") == '0'); // E
    }
    {
        Table t("74ls173");
        t.set("1D", 1), t.put("3D", 1), t.clock("CLK");
        CHECK(t.at("1Q") == '1' && t.at("2Q") == '0' && t.at("3Q") == '1');
        t.set("G1", 1), t.put("1D", 0), t.clock("CLK");
        CHECK(t.at("1Q") == '1');
        t.put("M", 1);
        CHECK(t.at("1Q") == 'z');
        t.put("M", 0), t.put("CLR", 1);
        CHECK(t.at("1Q") == '0' && t.at("3Q") == '0');
    }
    for (const char *name : {"74ls174", "74ls175", "74ls273"}) {
        Table t(name);
        CHECK(t.at("Q1") == '0' && t.at("Q4") == '0'); // CLR starts low
        t.put("CLR", 1), t.set("D1", 1), t.put("D4", 1), t.clock("CLK");
        CHECK(t.at("Q1") == '1' && t.at("Q2") == '0' && t.at("Q4") == '1');
        if (name[6] == '5')
            CHECK(t.at("QN1") == '0' && t.at("QN2") == '1');
        t.put("CLR", 0);
        CHECK(t.at("Q1") == '0');
    }
    {
        Table t("74ls191");
        t.set("B", 1), t.set("C", 1), t.put("D", 1); // LOAD starts low: 14 comes in at once
        CHECK(t.at("QA") == '0' && t.at("QB") == '1' && t.at("QD") == '1' && t.at("MAX/MIN") == '0');
        t.put("LOAD", 1), t.clock("CLK");
        CHECK(t.at("QA") == '1' && t.at("MAX/MIN") == '1' && t.at("RCO") == '0'); // the clock is low again
        t.put("CLK", 1);
        CHECK(t.at("RCO") == '1' && t.at("QA") == '0' && t.at("QD") == '0');
        t.put("CLK", 0), t.put("D/U", 1);
        CHECK(t.at("MAX/MIN") == '1'); // 0 going down
        t.clock("CLK");
        CHECK(t.at("QA") == '1' && t.at("QD") == '1');
    }
    {
        Table t("74ls193");
        t.set("UP", 1), t.set("DOWN", 1), t.set("LOAD", 1), t.put("CLR", 1);
        t.put("CLR", 0);
        for (int i = 0; i < 3; i++)
            t.put("UP", 0), t.put("UP", 1);
        CHECK(t.at("QA") == '1' && t.at("QB") == '1' && t.at("QC") == '0');
        t.put("DOWN", 0), t.put("DOWN", 1);
        CHECK(t.at("QA") == '0' && t.at("QB") == '1');
        t.set("A", 1), t.set("B", 1), t.set("C", 1), t.set("D", 1), t.put("LOAD", 0), t.put("LOAD", 1);
        CHECK(t.at("QD") == '1' && t.at("CO") == '1');
        t.put("UP", 0);
        CHECK(t.at("CO") == '0');
        t.put("UP", 1);
        CHECK(t.at("QA") == '0' && t.at("QD") == '0' && t.at("CO") == '1');
        t.put("DOWN", 0);
        CHECK(t.at("BO") == '0');
    }
    {
        Table t("74ls194");
        t.set("CLR", 1), t.set("A", 1), t.set("D", 1), t.set("S0", 1), t.put("S1", 1), t.clock("CLK");
        CHECK(t.at("QA") == '1' && t.at("QB") == '0' && t.at("QD") == '1');
        t.put("S1", 0), t.clock("CLK"); // right: SR (low) into QA
        CHECK(t.at("QA") == '0' && t.at("QB") == '1' && t.at("QD") == '0');
        t.set("S1", 1), t.set("S0", 0), t.put("SL", 1), t.clock("CLK"); // left: SL into QD
        CHECK(t.at("QA") == '1' && t.at("QB") == '0' && t.at("QD") == '1');
        t.put("S1", 0), t.clock("CLK"); // hold
        CHECK(t.at("QA") == '1' && t.at("QD") == '1');
    }
    {
        Table t("74ls85");
        t.bits("A", 0, 4, 9), t.bits("B", 0, 4, 9), t.put("IA=B", 1);
        CHECK(t.at("A=B") == '1' && t.at("A<B") == '0' && t.at("A>B") == '0');
        t.put("IA=B", 0);
        CHECK(t.at("A=B") == '0' && t.at("A<B") == '1' && t.at("A>B") == '1'); // no cascade input: both
        t.put("IA>B", 1);
        CHECK(t.at("A<B") == '0' && t.at("A>B") == '1');
        t.bits("B", 0, 4, 12), t.run();
        CHECK(t.at("A<B") == '1' && t.at("A>B") == '0' && t.at("A=B") == '0');
    }
    {
        Table t("74ls151");
        t.bits("D", 0, 8, 0x40), t.set("A", 0), t.set("B", 1), t.put("C", 1);
        CHECK(t.at("Y") == '1' && t.at("W") == '0');
        t.put("A", 1);
        CHECK(t.at("Y") == '0' && t.at("W") == '1');
        t.put("A", 0), t.put("G", 1);
        CHECK(t.at("Y") == '0');
    }
    {
        Table t("74ls153");
        t.set("1C2", 1), t.set("2C1", 1), t.put("B", 1);
        CHECK(t.at("1Y") == '1' && t.at("2Y") == '0');
        t.set("B", 0), t.put("A", 1);
        CHECK(t.at("1Y") == '0' && t.at("2Y") == '1');
        t.put("2G", 1);
        CHECK(t.at("2Y") == '0');
    }
    {
        Table t("74ls283");
        t.bits("A", 1, 4, 9), t.bits("B", 1, 4, 8), t.put("C0", 1);
        CHECK(t.number("S", 1, 4) == 2 && t.at("C4") == '1'); // 9 + 8 + 1 = 18
        t.bits("B", 1, 4, 3), t.put("C0", 0);
        CHECK(t.number("S", 1, 4) == 12 && t.at("C4") == '0');
    }
    {
        Table t("74ls280");
        CHECK(t.at("EVEN") == '1' && t.at("ODD") == '0');
        t.set("A", 1), t.set("E", 1), t.put("I", 1);
        CHECK(t.at("EVEN") == '0' && t.at("ODD") == '1');
    }
    {
        // With active-high data CN high means no carry in. S = 1001 adds and S = 0110 subtracts with a borrow.
        Table t("74ls181");
        const auto f = [&] { return t.number("F", 0, 4); };
        t.bits("A", 0, 4, 9), t.bits("B", 0, 4, 5), t.bits("S", 0, 4, 9), t.put("CN", 1);
        CHECK(f() == 14 && t.at("CN+4") == '1');
        t.bits("B", 0, 4, 8), t.run();
        CHECK(f() == 1 && t.at("CN+4") == '0' && t.at("G") == '0'); // 17
        t.bits("S", 0, 4, 6), t.put("CN", 0); // A minus B
        CHECK(f() == 1 && t.at("CN+4") == '0');
        t.bits("B", 0, 4, 9), t.put("CN", 1); // A minus B minus 1, equal: all ones
        CHECK(f() == 15 && t.at("A=B") == 'z' && t.at("P") == '0');
        t.bits("S", 0, 4, 11), t.bits("B", 0, 4, 12), t.put("M", 1); // A AND B
        CHECK(f() == 8 && t.at("A=B") == '0');
        t.bits("S", 0, 4, 0), t.run(); // NOT A
        CHECK(f() == 6);
    }
    {
        Table t("74ls47");
        const auto lit = [&] {
            unsigned v = 0;
            for (int i = 0; i < 7; i++)
                v |= unsigned(t.at(std::string(1, char('a' + i))) == '0') << i;
            return v;
        };
        t.set("LT", 1), t.put("RBI", 1);
        CHECK(lit() == 0x3f && t.at("BI/RBO") == '1');
        t.set("A", 1), t.put("B", 1);
        CHECK(lit() == 0x4f); // 3
        t.set("A", 0), t.set("B", 0), t.put("RBI", 0);
        CHECK(lit() == 0 && t.at("BI/RBO") == '0'); // a leading zero blanks and tells the next one
        t.put("LT", 0);
        CHECK(lit() == 0x7f && t.at("BI/RBO") == '1');
        t.put("BI/RBO", 0);
        CHECK(lit() == 0); // blanked from outside, over LT
    }
    {
        Table t("74ls670");
        t.bits("D", 1, 4, 5), t.set("WA", 1), t.put("GW", 0), t.put("GW", 1);
        t.bits("D", 1, 4, 10), t.set("WA", 0), t.put("WB", 1), t.put("GW", 0), t.put("GW", 1);
        t.set("RA", 1), t.put("GR", 0);
        CHECK(t.number("Q", 1, 4) == 5);
        t.set("RA", 0), t.put("RB", 1);
        CHECK(t.number("Q", 1, 4) == 10);
        t.bits("D", 1, 4, 3), t.put("GW", 0); // writing goes through to the word read
        CHECK(t.number("Q", 1, 4) == 3);
        t.put("GR", 1);
        CHECK(t.at("Q1") == 'z');
    }
    {
        Table t("74ls139");
        CHECK(t.at("1Y0") == '0' && t.at("1Y1") == '1' && t.at("2Y0") == '0');
        t.set("1A", 1), t.put("1B", 1);
        CHECK(t.at("1Y3") == '0' && t.at("1Y0") == '1');
        t.put("1G", 1);
        CHECK(t.at("1Y3") == '1');
    }
    {
        Table t("74hc595");
        t.set("SRCLR", 1), t.put("SER", 1);
        t.clock("SRCLK"), t.put("SER", 0), t.clock("SRCLK"), t.put("SER", 1), t.clock("SRCLK");
        t.clock("RCLK");
        CHECK(t.at("QA") == '1' && t.at("QB") == '0' && t.at("QC") == '1');
        for (int i = 0; i < 5; i++)
            t.clock("SRCLK");
        CHECK(t.at("QH'") == '1' && t.at("QA") == '1'); // the outputs wait for RCLK
        t.put("SRCLR", 0), t.put("SRCLR", 1);
        CHECK(t.at("QH'") == '0' && t.at("QC") == '1');
        t.put("OE", 1);
        CHECK(t.at("QA") == 'z');
        // With the clocks tied, the output register is one step behind the stages.
        t.put("OE", 0), t.put("SER", 1), t.set("SRCLK", 1), t.put("RCLK", 1), t.set("SRCLK", 0), t.put("RCLK", 0);
        CHECK(t.at("QA") == '0');
        t.set("SRCLK", 1), t.put("RCLK", 1);
        CHECK(t.at("QA") == '1' && t.at("QB") == '0');
    }
    {
        Table t("74hc541");
        t.set("A1", 1), t.put("A8", 1);
        CHECK(t.at("Y1") == '1' && t.at("Y2") == '0' && t.at("Y8") == '1');
        t.put("OE2", 1);
        CHECK(t.at("Y1") == 'z' && t.at("Y8") == 'z');
    }
    {
        Table t("cd4013");
        t.put("1S", 1);
        CHECK(t.at("1Q") == '1' && t.at("1QN") == '0');
        t.put("1R", 1);
        CHECK(t.at("1Q") == '1' && t.at("1QN") == '1'); // both high
        t.put("1S", 0);
        CHECK(t.at("1Q") == '0' && t.at("1QN") == '1');
        t.put("1R", 0), t.put("1D", 1), t.clock("1CLK");
        CHECK(t.at("1Q") == '1');
        t.put("1D", 0), t.clock("1CLK");
        CHECK(t.at("1Q") == '0');
    }
    {
        Table t("cd4027");
        t.put("2R", 1), t.put("2R", 0);
        t.set("2J", 1), t.put("2K", 1), t.clock("2CLK");
        CHECK(t.at("2Q") == '1');
        t.clock("2CLK");
        CHECK(t.at("2Q") == '0' && t.at("2QN") == '1');
        t.put("2J", 0), t.clock("2CLK");
        CHECK(t.at("2Q") == '0');
        t.set("2J", 1), t.put("2K", 0), t.clock("2CLK");
        CHECK(t.at("2Q") == '1');
    }
    for (const char *name : {"cd4020", "cd4024"}) {
        Table t(name);
        t.put("RESET", 1), t.put("RESET", 0);
        for (int i = 0; i < 9; i++)
            t.clock("CLK");
        CHECK(t.at("Q1") == '1' && t.at("Q4") == '1' && t.at("Q5") == '0'); // 9
        t.put("RESET", 1);
        CHECK(t.at("Q1") == '0' && t.at("Q4") == '0');
    }
    {
        Table t("cd4510");
        t.put("RESET", 1);
        CHECK(t.number("Q", 1, 4) == 0 && t.at("CO") == '0'); // U/D low: 0 is the last count going down
        t.put("RESET", 0), t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 9);
        t.put("U/D", 1), t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 0);
        t.bits("J", 1, 4, 9), t.put("PE", 1), t.put("PE", 0);
        CHECK(t.number("Q", 1, 4) == 9 && t.at("CO") == '0');
        t.put("CI", 1);
        CHECK(t.at("CO") == '1');
    }
    {
        Table t("cd4518");
        t.put("1RESET", 1), t.put("1RESET", 0), t.put("1EN", 1);
        for (int i = 0; i < 3; i++)
            t.clock("1CLK");
        CHECK(t.number("1Q", 1, 4) == 3);
        t.put("1EN", 0); // a falling EN while CLK is low counts too
        CHECK(t.number("1Q", 1, 4) == 4);
        t.put("1EN", 1);
        for (int i = 0; i < 6; i++)
            t.clock("1CLK");
        CHECK(t.number("1Q", 1, 4) == 0);
    }
    {
        Table t("cd4511");
        const auto lit = [&] {
            unsigned v = 0;
            for (int i = 0; i < 7; i++)
                v |= unsigned(t.at(std::string(1, char('a' + i))) == '1') << i;
            return v;
        };
        t.set("LT", 1), t.set("BI", 1), t.set("A", 1), t.put("B", 1);
        CHECK(lit() == 0x4f); // 3
        t.put("LE", 1), t.put("A", 0);
        CHECK(lit() == 0x4f); // held
        t.put("LE", 0);
        CHECK(lit() == 0x5b); // 2
        t.put("BI", 0);
        CHECK(lit() == 0);
        t.put("LT", 0);
        CHECK(lit() == 0x7f);
        t.set("LT", 1), t.set("BI", 1), t.set("B", 0), t.put("D", 1), t.put("B", 1);
        CHECK(lit() == 0); // 10 shows nothing
    }
    {
        Table t("cd4543");
        const auto lit = [&] {
            unsigned v = 0;
            for (int i = 0; i < 7; i++)
                v |= unsigned(t.at(std::string(1, char('a' + i))) == '1') << i;
            return v;
        };
        t.set("LD", 1), t.set("B", 1), t.put("C", 1);
        CHECK(lit() == 0x7d); // 6 with its tail
        t.put("PH", 1);
        CHECK(lit() == 0x02);
        t.put("BI", 1);
        CHECK(lit() == 0x7f); // blank, inverted
    }
    {
        Table t("74ls74");
        t.set("1PRE", 1), t.put("1CLR", 0);
        CHECK(t.at("1Q") == '0' && t.at("1QN") == '1');
        t.put("1CLR", 1), t.put("1D", 1);
        CHECK(t.at("1Q") == '0');
        t.put("1CLK", 1);
        CHECK(t.at("1Q") == '1' && t.at("1QN") == '0'); // at the rising edge
        t.put("1D", 0), t.put("1CLK", 0);
        CHECK(t.at("1Q") == '1');
        t.clock("1CLK");
        CHECK(t.at("1Q") == '0');
        t.put("1PRE", 0);
        CHECK(t.at("1Q") == '1');
        t.put("1CLR", 0);
        CHECK(t.at("1Q") == '1' && t.at("1QN") == '1');
    }
    {
        Table t("74ls368");
        t.bits("1A", 1, 4, 6), t.bits("2A", 1, 2, 1), t.run();
        CHECK(t.number("1Y", 1, 4) == 9 && t.number("2Y", 1, 2) == 2);
        t.put("1OE", 1);
        CHECK(t.at("1Y1") == 'z' && t.at("1Y4") == 'z' && t.at("2Y2") == '1');
        t.put("2OE", 1);
        CHECK(t.at("2Y1") == 'z');
    }
    for (const char *name : {"74ls244", "74ls240"}) {
        Table t(name);
        const unsigned flip = name[6] == '0' ? 15 : 0;
        t.bits("1A", 1, 4, 5), t.bits("2A", 1, 4, 3), t.run();
        CHECK(t.number("1Y", 1, 4) == (5 ^ flip) && t.number("2Y", 1, 4) == (3 ^ flip));
        t.put("2OE", 1);
        CHECK(t.at("2Y1") == 'z' && t.at("2Y4") == 'z' && t.number("1Y", 1, 4) == (5 ^ flip));
        t.put("1A4", 1);
        CHECK(t.at("1Y4") == (flip ? '0' : '1'));
    }
    {
        Table t("74ls245");
        t.put("DIR", 1), t.bits("A", 1, 8, 0xa5), t.run();
        CHECK(t.number("B", 1, 8) == 0xa5);
        for (int i = 1; i <= 8; i++)
            t.let_go("A" + std::to_string(i));
        t.put("DIR", 0), t.bits("B", 1, 8, 0x3c), t.run();
        CHECK(t.number("A", 1, 8) == 0x3c);
        t.put("OE", 1);
        CHECK(t.at("A1") == 'z' && t.at("A8") == 'z');
    }
    {
        Table t("74ls257");
        for (int i = 1; i <= 4; i++)
            t.set(std::to_string(i) + "A", i & 1), t.set(std::to_string(i) + "B", i > 2);
        t.run();
        CHECK(t.at("1Y") == '1' && t.at("2Y") == '0' && t.at("3Y") == '1' && t.at("4Y") == '0');
        t.put("SELECT", 1);
        CHECK(t.at("1Y") == '0' && t.at("2Y") == '0' && t.at("3Y") == '1' && t.at("4Y") == '1');
        t.put("OE", 1);
        CHECK(t.at("1Y") == 'z' && t.at("4Y") == 'z');
        t.put("OE", 0);
        CHECK(t.at("3Y") == '1' && t.at("2Y") == '0');
    }
    {
        Table t("74ls374");
        t.bits("D", 0, 8, 0x96), t.run(), t.clock("CLK"), t.bits("D", 0, 8, 0), t.run();
        CHECK(t.number("Q", 0, 8) == 0x96);
        t.put("OE", 1);
        CHECK(t.at("Q7") == 'z');
    }
    {
        Table t("74ls93");
        t.set("R01", 1), t.put("R02", 1);
        CHECK(t.at("QA") == '0' && t.at("QB") == '0' && t.at("QD") == '0');
        t.put("R01", 0);
        for (int i = 0; i < 3; i++)
            t.put("CKA", 1), t.put("CKA", 0);
        for (int i = 0; i < 5; i++)
            t.put("CKB", 1), t.put("CKB", 0);
        CHECK(t.at("QA") == '1' && t.at("QB") == '1' && t.at("QC") == '0' && t.at("QD") == '1');
        t.put("R01", 1);
        CHECK(t.at("QA") == '0' && t.at("QB") == '0' && t.at("QD") == '0');
    }
    for (const char *name : {"74hc4094", "cd4094"}) {
        Table t(name);
        t.set("OE", 1), t.put("STROBE", 1);
        for (int i = 7; i >= 0; i--)
            t.put("DATA", 0xa5 >> i & 1), t.put("CP", 1), t.put("CP", 0);
        CHECK(t.number("Q", 0, 8) == 0xa5 && t.at("QS1") == '1' && t.at("QS2") == '1');
        t.put("STROBE", 0), t.put("DATA", 0), t.put("CP", 1);
        CHECK(t.number("Q", 0, 8) == 0xa5 && t.at("QS1") == '0' && t.at("QS2") == '1'); // QS2 waits for the fall
        t.put("CP", 0);
        CHECK(t.at("QS2") == '0');
        t.put("STROBE", 1);
        CHECK(t.number("Q", 0, 8) == 0x4a);
        t.put("OE", 0);
        CHECK(t.at("Q0") == 'z' && t.at("QS1") == '0');
    }
    {
        Table t("74hc688");
        CHECK(t.at("P=Q") == '0');
        for (int i = 0; i < 8; i++) {
            t.bits("P", 0, 8, 0x5a), t.bits("Q", 0, 8, 0x5a ^ 1 << i), t.run();
            CHECK(t.at("P=Q") == '1');
        }
        t.bits("Q", 0, 8, 0x5a), t.run();
        CHECK(t.at("P=Q") == '0');
        t.put("G", 1);
        CHECK(t.at("P=Q") == '1');
    }
    {
        Table t("74hc138");
        t.set("G1", 1), t.put("A", 1);
        bool found = false;
        for (const PinInfo &p : t.info.pins)
            if (p.type == "out")
                found |= p.name == "Y1" ? t.at(p.name) == '0' : t.at(p.name) != '1';
        CHECK(found && t.at("Y1") == '0' && t.at("Y0") == '1');
    }
    {
        Table t("cd4030");
        t.put("1A", 1), CHECK(t.at("1Y") == '1');
        t.put("1B", 1), CHECK(t.at("1Y") == '0');
    }
    for (const double volts : {5.0, 12.0}) {
        Table t("cd4008", volts);
        bool good = true;
        for (unsigned i = 0; i < 512; i++) {
            t.bits("A", 1, 4, i & 15), t.bits("B", 1, 4, i >> 4 & 15), t.put("CIN", i >> 8);
            good &= t.number("S", 1, 4) + (t.at("COUT") == '1' ? 16 : 0) == (i & 15) + (i >> 4 & 15) + (i >> 8);
        }
        CHECK(good);
    }
    {
        Table t("cd4029");
        t.bits("J", 1, 4, 7), t.set("U/D", 1), t.put("PE", 1), t.put("PE", 0);
        CHECK(t.number("Q", 1, 4) == 7 && t.at("CO") == '1');
        t.clock("CLK"), t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 9 && t.at("CO") == '0');
        t.put("CI", 1), t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 9 && t.at("CO") == '1');
        t.put("CI", 0), t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 0);
        t.put("U/D", 0);
        CHECK(t.at("CO") == '0');
        t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 9);
        t.put("B/D", 1);
        for (int i = 0; i < 10; i++)
            t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 15);
    }
    {
        Table t("cd4035");
        t.set("T/C", 1), t.put("RESET", 1), t.put("RESET", 0);
        CHECK(t.number("Q", 1, 4) == 0);
        t.set("J", 1), t.put("K", 1), t.clock("CLK"), t.set("J", 0), t.put("K", 0), t.clock("CLK"); // a D input
        CHECK(t.number("Q", 1, 4) == 2);
        t.put("J", 1), t.clock("CLK"); // J = 1, K = 0 toggles
        CHECK(t.number("Q", 1, 4) == 5);
        t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 10);
        t.set("P/S", 1), t.bits("D", 1, 4, 9), t.run(), t.clock("CLK");
        CHECK(t.number("Q", 1, 4) == 9);
        t.put("T/C", 0);
        CHECK(t.number("Q", 1, 4) == 6);
    }
    {
        Table t("74c30", 12); // 74C runs from 3 to 15 V
        bool good = true;
        for (const unsigned v : {0x00u, 0x7fu, 0xfeu, 0xffu}) {
            for (int i = 0; i < 8; i++)
                t.set(std::string(1, char('A' + i)), v >> i & 1);
            t.run();
            good &= t.at("Y") == (v == 0xff ? '0' : '1');
        }
        CHECK(good);
    }
    {
        Table t("cd4512");
        t.bits("D", 0, 8, 0xa6), t.run();
        bool good = true;
        for (unsigned i = 0; i < 8; i++) {
            t.set("A", i & 1), t.set("B", i >> 1 & 1), t.put("C", i >> 2 & 1);
            good &= t.at("Z") == "01"[0xa6 >> i & 1];
        }
        CHECK(good);
        t.put("INH", 1);
        CHECK(t.at("Z") == '0');
        t.put("DIS", 1);
        CHECK(t.at("Z") == 'z');
    }
    {
        Table t("cd4015");
        t.put("RESET_A", 1), t.put("RESET_A", 0), t.put("RESET_B", 1), t.put("RESET_B", 0);
        auto q = [&](char r) {
            unsigned v = 0;
            for (int i = 0; i < 4; i++)
                v |= unsigned(t.at("Q" + std::to_string(i + 1) + r) == '1') << i;
            return v;
        };
        for (const bool d : {true, false, true, true}) // Q1 takes the data, Q4 the oldest
            t.put("DATA_A", d), t.clock("CLK_A");
        CHECK(q('A') == 0b1011 && q('B') == 0);
        t.put("DATA_B", 1), t.clock("CLK_B");
        CHECK(q('A') == 0b1011 && q('B') == 1);
        t.put("RESET_A", 1);
        CHECK(q('A') == 0 && q('B') == 1);
    }
    {
        Table t("8212");
        auto out = [&] { return t.number("DO", 1, 8); };
        t.set("DS1", 1), t.set("DS2", 0), t.set("CLR", 1), t.put("MD", 0); // an input port, not selected
        CHECK(t.at("DO1") == 'z' && t.at("INT") == '1');
        t.bits("DI", 1, 8, 0x5a), t.run(), t.clock("STB"); // the strobe latches and asks for service
        CHECK(t.at("DO1") == 'z' && t.at("INT") == '0');
        t.bits("DI", 1, 8, 0x00), t.set("DS1", 0), t.put("DS2", 1); // the processor reads it
        CHECK(out() == 0x5a && t.at("INT") == '0');
        t.set("DS1", 1), t.put("DS2", 0);
        CHECK(t.at("DO1") == 'z' && t.at("INT") == '1'); // the read ended the request
        t.put("MD", 1); // an output port: always on, and the selection latches
        t.bits("DI", 1, 8, 0x33), t.set("DS1", 0), t.put("DS2", 1), t.put("DS2", 0);
        CHECK(out() == 0x33);
        t.bits("DI", 1, 8, 0x44), t.run();
        CHECK(out() == 0x33);
        t.put("CLR", 0);
        CHECK(out() == 0);
    }
    {
        // A14 reaches the upper half of a 27C256.
        const std::filesystem::path image = std::filesystem::temp_directory_path() / "theseus-27c256.bin";
        {
            std::string bytes(0x8000, '\xff');
            bytes[0x3fff] = 0x24, bytes[0x7fff] = 0x42;
            std::ofstream(image, std::ios::binary) << bytes;
        }
        Table t("27c256", 5, "image=" + image.string());
        t.bits("A", 0, 15, 0x7fff), t.set("CE", 0), t.put("OE", 0);
        const unsigned high = t.number("D", 0, 8);
        t.put("A14", 0);
        CHECK(high == 0x42 && t.number("D", 0, 8) == 0x24);
        std::filesystem::remove(image);
    }
    {
        // TIR1000: a zero sends a pulse from the 7th to the 10th clock of its bit; a received pulse makes
        // U_RXD low for 16 clocks.
        Table t("tir1000");
        t.set("IR_RXD", 1), t.set("U_TXD", 1), t.put("RESET", 1), t.put("RESET", 0);
        std::string light;
        t.put("U_TXD", 0);
        for (int i = 0; i < 20; i++)
            t.clock("16XCLK"), light += t.at("IR_TXD");
        if (show)
            std::printf("%s\n", light.c_str());
        CHECK(light == "00000011100000000000");
        t.put("U_TXD", 1);
        CHECK(t.at("IR_TXD") == '0');
        t.put("IR_RXD", 0), t.put("IR_RXD", 1);
        CHECK(t.at("U_RXD") == '1');
        std::string data;
        for (int i = 0; i < 18; i++)
            t.clock("16XCLK"), data += t.at("U_RXD");
        CHECK(data == "000000000000000011");
    }
    {
        // WS2812B: the first 24 bits stay, the next ones go on reshaped, and a reset shows them.
        Table t("ws2812b");
        auto send = [&](unsigned v, bool check) {
            bool good = true;
            for (int i = 23; i >= 0; i--) {
                const bool one = v >> i & 1;
                // Times from the rise of DIN: DOUT follows from 0.3 µs, for 0.4 or 0.8 µs.
                t.set("DIN", 1), t.run(0.4e-6);
                if (!one)
                    t.set("DIN", 0);
                t.run(0.15e-6); // 0.55
                good &= !check || t.at("DOUT") == '1';
                t.run(0.25e-6); // 0.8
                t.set("DIN", 0), t.run(0.2e-6); // 1.0
                good &= !check || t.at("DOUT") == "01"[one];
                t.run(0.25e-6);
            }
            return good;
        };
        CHECK(send(0x10ff00, false) && t.at("DOUT") == '0'); // green 16, red 255, blue 0
        CHECK(send(0xa5c33c, true));
        t.run(20e-6);
        CHECK(t.look() == std::string(3, '\0')); // nothing shown before the reset
        t.run(40e-6);
        const std::string light = t.look();
        CHECK(light.size() == 3 && static_cast<unsigned char>(light[0]) == 255 && static_cast<unsigned char>(light[1]) == 97 &&
              light[2] == 0);
        CHECK(send(0x0000ff, false)); // a new frame starts with this LED again
        t.run(60e-6);
        CHECK(t.look() == std::string("\0\0\xff", 3));
    }
    {
        Table t("27c512");
        t.bits("A", 0, 16, 0xfedc), t.set("CE", 0), t.put("OE", 0);
        CHECK(t.number("D", 0, 8) == 0xff); // erased
        t.put("OE", 1);
        CHECK(t.at("D0") == 'z');
    }
    {
        Table t("cd4040");
        t.put("RESET", 1), t.put("RESET", 0);
        for (int i = 0; i < 1234; i++)
            t.clock("CLK");
        CHECK(t.number("Q", 1, 12) == 1234);
        t.put("RESET", 1);
        CHECK(t.number("Q", 1, 12) == 0);
    }
    {
        Table t("cd4515");
        t.put("STROBE", 1);
        bool good = true;
        for (unsigned i = 0; i < 16; i++) {
            t.bits("D", 1, 4, i), t.run();
            good &= t.number("S", 0, 16) == (0xffffu & ~(1u << i));
        }
        CHECK(good);
        t.put("STROBE", 0), t.bits("D", 1, 4, 3), t.run();
        CHECK(t.number("S", 0, 16) == 0x7fff); // it keeps the last one
        t.put("INHIBIT", 1);
        CHECK(t.number("S", 0, 16) == 0xffff);
    }
    { // data that changes with the clock
        Table t("74hc574");
        t.set("D0", 1), t.put("CLK", 1);
        CHECK(t.count("setup") == 1);
    }
}

void drivers() {
    const std::string two = k5V + "B battery volts=12 +=V12 -=GND\n";
    Bench uln(two + "U1 uln2003 GND=GND COM=V12 I1=IN O1=A I2=GND O2=B I3=VCC O3=C\n"
                    "S signal-generator shape=square hertz=1k amplitude=2.5 offset=2.5 +=IN -=GND\n"
                    "R1 resistor ohms=33 1=V12 2=A\nR2 resistor ohms=1k 1=V12 2=B\n"
                    "L1 inductor henries=10m ohms=100 1=V12 2=C\n");
    uln.run(250e-6);
    NEAR(uln.v("A"), 1.2, 0.15); // the datasheet has 1.2 V at 350 mA
    NEAR(uln.v("B"), 12, 0.01);
    NEAR(uln.v("C"), 0.85, 0.15);
    uln.run(500e-6);
    NEAR(uln.v("A"), 12, 0.01);
    QUIET(uln);

    Bench lamp(two + "U1 8t90 VCC=VCC GND=GND 1A=VCC 1Y=Y 2A=GND 2Y=Z\nR1 resistor ohms=1k 1=V12 2=A\nD1 led A=A K=Y\n"
                     "R2 resistor ohms=10k 1=V12 2=Z\n");
    lamp.run(1e-3);
    CHECK(lamp.v("Y") < 0.4 && lamp.light("D1", 0.01) > 100);
    NEAR(lamp.v("Z"), 12, 0.01);
    QUIET_BUT_SPARE_GATES(lamp);

    Table gate("cd4071");
    for (int i = 0; i < 4; i++) {
        gate.set("1A", i & 1), gate.put("1B", i & 2);
        CHECK(gate.at("1Y") == (i ? '1' : '0'));
    }
}

// Every operational amplifier amplifies ten times, follows a step as fast as its slew rate allows and reaches
// the voltages of its datasheet.
void amplifier_types() {
    struct Type {
        const char *name;
        double volts; // to each side
        int n;
        double slew, high, low;
    };
    for (const Type &t : std::initializer_list<Type>{
             {"lm2904", 12, 2, 0.3e6, 10.6, -12},   {"lm348", 15, 4, 0.5e6, 13.5, -13.3},  {"lm833", 15, 2, 7e6, 14, -14.4},
             {"tl052", 15, 2, 20e6, 13.9, -13.2},   {"tl082", 15, 2, 13e6, 13.5, -13.5},   {"lf353", 15, 2, 16e6, 13.5, -13.5},
             {"njm4560", 15, 2, 4e6, 14, -14},      {"lt1013", 15, 2, 0.4e6, 14, -15},     {"lt1078", 15, 2, 0.07e6, 14, -15},
             {"tlc272", 5, 2, 3.6e6, 3.9, -5},      {"tlc1078", 5, 2, 0.032e6, 4.1, -5},   {"tlc2201", 5, 1, 2.7e6, 4.8, -4.9},
             {"tle2227", 15, 2, 2.5e6, 13, -13.5},  {"op270", 15, 2, 2.4e6, 13.5, -13.5},  {"lm324", 12, 4, 0.3e6, 10.6, -12},
             {"mc1458", 15, 2, 0.5e6, 13.8, -13.2}, {"tca0372", 15, 2, 1.4e6, 14.2, -14.2}}) {
        if (show)
            std::printf("  %s\n", t.name);
        auto pin = [&](int i, const char *what) { return t.n == 1 ? std::string(what) : std::to_string(i) + what; };
        const std::string volts = std::to_string(t.volts), last = " " + pin(t.n, "");
        std::string text = "G gnd 1=GND\nB1 battery volts=" + volts + " +=P -=GND\nB2 battery volts=" + volts + " +=GND -=N\n";
        text += std::string("U1 ") + t.name + " V+=P V-=N " + pin(1, "+") + "=GND " + pin(1, "-") + "=M " + pin(1, "OUT") + "=OUT\n";
        text += "S signal-generator shape=square hertz=20 amplitude=0.2 +=IN -=GND\nR1 resistor ohms=10k 1=IN 2=M\nR2 resistor ohms=100k 1=M 2=OUT\n";
        text += std::string("U2 ") + t.name + " V+=P V-=N " + pin(t.n, "+") + "=STEP " + pin(t.n, "-") + "=F " + pin(t.n, "OUT") + "=F\n";
        text += "S2 signal-generator shape=square hertz=20 amplitude=1 +=STEP -=GND\nR3 resistor ohms=10k 1=F 2=GND\n";
        text += std::string("U3 ") + t.name + " V+=P V-=N " + pin(1, "+") + "=IN " + pin(1, "-") + "=GND " + pin(1, "OUT") + "=RAIL\n";
        Bench b(text);
        b.run(24e-3);
        NEAR(b.v("OUT"), -2, 0.03); // the bias current makes up to 30 mV
        NEAR(b.v("F"), 1, 0.01);
        NEAR(b.v("RAIL"), t.high, 0.04);
        b.run(1e-3 + 1 / t.slew); // half of the way from 1 V to -1 V
        CHECK(std::abs(b.v("F")) < 0.5);
        b.run(23e-3);
        NEAR(b.v("OUT"), 2, 0.03);
        NEAR(b.v("RAIL"), t.low, 0.04);
    }

    // The buffer makes a weak source strong.
    Bench b("G gnd 1=GND\nB1 battery volts=15 +=P -=GND\nB2 battery volts=15 +=GND -=N\n"
            "U1 ha5002 V1+=P V2+=P V1-=N V2-=N IN=IN OUT=OUT\nR1 resistor ohms=50 1=OUT 2=GND\n"
            "S signal-generator shape=square hertz=1M amplitude=5 ohms=50 +=IN -=GND\n");
    b.run(10.4e-6);
    NEAR(b.v("OUT"), 4.6, 0.05);
    b.run(0.5e-6);
    NEAR(b.v("OUT"), -4.6, 0.05);
    QUIET(b);
}

void comparators() {
    for (const char *name : {"lm339", "tlc339", "tlc393"}) {
        Bench b(k5V + "U1 " + name + " V+=VCC V-=GND 1+=IN 1-=HALF 1OUT=A 2+=HALF 2-=IN 2OUT=B\n"
                      "R1 resistor ohms=10k 1=VCC 2=HALF\nR2 resistor ohms=10k 1=HALF 2=GND\n"
                      "R3 resistor ohms=10k 1=VCC 2=A\nR4 resistor ohms=10k 1=VCC 2=B\n"
                      "S signal-generator shape=triangle hertz=1k amplitude=1.5 offset=2 +=IN -=GND\n");
        b.run(10e-3 + 300e-6);
        CHECK(b.v("A") > 4.9 && b.v("B") < 0.1);
        b.run(500e-6);
        CHECK(b.v("A") < 0.1 && b.v("B") > 4.9);
    }
    // The push-pull output needs no resistor, and gives 4 mA at 4.7 V.
    Bench b(k5V + "U1 tlc3702 V+=VCC V-=GND 1+=VCC 1-=HALF 1OUT=A 2+=GND 2-=HALF 2OUT=B\n"
                  "R1 resistor ohms=10k 1=VCC 2=HALF\nR2 resistor ohms=10k 1=HALF 2=GND\n"
                  "R3 resistor ohms=1.2k 1=GND 2=A\nR4 resistor ohms=1.2k 1=VCC 2=B\n");
    b.run(100e-6);
    NEAR(b.v("A"), 4.7, 0.01);
    NEAR(b.v("B"), 0.21, 0.1);
}

void references() {
    // As a zener diode, as a 5 V reference, and as a comparator that switches an LED at 2.5 V.
    const std::string supply = "G gnd 1=GND\nB battery volts=12 +=VCC -=GND\n";
    Bench b(supply + "U1 tl431 K=Z REF=Z A=GND\nR1 resistor ohms=1k 1=VCC 2=Z\n"
                     "U2 tl431 K=FIVE REF=M A=GND\nR2 resistor ohms=470 1=VCC 2=FIVE\nR3 resistor ohms=10k 1=FIVE 2=M\nR4 resistor ohms=10k 1=M 2=GND\n"
                     "C1 capacitor farads=10u 1=FIVE 2=GND\n"
                     "U3 tl431 K=K REF=IN A=GND\nR5 resistor ohms=1k 1=VCC 2=A\nD1 led A=A K=K\nS signal-generator shape=square hertz=100 amplitude=0.1 offset=2.495 +=IN -=GND\n");
    b.run(52e-3);
    NEAR(b.v("Z"), 2.495, 0.012);
    NEAR(b.v("FIVE"), 5.01, 0.012);
    CHECK(b.v("K") < 2.1 && b.light("D1", 1e-3) > 100);
    b.run(5e-3);
    CHECK(b.v("K") > 9);
    QUIET(b);

    // The module takes less current than it gives.
    Bench m(supply + "U1 78st105 VIN=IN VOUT=OUT GND=GND\nA ammeter +=VCC -=IN\nC1 electrolytic farads=100u +=OUT -=GND\nR1 resistor ohms=10 watts=5 1=OUT 2=GND\nR2 resistor ohms=10 watts=5 1=OUT 2=GND\n");
    m.run(20e-3);
    NEAR(m.v("OUT"), 5, 0.01);
    NEAR(m.read("A", 1e-3).value, 5.0 / 12 / 0.85, 0.05);
    QUIET(m);
}

void coupler_with_base() {
    const std::string text = k5V + "U1 4n26 A=A K=GND C=C E=GND B=B\nR1 resistor ohms=390 1=IN 2=A\nR2 resistor ohms=2.2k 1=VCC 2=C\n"
                                   "S signal-generator shape=square hertz=1k amplitude=2.5 offset=2.5 ohms=1 +=IN -=GND\n";
    Bench b(text);
    b.run(10.4e-3);
    CHECK(b.v("C") < 0.5); // 10 mA of light saturate it
    b.run(0.5e-3);
    CHECK(b.v("C") > 4.9);
    Bench half(text + "R3 resistor ohms=470k 1=B 2=GND\n");
    half.run(10.4e-3);
    CHECK(half.v("C") < 0.5);
    // A base tied to the emitter keeps the transistor off.
    Bench off(text + "R3 resistor ohms=1k 1=B 2=GND\n");
    off.run(10.4e-3);
    CHECK(off.v("C") > 4.9);
    // Without light its transistor is an ordinary one.
    Bench plain(k5V + "U1 4n26 A=GND K=GND C=C E=GND B=B\nR1 resistor ohms=100k 1=VCC 2=B\nR2 resistor ohms=1k 1=VCC 2=C\n");
    plain.run(1e-3);
    CHECK(plain.v("C") < 0.3);
}

// 7-segment displays: each lamp glows with its own segment and digit, and only those that the glass has.
void more_digits() {
    auto lit = [](const std::string &s) {
        std::string out;
        for (const char c : s)
            out += static_cast<unsigned char>(c) > 100 ? '1' : '0';
        return out;
    };
    { // HDSP-5721: every segment of both digits has its own pin, the anodes are common
        Bench b(k5V + "DS1 hdsp-5721 CA1=VCC CA2=VCC b1=R1 c1=R2 a2=R3 g2=R4 d2=R5\n"
                      "R1 resistor ohms=330 1=R1 2=GND\nR2 resistor ohms=330 1=R2 2=GND\nR3 resistor ohms=330 1=R3 2=GND\n"
                      "R4 resistor ohms=330 1=R4 2=GND\nR5 resistor ohms=330 1=R5 2=GND\n");
        b.run(1e-3);
        CHECK(lit(b.look("DS1", 1e-3)) == "0110000010010010"); // 1 and a line of 3
        QUIET(b);
    }
    { // HDSP-B05G: the first digit has only b and c
        Bench b(k5V + "DS1 hdsp-b05g DIG1=GND DIG2=VCC DIG3=VCC DIG4=VCC b=RB c=RC a=RA\n"
                      "R1 resistor ohms=330 1=VCC 2=RB\nR2 resistor ohms=330 1=VCC 2=RC\nR3 resistor ohms=330 1=VCC 2=RA\n");
        b.run(1e-3);
        const std::string s = lit(b.look("DS1", 1e-3));
        CHECK(s.size() == 26 && s == "11" + std::string(24, '0'));
        QUIET(b);
    }
    for (const char *name : {"3-digit-cathode-9mm", "4-digit-cathode-9mm"}) {
        Bench b(k5V + "DS1 " + name + " DIG1=VCC DIG2=GND DIG3=VCC e=RE\nR1 resistor ohms=330 1=VCC 2=RE\n" +
                (std::string(name)[0] == '4' ? "R9 resistor ohms=1k 1=VCC 2=DIG4\n" : ""));
        b.run(1e-3);
        const std::string s = lit(b.look("DS1", 1e-3));
        CHECK(s.size() == (name[0] == '3' ? 24u : 32u) && s.substr(8, 8) == "00001000" && s.find('1') == 12);
        QUIET(b);
    }
}

// RGB LEDs with four legs: each colour glows with its own current, in the order red, green, blue.
void rgb_leds() {
    for (const bool anode : {false, true}) {
        Bench b(k5V + (anode ? "D1 led-rgb-anode A=VCC R=RR G=GG B=BB\nR1 resistor ohms=330 1=RR 2=GND\n"
                               "R2 resistor ohms=330 1=GG 2=GND\nR3 resistor ohms=330 1=BB 2=VCC\n"
                             : "D1 led-rgb-cathode K=GND R=RR G=GG B=BB\nR1 resistor ohms=330 1=VCC 2=RR\n"
                               "R2 resistor ohms=330 1=VCC 2=GG\nR3 resistor ohms=330 1=BB 2=GND\n"));
        b.run(1e-3);
        const std::string s = b.look("D1", 1e-3);
        CHECK(s.size() == 3);
        if (s.size() == 3) {
            const int r = static_cast<unsigned char>(s[0]), g = static_cast<unsigned char>(s[1]), bl = static_cast<unsigned char>(s[2]);
            if (show)
                std::printf("%d %d %d\n", r, g, bl);
            CHECK(r > g && g > 100 && bl == 0); // 9 and 6 mA
        }
        QUIET(b);
    }
}

// The current ratio of optocouplers, with 10 mA in the LED and 5 V on the transistor.
void coupler_ratios() {
    const struct {
        const char *name, *pins;
        double least, most;
    } couplers[] = {{"ps2561", "", 0.8, 4}, {"tcet1102", "", 0.63, 1.25}, {"cny17-3", " B=B", 1, 2}, {"til111", " B=B", 0.125, 1}};
    for (const auto &c : couplers) {
        Bench b(k5V + "U1 " + c.name + " A=A K=K C=C E=GND" + c.pins + "\nR1 resistor ohms=390 1=VCC 2=A\n" +
                "AF ammeter +=K -=GND\nAC ammeter +=VCC -=C\n");
        b.run(1e-3);
        const double ratio = b.read("AC", 1e-4).value / b.read("AF", 1e-4).value;
        if (show)
            std::printf("%s: %.2f\n", c.name, ratio);
        CHECK(ratio > c.least && ratio < c.most);
        QUIET(b);
    }
}

// The LM338 gives 2.5 A, and the P3NK60ZFP switches 0.75 A; a 75452 sinks 250 mA.
void power_switches() {
    Bench r("P battery volts=12 +=IN -=GND\nG gnd 1=GND\nU1 lm338 watts=25 IN=IN OUT=OUT ADJ=ADJ\n"
            "R1 resistor ohms=240 1=OUT 2=ADJ\nR2 resistor ohms=720 1=ADJ 2=GND\nRL resistor ohms=8 watts=5 1=OUT 2=GND\nRM resistor ohms=8 watts=5 1=OUT 2=GND\nRN resistor ohms=8 watts=5 1=OUT 2=GND\nRO resistor ohms=8 watts=5 1=OUT 2=GND\n");
    r.run(1e-3);
    NEAR(r.v("OUT"), 5, 0.02);
    QUIET(r);

    const std::string fet = "P battery volts=10 +=VP -=GND\nG gnd 1=GND\nQ1 p3nk60zfp D=D G=GATE S=GND\n"
                            "RL resistor ohms=20 watts=5 1=VP 2=D\nRM resistor ohms=20 watts=5 1=VP 2=D\n";
    Bench on(fet + "B battery volts=10 +=GATE -=GND\n");
    on.run(1e-3);
    CHECK(on.v("D") > 2 && on.v("D") < 3); // 3.2 ohms when on
    QUIET(on);
    Bench off(fet + "R0 resistor ohms=10k 1=GATE 2=GND\n");
    off.run(1e-3);
    CHECK(off.v("D") > 9.99);
    QUIET(off);

    Bench d(k5V + "U1 75452 VCC=VCC GND=GND 1A=VCC 1B=VCC 1Y=Y 2A=GND 2B=GND\nR1 resistor ohms=20 watts=2 1=VCC 2=Y\n");
    d.run(1e-4);
    CHECK(d.v("Y") < 0.6);
    QUIET(d);
}

// MAX232: the pump makes about +-8 V from 5 V, the drivers swing to it, and the receivers read it back.
void rs232() {
    Hands b(k5V + Hands::keys({"TX"}) + R"(
        U1 max232 VCC=VCC GND=GND C1+=C1P C1-=C1M C2+=C2P C2-=C2M V+=VP V-=VM T1IN=TX T1OUT=LINE R1IN=LINE R1OUT=RX T2IN=GND T2OUT=LINE2 R2IN=OPEN
        C1 capacitor farads=1u 1=C1P 2=C1M
        C2 capacitor farads=1u 1=C2P 2=C2M
        C3 capacitor farads=1u 1=VP 2=VCC
        C4 capacitor farads=1u 1=GND 2=VM
        RL resistor ohms=3k 1=LINE2 2=GND)");
    b.run(20e-3);
    if (show)
        std::printf("V+ %.2f V- %.2f line %.2f\n", b.v("VP"), b.v("VM"), b.v("LINE"));
    CHECK(b.v("VP") > 7.5 && b.v("VM") < -7.5);
    CHECK(b.v("LINE2") > 5 && b.v("LINE2") < 9); // with 3 kΩ and the receiver's 5 kΩ
    b.set("TX", true, 1e-3);
    CHECK(b.v("LINE") < -5 && b.v("RX") > 3);
    b.set("TX", false, 1e-3);
    CHECK(b.v("LINE") > 5 && b.v("RX") < 0.5);
    QUIET(b);
}

// TLC271 as a follower: the bias pin trades speed for current.
void bias_select() {
    double rises[3];
    int k = 0;
    for (const char *bias : {"GND", "HALF", "VCC"}) {
        Bench b(k5V + "SG signal-generator shape=square hertz=1k amplitude=1 offset=2.5 ohms=1 +=IN -=GND\n"
                      "U1 tlc271 V+=VCC V-=GND +=IN -=OUT OUT=OUT BIAS=" + bias + "\nA ammeter +=VCC -=VDD\n"
                      "R1 resistor ohms=100k 1=VCC 2=HALF\nR2 resistor ohms=100k 1=HALF 2=GND\n");
        b.run(2e-3);
        // the time to cross 2.5 V after the edge, from 1.5 V
        double t = 0;
        while (b.v("OUT") < 2.5 && t < 1e-3)
            b.run(1e-7), t += 1e-7;
        rises[k++] = t;
        QUIET(b);
    }
    if (show)
        std::printf("rises %g %g %g\n", rises[0], rises[1], rises[2]);
    CHECK(rises[0] < rises[1] && rises[1] < rises[2]);
    CHECK(rises[2] > 20e-6 && rises[0] < 2e-6); // 0.03 and 3.6 V/µs
}

// NVT2008 between 3.3 V and 5 V: either side pulls both low, and the A side stays below 3.3 V.
void level_translator() {
    const std::string text = k5V + "P battery volts=3.3 +=V3 -=GND\n"
        "U1 nvt2008 GND=GND VREFA=V3 VREFB=EN EN=EN A1=A1 B1=B1 A2=A2 B2=B2\n"
        "RE resistor ohms=200k 1=VCC 2=EN\nRA resistor ohms=10k 1=V3 2=A1\nRB resistor ohms=10k 1=VCC 2=B1\n"
        "RA2 resistor ohms=10k 1=V3 2=A2\nRB2 resistor ohms=10k 1=VCC 2=B2\n";
    Bench idle(text);
    idle.run(1e-4);
    NEAR(idle.v("A1"), 3.3, 0.02);
    NEAR(idle.v("B1"), 5, 0.02);
    Bench a(text + "S1 resistor ohms=1 1=A1 2=GND\n");
    a.run(1e-4);
    CHECK(a.v("B1") < 0.2 && a.v("B2") > 4.9);
    Bench bside(text + "S1 resistor ohms=1 1=B2 2=GND\n");
    bside.run(1e-4);
    CHECK(bside.v("A2") < 0.2 && bside.v("A1") > 3.2);
    Bench push(text + "S1 battery volts=5 +=B1 -=GND\n");
    push.run(1e-4);
    CHECK(push.v("A1") < 3.4);
    Bench off(text + "S1 resistor ohms=1 1=A1 2=GND\nR9 resistor ohms=1 1=EN 2=GND\n");
    off.run(1e-4);
    CHECK(off.v("B1") > 4.9);
}

// Both halves of a 556 as astables, a bridge rectifier with its filter, and a TDA2822M with a gain of 39 dB.
void more_analog() {
    Bench t(k5V + R"(
        U1 lm556 VCC=VCC GND=GND 1TR=T1 1THR=T1 1DIS=D1 1R=VCC 1Q=Q1 2TR=T2 2THR=T2 2DIS=D2 2R=VCC 2Q=Q2
        R1 resistor ohms=1k 1=VCC 2=D1
        R2 resistor ohms=10k 1=D1 2=T1
        C1 capacitor farads=100n 1=T1 2=GND
        R3 resistor ohms=1k 1=VCC 2=D2
        R4 resistor ohms=10k 1=D2 2=T2
        C2 capacitor farads=10n 1=T2 2=GND)");
    t.run(10e-3);
    NEAR(t.hertz("Q1", 2, 0.02), 1 / (0.693 * 21e3 * 100e-9), 0.03);
    NEAR(t.hertz("Q2", 2, 0.02), 1 / (0.693 * 21e3 * 10e-9), 0.03);
    QUIET(t);

    Bench r("G gnd 1=GND\nS signal-generator shape=sine hertz=50 amplitude=10 ohms=0.5 +=A -=B\n"
            "D1 db102 AC1=A AC2=B +=P -=GND\nC1 electrolytic farads=1000u +=P -=GND\nR1 resistor ohms=1k 1=P 2=GND\n");
    r.run(0.2);
    NEAR(r.v("P"), 8.6, 0.05); // the peak, less two diodes, less the ripple

    Bench a("G gnd 1=GND\nB battery volts=6 +=VS -=GND\n"
            "U1 tda2822m VS=VS GND=GND IN1+=IN IN1-=F1 OUT1=O1 IN2+=GND IN2-=F2 OUT2=O2\n"
            "C1 electrolytic farads=100u +=F1 -=GND\nC2 electrolytic farads=100u +=F2 -=GND\n"
            "S signal-generator shape=sine hertz=1k amplitude=0.01 +=IN -=GND\n"
            "C3 electrolytic farads=470u +=O1 -=SPK\nR1 resistor ohms=8 1=SPK 2=GND\n");
    a.run(4); // the capacitor at IN- takes about a second to charge
    double low = 1e9, high = -1e9;
    for (int i = 0; i < 200; i++) {
        a.run(1e-5);
        low = std::min(low, a.v("SPK")), high = std::max(high, a.v("SPK"));
    }
    NEAR((high - low) / 2, 0.01 * 89, 0.05);
    NEAR(a.v("O2"), 3, 0.05); // the output rests at half the supply
}

void analog_mux() {
    // Each channel of a multiplexer has its own voltage; COM goes to 100k, and must follow the chosen one.
    {
        std::string text = k5V + "U1 74hc4051 VCC=VCC GND=GND VEE=GND COM=COM S0=S0 S1=S1 S2=S2 E=E";
        for (int i = 0; i < 8; i++)
            text += " Y" + std::to_string(i) + "=Y" + std::to_string(i);
        text += "\nR0 resistor ohms=100k 1=COM 2=GND\n";
        for (int i = 0; i < 8; i++)
            text += "B" + std::to_string(i + 2) + " battery volts=0." + std::to_string(i + 1) + " +=Y" + std::to_string(i) + " -=GND\n";
        for (const char *pin : {"S0", "S1", "S2", "E"})
            text += std::string("R") + pin + " resistor ohms=1 1=" + pin + " 2=" + (pin[1] == '0' ? "VCC" : "GND") + "\n";
        Bench m(text);
        m.run(1e-6);
        NEAR(m.v("COM"), 0.2, 0.01); // S0 high: channel 1
        QUIET(m);
    }
    // The 4053 with VEE at -5 V passes a negative voltage; the 4052 switches both sections together.
    Bench n(k5V + "B1 battery volts=5 +=GND -=VEE\nB2 battery volts=3 +=GND -=NEG\n"
                  "U1 74hc4053 VCC=VCC GND=GND VEE=VEE X0=NEG X1=VCC X=X A=GND B=GND C=GND E=GND Y0=VCC Y=Y Z0=GND Z1=GND\n"
                  "R1 resistor ohms=100k 1=X 2=GND\nR2 resistor ohms=100k 1=Y 2=GND\n"
                  "U2 74hc4052 VCC=VCC GND=GND VEE=GND X3=VCC Y3=VCC X=PX Y=PY S0=VCC S1=VCC E=GND\n"
                  "R3 resistor ohms=100k 1=PX 2=GND\nR4 resistor ohms=100k 1=PY 2=GND\n");
    n.run(1e-6);
    NEAR(n.v("X"), -3.0, 0.01);
    NEAR(n.v("Y"), 5.0, 0.01);
    NEAR(n.v("PX"), 5.0, 0.01);
    NEAR(n.v("PY"), 5.0, 0.01);
}

void cmos_analog() {
    // The CD4538 makes pulses of R C at any supply: 10k and 100n give 1 ms, half of the 500 Hz trigger.
    for (const char *volts : {"5", "12"}) {
        const std::string half = volts[0] == '5' ? "2.5" : "6";
        Bench b("G gnd 1=GND\nB battery volts=" + std::string(volts) + " +=VCC -=GND\n"
                "S signal-generator shape=square hertz=500 amplitude=" + half + " offset=" + half + " ohms=1 +=T -=GND\n"
                "U1 cd4538 VDD=VCC VSS=GND 1+TR=T 1-TR=VCC 1RESET=VCC 1Q=Q 1CX=CX 1RXCX=RC 2+TR=GND 2-TR=VCC 2RESET=GND\n"
                "R1 resistor ohms=10k 1=VCC 2=RC\nC1 capacitor farads=100n 1=RC 2=CX\n");
        b.run(4e-3);
        int on = 0;
        for (int i = 0; i < 4000; i++) {
            b.run(1e-6);
            on += b.v("Q") > 1;
        }
        NEAR(on / 4000.0, 0.5, 0.03);
        QUIET(b);
    }
    // The CD4053 at 10 V with VEE at -5 V passes -3 V.
    Bench n("G gnd 1=GND\nB battery volts=10 +=VCC -=GND\nB1 battery volts=5 +=GND -=VEE\nB2 battery volts=3 +=GND -=NEG\n"
            "U1 cd4053 VDD=VCC VSS=GND VEE=VEE X0=NEG X1=VCC X=X A=GND B=VCC C=GND INH=GND Y1=VCC Y=Y Z0=GND Z1=GND\n"
            "R1 resistor ohms=100k 1=X 2=GND\nR2 resistor ohms=100k 1=Y 2=GND\n"
            "U2 cd4051 VDD=VCC VSS=GND VEE=GND Y5=VCC COM=M A=VCC B=GND C=VCC INH=GND\nR3 resistor ohms=100k 1=M 2=GND\n");
    n.run(10e-6);
    NEAR(n.v("X"), -3.0, 0.02);
    NEAR(n.v("Y"), 10.0, 0.03);
    NEAR(n.v("M"), 10.0, 0.03);
}

void one_shot() {
    // 10k and 100n make pulses of 0.37 ms. Triggers every millisecond give a duty of 0.37; every 0.2 ms each
    // trigger comes before the pulse ends, so Q stays high.
    for (const char *hz : {"1k", "5k"}) {
        Bench b(k5V + "S signal-generator shape=square hertz=" + std::string(hz) + " amplitude=2.5 offset=2.5 ohms=1 +=T -=GND\n"
                      "U1 74ls123 VCC=VCC GND=GND 1A=GND 1B=T 1CLR=VCC 1Q=Q 1QN=QN 1CEXT=CX 1REXT/CEXT=RC 2A=VCC 2B=GND 2CLR=GND\n"
                      "R1 resistor ohms=10k 1=VCC 2=RC\nC1 capacitor farads=100n 1=RC 2=CX\n");
        b.run(2e-3);
        int on = 0;
        for (int i = 0; i < 4000; i++) {
            b.run(1e-6);
            on += b.v("Q") > 2.5;
        }
        NEAR(on / 4000.0, hz[0] == '1' ? 0.37 : 1.0, 0.05);
        QUIET(b);
    }
}

void receiver_dac_pwm() {
    // MECL 10K at its usual supply: VCC at ground, VEE at -5.2 V, outputs into 510 ohms to VEE.
    for (const char *in : {"0.9", "1.75"}) {
        Bench e("G gnd 1=GND\nB1 battery volts=5.2 +=GND -=VEE\n"
                "B2 battery volts=" + std::string(in) + " +=GND -=A\n"
                "U1 mc10116 VCC1=GND VCC2=GND VEE=VEE AIN=A AINN=VBB VBB=VBB AOUT=Y AOUTN=YN BINN=VBB CINN=VBB\n"
                "R1 resistor ohms=510 1=Y 2=VEE\nR2 resistor ohms=510 1=YN 2=VEE\n");
        e.run(1e-6);
        NEAR(e.v("VBB"), -1.29, 0.05);
        const bool high = in[0] == '0';
        NEAR(e.v("Y"), high ? -0.9 : -1.7, 0.08);
        NEAR(e.v("YN"), high ? -1.7 : -0.9, 0.08);
        QUIET(e);
    }

    // The MC10125 from ECL levels to TTL: A high, B low, C open (low), D through its inverting input (high).
    Bench t("G gnd 1=GND\nB1 battery volts=5.2 +=GND -=VEE\nB2 battery volts=5 +=VCC -=GND\n"
            "B3 battery volts=0.9 +=GND -=HI\nB4 battery volts=1.75 +=GND -=LO\n"
            "U1 mc10125 VCC=VCC GND=GND VEE=VEE VBB=VBB AIN=HI AINN=VBB BIN=LO BINN=VBB DIN=VBB DINN=LO "
            "AOUT=A BOUT=B COUT=C DOUT=D\n");
    t.run(1e-6);
    NEAR(t.v("VBB"), -1.29, 0.05);
    CHECK(t.v("A") > 2.5 && t.v("B") < 0.5 && t.v("C") < 0.5 && t.v("D") > 2.5);
    QUIET(t);

    // The MC10531 as a toggle (D1 from Q1N) at 1 MHz on CC, and the second one held by S2.
    Bench f("G gnd 1=GND\nB1 battery volts=5.2 +=GND -=VEE\nB2 battery volts=0.9 +=GND -=HI\n"
            "S signal-generator shape=square hertz=1M amplitude=0.4 offset=-1.3 ohms=50 +=CLK -=GND\n"
            "U1 mc10531 VCC1=GND VCC2=GND VEE=VEE CC=CLK D1=Q1N Q1=Q1 Q1N=Q1N S2=HI Q2=Q2 Q2N=Q2N\n"
            "R1 resistor ohms=510 1=Q1 2=VEE\nR2 resistor ohms=510 1=Q1N 2=VEE\n"
            "R3 resistor ohms=510 1=Q2 2=VEE\nR4 resistor ohms=510 1=Q2N 2=VEE\n");
    int changes = 0;
    bool was = false;
    for (int i = 0; i < 2000; i++) {
        f.run(5e-9);
        const bool now = f.v("Q1") > -1.3;
        changes += i > 0 && now != was;
        was = now;
    }
    CHECK(changes >= 9 && changes <= 11); // 10 µs at 1 MHz: 10 rising edges of the clock
    NEAR(f.v("Q2"), -0.9, 0.08);
    NEAR(f.v("Q2N"), -1.7, 0.08);
    QUIET(f);

    // The TDA1543 from a counter: BCK at 250 kHz, WS from Q5 (16 bits a word) and DATA from Q1 or Q2,
    // which gives the words AAAAH and 6666H to both channels. 0.5 mA out of VREF adds 1 mA of bias to each.
    for (const char *q : {"Q1", "Q2"}) {
        Bench d(k5V + "S signal-generator shape=square hertz=250k amplitude=2.5 offset=2.5 ohms=1 +=BCK -=GND\n"
                      "U1 cd4040 VDD=VCC VSS=GND CLK=BCK RESET=GND Q5=WS " + std::string(q) + "=DATA\n"
                      "U2 tda1543 VDD=VCC GND=GND BCK=BCK WS=WS DATA=DATA AOL=L AOR=R VREF=REF\n"
                      "R1 resistor ohms=1k 1=VCC 2=L\nR2 resistor ohms=1k 1=VCC 2=R\nR3 resistor ohms=4.4k 1=REF 2=GND\n");
        d.run(2e-3);
        const double code = q[1] == '1' ? -21846 : 26214, sink = 2.3e-3 * (code + 32768) / 65536;
        NEAR(d.v("REF"), 2.2, 0.02);
        NEAR(5 - d.v("L"), (sink + 1e-3) * 1e3, 0.03);
        NEAR(d.v("R"), d.v("L"), 0.01);
        QUIET(d);
    }

    // The UCC3581 at the conditions of its datasheet: 19.5 kHz, with VC at 2 V half way up the ramp.
    Bench u("G gnd 1=GND\nB battery volts=10 +=VDD -=GND\n"
            "U1 ucc3581 VDD=VDD GND=GND CT=CT RT1=RT1 RT2=RT2 REF=REF VC=VC DCMIN=GND SS=SS ISEN=GND SYNC=GND OUT=OUT GT=GT\n"
            "R1 resistor ohms=680k 1=RT1 2=GND\nR2 resistor ohms=12k 1=CT 2=RT2\nC1 capacitor farads=750p 1=CT 2=GND\n"
            "C2 capacitor farads=1u 1=REF 2=GND\nC3 capacitor farads=1n 1=SS 2=GND\n"
            "R3 resistor ohms=10k 1=REF 2=VC\nR4 resistor ohms=10k 1=VC 2=GND\n");
    u.run(3e-3);
    NEAR(u.v("REF"), 4.0, 0.02);
    CHECK(u.v("GT") < 0.5); // VDD is above 8.2 V: the preregulator is off
    NEAR(u.hertz("OUT", 5, 2e-3), 19.5e3, 0.08);
    int on = 0;
    for (int i = 0; i < 2000; i++) {
        u.run(1e-6);
        on += u.v("OUT") > 5;
    }
    NEAR(on / 2000.0, 27.9 / 50.4, 0.08); // the ramp takes 2/3 of its rise time to reach VC
    QUIET(u);

    // With VC under the valley of the ramp every cycle is skipped; DCMIN then makes no pulses either.
    Bench k("G gnd 1=GND\nB battery volts=10 +=VDD -=GND\n"
            "U1 ucc3581 VDD=VDD GND=GND CT=CT RT1=RT1 RT2=RT2 REF=REF VC=VC DCMIN=DM SS=SS ISEN=GND SYNC=GND OUT=OUT\n"
            "R1 resistor ohms=680k 1=RT1 2=GND\nR2 resistor ohms=12k 1=CT 2=RT2\nC1 capacitor farads=750p 1=CT 2=GND\n"
            "C2 capacitor farads=1u 1=REF 2=GND\nC3 capacitor farads=1n 1=SS 2=GND\n"
            "R3 resistor ohms=30k 1=REF 2=VC\nR4 resistor ohms=5k 1=VC 2=GND\n"
            "R5 resistor ohms=27k 1=REF 2=DM\nR6 resistor ohms=10k 1=DM 2=GND\n");
    k.run(3e-3);
    CHECK(k.hertz("OUT", 5, 1e-3) == 0);
    QUIET(k);
}

void quad_timer() {
    // Four timers in a ring, each starts the next: the running light of the datasheet.
    Bench b(k5V + R"(
        U1 ne558 VCC=VCC GND=GND RESET=RST TRA=START OUTA=O1 TIMA=T1 TRB=O1 OUTB=O2 TIMB=T2 TRC=O2 OUTC=O3 TIMC=T3 TRD=O3 OUTD=O4 TIMD=T4
        S1 button 1=START 2=VCC
        R12 resistor ohms=10k 1=START 2=O4
        R11 resistor ohms=10k 1=VCC 2=RST
        C6 capacitor farads=1u 1=RST 2=GND
        R1 resistor ohms=10k 1=VCC 2=T1
        C1 capacitor farads=100n 1=T1 2=GND
        R2 resistor ohms=20k 1=VCC 2=T2
        C2 capacitor farads=100n 1=T2 2=GND
        R3 resistor ohms=10k 1=VCC 2=T3
        C3 capacitor farads=100n 1=T3 2=GND
        R4 resistor ohms=10k 1=VCC 2=T4
        C4 capacitor farads=100n 1=T4 2=GND
        R5 resistor ohms=1k 1=VCC 2=O1
        R6 resistor ohms=1k 1=VCC 2=O2
        R7 resistor ohms=1k 1=VCC 2=O3
        R8 resistor ohms=1k 1=VCC 2=O4
        X1 ne558 VCC=VCC GND=GND RESET=VCC TRA=PULSE OUTA=ONE TIMA=T5 TRB=VCC TRC=VCC TRD=VCC
        S signal-generator shape=square hertz=100 amplitude=2.5 offset=2.5 +=PULSE -=GND
        R9 resistor ohms=10k 1=VCC 2=T5
        C5 capacitor farads=100n 1=T5 2=GND
        R10 resistor ohms=1k 1=VCC 2=ONE
    )");
    b.run(15e-3);
    for (const char *out : {"O1", "O2", "O3", "O4"})
        CHECK(b.v(out) < 0.2); // at rest the outputs are low
    b.input("S1", "press", std::string(1, '\1'));
    b.run(1e-4);
    b.input("S1", "press", std::string(1, '\0'));
    // One edge at the input gives one pulse of R * C.
    while (b.v("ONE") > 2.5)
        b.run(1e-6);
    while (b.v("ONE") < 2.5 && b.sim.now() < 50 * kMs)
        b.run(1e-6);
    const Time from = b.sim.now();
    while (b.v("ONE") > 2.5 && b.sim.now() < 50 * kMs)
        b.run(1e-6);
    NEAR(static_cast<double>(b.sim.now() - from) * 1e-12, 1e-3, 0.02);
    std::string seen;
    for (int i = 0; i < 400; i++) {
        b.run(50e-6);
        for (char c = '1'; c <= '4'; c++)
            if (b.v((std::string("O") + c).c_str()) > 2.5 && (seen.empty() || seen.back() != c))
                seen += c;
    }
    CHECK(seen.find("12341234") != std::string::npos);
}

void switching_regulators() {
    // The circuits of the datasheets. Down from 12 V to 5 V:
    Bench down(R"(
        G gnd 1=GND
        B battery volts=12 +=VIN -=GND
        C0 electrolytic farads=100u +=VIN -=GND
        U1 mc34063 VCC=VIN GND=GND IPK=S SWC=S DRC=S SWE=SW TC=TC FB=FB
        R0 resistor ohms=0.33 watts=1 1=VIN 2=S
        CT capacitor farads=470p 1=TC 2=GND
        D1 1n5817 A=GND K=SW
        L1 inductor henries=220u ohms=0.2 1=SW 2=OUT
        C1 electrolytic farads=470u +=OUT -=GND
        R1 resistor ohms=1.2k 1=FB 2=GND
        R2 resistor ohms=3.6k 1=OUT 2=FB
        RL resistor ohms=25 watts=2 1=OUT 2=GND
    )");
    down.run(40e-3);
    NEAR(down.v("OUT"), 5, 0.03);
    QUIET(down);
    // Up from 5 V to 12 V:
    Bench up(R"(
        G gnd 1=GND
        B battery volts=5 +=VIN -=GND
        C0 electrolytic farads=100u +=VIN -=GND
        U1 mc34063 VCC=VIN GND=GND IPK=S SWC=SW DRC=D SWE=GND TC=TC FB=FB
        R0 resistor ohms=0.33 watts=1 1=VIN 2=S
        R3 resistor ohms=180 1=S 2=D
        L1 inductor henries=170u ohms=0.2 1=S 2=SW
        D1 1n5817 A=SW K=OUT
        CT capacitor farads=1.5n 1=TC 2=GND
        C1 electrolytic farads=330u +=OUT -=GND
        R1 resistor ohms=2.2k 1=FB 2=GND
        R2 resistor ohms=18.9k 1=OUT 2=FB
        RL resistor ohms=240 watts=2 1=OUT 2=GND
    )");
    up.run(80e-3);
    NEAR(up.v("OUT"), 12, 0.03);
    QUIET(up);

    // The oscillator alone: 33 kHz with 1 nF.
    Bench alone("G gnd 1=GND\nB battery volts=5 +=VIN -=GND\nU1 mc34063 VCC=VIN GND=GND IPK=VIN TC=TC FB=VIN\nCT capacitor farads=1n 1=TC 2=GND\n");
    NEAR(alone.hertz("TC", 0.8, 1e-3), 33e3, 0.1);

    for (const char *name : {"max660", "max665"}) {
        Bench inverter(std::string("G gnd 1=GND\nB battery volts=5 +=V -=GND\nU1 ") + name +
                       " V+=V GND=GND LV=GND CAP+=A CAP-=B OUT=OUT\nC1 electrolytic farads=150u +=A -=B\nC2 electrolytic farads=150u +=GND -=OUT\n"
                       "R1 resistor ohms=50 1=GND 2=OUT\n");
        inverter.run(60e-3);
        NEAR(inverter.v("OUT"), -4.45, 0.03); // 0.65 V less at 100 mA, so about 0.57 at 89 mA
        Bench doubler(std::string("G gnd 1=GND\nB battery volts=5 +=V -=GND\nU1 ") + name +
                      " V+=OUT GND=V LV=GND CAP+=A CAP-=B OUT=GND\nC1 electrolytic farads=10u +=A -=B\nC2 electrolytic farads=10u +=OUT -=GND\n"
                      "R1 resistor ohms=10k 1=GND 2=OUT\n");
        doubler.run(30e-3);
        NEAR(doubler.v("OUT"), 10, 0.02);
        NEAR(doubler.hertz("A", 7.5, 4e-3), 5000, 0.2);
    }

    // A battery of 3 V takes over when the 12 V disappear.
    Bench spare(R"(
        G gnd 1=GND
        B1 battery volts=12 +=MAIN -=GND
        S1 switch closed=true 1=IN1 2=MAIN
        R5 resistor ohms=10k 1=IN1 2=GND
        B2 battery volts=3 +=CELL -=GND
        U1 tl499 IN1=IN1 IN2=CELL SWIN=SW ICTRL=I GND=GND PGND=GND OUT=OUT REF=REF
        L1 inductor henries=50u ohms=0.1 1=CELL 2=SW
        R1 resistor ohms=150 1=I 2=GND
        R2 resistor ohms=14k 1=OUT 2=REF
        R3 resistor ohms=4.7k 1=REF 2=GND
        C1 electrolytic farads=100u +=OUT -=GND
        C2 capacitor farads=10n 1=OUT 2=REF
        RL resistor ohms=500 1=OUT 2=GND
    )");
    spare.run(60e-3);
    NEAR(spare.v("OUT"), 5.05, 0.03);
    spare.input("S1", "press", std::string(1, '\0'));
    spare.run(60e-3);
    CHECK(spare.v("IN1") < 0.5);
    NEAR(spare.v("OUT"), 4.96, 0.03);
}

void loudspeaker() {
    const std::string text = "G gnd 1=GND\nB battery volts=9 +=VCC -=GND\nU1 lm386 V+=VCC GND=GND +=IN -=GND OUT=OUT BYPASS=BYP GAIN1=G1 GAIN8=G8\n"
                             "C1 electrolytic farads=220u +=OUT -=SP\nR1 resistor ohms=8 watts=1 1=SP 2=GND\nC2 capacitor farads=47n 1=OUT 2=Z\nR2 resistor ohms=10 1=Z 2=GND\n"
                             "C3 electrolytic farads=10u +=BYP -=GND\n";
    auto swing = [](Bench &b) {
        double top = -100, bottom = 100;
        for (int i = 0; i < 200; i++) {
            b.run(10e-6);
            top = std::max(top, b.v("SP")), bottom = std::min(bottom, b.v("SP"));
        }
        return top - bottom;
    };
    Bench b(text + "S signal-generator hertz=1k amplitude=50m +=IN -=GND\n");
    b.run(0.3);
    NEAR(b.v("OUT"), 4.5, 0.25); // rests at half of the supply
    NEAR(swing(b), 2 * 0.05 * 20, 0.12);
    Bench loud(text + "S signal-generator hertz=1k amplitude=5m +=IN -=GND\nC4 electrolytic farads=10u +=G1 -=G8\n");
    loud.run(0.3);
    NEAR(swing(loud), 2 * 0.005 * 200, 0.2);
}

void bus_receivers() {
    Bench b(k5V + "U1 75c189 VCC=VCC GND=GND 1A=IN 1Y=OUT 2Y=IDLE 3A=IN 3Y=SLOW\nU2 75c189 type=189 VCC=VCC GND=GND 1A=IN 1Y=OLD\n"
                  "S signal-generator shape=triangle hertz=100 amplitude=10 +=IN -=GND\n");
    b.run(1e-3);
    CHECK(b.level("IDLE") == Level::High); // an open input
    auto crossing = [&](const char *net, bool rise) {
        const Level want = level(!rise);
        while (b.level(net) == want)
            b.run(1e-6);
        while (b.level(net) != want)
            b.run(1e-6);
        return b.v("IN");
    };
    NEAR(crossing("OUT", true), 1.97, 0.05);
    NEAR(crossing("OUT", false), 1.0, 0.06);
    NEAR(crossing("OLD", true), 1.28, 0.05);
    NEAR(crossing("OLD", false), 0.95, 0.06);

    Table bus("26s12");
    bus.put("I0", 1);
    CHECK(bus.at("B0") == '0' && bus.at("Z0") == '1');
    bus.put("E2", 1);
    CHECK(bus.at("B0") != '0');
    Table nor("ds8836");
    for (int i = 0; i < 4; i++) {
        nor.set("3A", i & 1), nor.put("3B", i & 2);
        CHECK(nor.at("3Y") == (i ? '0' : '1'));
    }
}

void successive_approximation() {
    Table t("dm2504");
    auto clock = [&] { t.put("CP", 0), t.put("CP", 1); };
    auto value = [&] {
        int v = 0;
        for (int i = 11; i >= 0; i--)
            v = v * 2 + (t.at("Q" + std::to_string(i)) == '1');
        return v;
    };
    for (int wanted : {0, 1, 1234, 2048, 4095}) {
        t.set("S", 0), clock(), t.set("S", 1);
        CHECK(value() == 0x7ff && t.at("CC") == '1');
        // The comparator says whether the trial, in which a low bit counts, is still below the input.
        for (int i = 11; i >= 0; i--) {
            CHECK(t.at("CC") == '1');
            t.set("D", wanted >> i & 1);
            clock();
            CHECK(t.at("DO") == (wanted >> i & 1 ? '1' : '0'));
        }
        CHECK(value() == wanted && t.at("CC") == '0' && (t.at("Q11_N") == '1') == (wanted < 2048));
        clock();
        CHECK(value() == wanted);
        t.put("E", 1);
        CHECK(t.at("Q11") == '1');
        t.put("E", 0);
    }
}

// A Z80 whose CTC interrupts it every 8192 clocks; each time a counter goes out to a 82C55, and a LED behind
// Darlington transistors shows one of its bits.
void small_computer() {
    const std::map<int, std::vector<int>> program = {
        {0x00, {0x31, 0x00, 0x81, 0xed, 0x5e, 0x3e, 0x01, 0xed, 0x47, // LD SP,8100 / IM 2 / LD A,1 / LD I,A
                0x3e, 0x80, 0xd3, 0x43,                               // all ports are outputs
                0xaf, 0xd3, 0x00, 0x3e, 0xa5, 0xd3, 0x00, 0x3e, 0x20, 0xd3, 0x00, // vector 0, timer of 256 * 32
                0xfb, 0x76, 0x18, 0xfd}},                             // EI / HALT / JR
        {0x40, {0x04, 0x78, 0xd3, 0x40, 0xfb, 0xed, 0x4d}},           // INC B / LD A,B / OUT (40),A / EI / RETI
        {0x100, {0x40, 0x00}}};
    std::vector<char> rom(32768, '\xff');
    for (const auto &[at, bytes] : program)
        for (std::size_t i = 0; i < bytes.size(); i++)
            rom[static_cast<std::size_t>(at) + i] = static_cast<char>(bytes[i]);
    std::ofstream("small_computer.bin", std::ios::binary).write(rom.data(), static_cast<std::streamsize>(rom.size()));

    std::string text = k5V + "Y clock frequency=4M OUT=CLK\nU1 z80 CLK=CLK RESET=RESET INT=INT NMI=VCC WAIT=VCC BUSRQ=VCC M1=M1 MREQ=MREQ "
                             "IORQ=IORQ RD=RD WR=WR VCC=VCC GND=GND";
    auto bus = [&](const char *pin, const char *net, int n) {
        for (int i = 0; i < n; i++)
            text += " " + std::string(pin) + std::to_string(i) + "=" + net + std::to_string(i);
    };
    bus("A", "A", 16), bus("D", "D", 8);
    text += "\nU2 28c256 image=small_computer.bin CE=ROM OE=RD WE=VCC VCC=VCC GND=GND";
    bus("A", "A", 15), bus("D", "D", 8);
    text += "\nU3 62256 CS=RAM OE=RD WE=WR VCC=VCC GND=GND";
    bus("A", "A", 15), bus("D", "D", 8);
    text += "\nU4 z80-ctc CE=A6 CS0=A0 CS1=A1 M1=M1 IORQ=IORQ RD=RD RESET=RESET CLK=CLK INT=INT IEI=VCC CLK/TRG0=GND "
            "CLK/TRG1=GND CLK/TRG2=GND CLK/TRG3=GND VCC=VCC GND=GND";
    bus("D", "D", 8);
    text += "\nU5 82c55 CS=PPI A0=A0 A1=A1 RD=RD WR=WR RESET=NRESET PA0=P0 PA1=P1 VCC=VCC GND=GND";
    bus("D", "D", 8);
    text += "\nU6 74ls04 1A=A15 1Y=NA15 2A=A6 2Y=NA6 3A=RESET 3Y=NRESET VCC=VCC GND=GND\n"
            "U7 74ls32 1A=A15 1B=MREQ 1Y=ROM 2A=NA15 2B=MREQ 2Y=RAM 3A=NA6 3B=IORQ 3Y=PPI VCC=VCC GND=GND\n"
            "R1 resistor ohms=4.7k 1=VCC 2=INT\nR2 resistor ohms=10k 1=VCC 2=RESET\nC1 capacitor farads=100n 1=RESET 2=GND\n"
            "U8 uln2003 I1=P1 O1=K GND=GND COM=VCC\nR3 resistor ohms=330 1=VCC 2=A\nD1 led A=A K=K\n";
    Bench b(text);
    b.run(5e-3);
    NEAR(b.hertz("P0", 2, 0.1), 4e6 / 8192 / 2, 0.001);
    NEAR(b.hertz("K", 2.5, 0.1), 4e6 / 8192 / 4, 0.001);
    QUIET_BUT_SPARE_GATES(b);
}

int main(int argc, char **argv) {
    Library library;
    library.scan(argc > 1 ? argv[1] : "modules");
    lib = &library;
    if (argc > 6 && std::string(argv[2]) == "--trace") {
        trace(argv + 3, argc - 3);
        return 0;
    }
    const std::pair<const char *, void (*)()> tests[] = {{"dividers", dividers},     {"transistors", transistors},
                                                         {"timers", timers},         {"regulators", regulators}, {"selectors", selectors}, {"fixed_regulator", fixed_regulator}, {"current_limit", current_limit}, {"serial_bridge", serial_bridge},
                                                         {"amplifiers", amplifiers}, {"couplers", couplers},   {"switched_capacitors", switched_capacitors},
                                                         {"pio", pio},               {"shorts", shorts},
                                                         {"ttl_gates", ttl_gates},   {"open_collectors", open_collectors},
                                                         {"schmitt_oscillators", schmitt_oscillators},
                                                         {"linear_inverters", linear_inverters}, {"cd4007", cd4007}, {"crystals", crystals},
                                                         {"mc14521", mc14521},       {"tables", tables}, {"drivers", drivers}, {"small_computer", small_computer},
                                                         {"amplifier_types", amplifier_types},        {"comparators", comparators},
                                                         {"references", references},        {"coupler_with_base", coupler_with_base}, {"coupler_ratios", coupler_ratios}, {"rgb_leds", rgb_leds}, {"more_digits", more_digits}, {"tft_and_card", tft_and_card}, {"static_lcd", static_lcd}, {"rs232", rs232}, {"bias_select", bias_select}, {"level_translator", level_translator}, {"power_switches", power_switches},
                                                         {"quad_timer", quad_timer}, {"more_analog", more_analog}, {"receiver_dac_pwm", receiver_dac_pwm}, {"one_shot", one_shot}, {"cmos_analog", cmos_analog}, {"analog_mux", analog_mux},        {"switching_regulators", switching_regulators},
                                                         {"loudspeaker", loudspeaker},      {"bus_receivers", bus_receivers},
                                                         {"successive_approximation", successive_approximation},
                                                         {"analog_switches", analog_switches}, {"encoders", encoders}, {"function_generator", function_generator}, {"relays", relays},
                                                         {"phase_locked_loop", phase_locked_loop}, {"keyboard", keyboard},
                                                         {"isolation", isolation}, {"sound_generator", sound_generator},
                                                         {"led_driver", led_driver}, {"pulse_width_outputs", pulse_width_outputs},
                                                         {"displays", displays}, {"sounds", sounds}};
    for (const auto &[name, test] : tests) {
        if (argc > 2 && std::string(argv[2]) != name)
            continue;
        if (show)
            std::printf("%s\n", name);
        try {
            test();
        } catch (const std::exception &e) {
            failures++;
            std::printf("%s: %s\n", name, e.what());
        }
    }
    std::printf("%s\n", failures ? "FAILED" : "parts ok");
    return failures != 0;
}
