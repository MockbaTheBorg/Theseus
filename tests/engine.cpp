// Engine, gates and wiring rules. SPDX-License-Identifier: AGPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

#include "circuit.h"
#include "supplies.h"
#include "theseus/recorder.h"

using namespace theseus;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

struct Probe : Module {
    int calls = 0;
    Time last = -1;
    Edge edge = Edge::Both;
    int pins = 1;
    void start() override {
        for (int i = 0; i < pins; i++)
            sensitive(i, edge);
    }
    void on_change() override {
        calls++;
        last = now();
    }
    using Module::drive;
    using Module::bus;
    using Module::changed_at;
    using Module::drive_bus;
    using Module::fill_bus;
    using Module::in;
    using Module::sample;
    using Module::sensitive;
};

struct Pair { // two modules on the same nets
    Simulator sim{{}};
    Probe *a, *b;
    explicit Pair(int pins = 1, Edge edge = Edge::Both) {
        auto pa = std::make_unique<Probe>(), pb = std::make_unique<Probe>();
        a = pa.get();
        b = pb.get();
        a->pins = b->pins = pins;
        b->edge = edge;
        int ia = sim.add_module("A", std::move(pa), pins), ib = sim.add_module("B", std::move(pb), pins);
        for (int i = 0; i < pins; i++) {
            int n = sim.add_net("N" + std::to_string(i));
            sim.connect(ia, i, n);
            sim.connect(ib, i, n);
        }
        sim.start();
    }
};

void delays() {
    Pair p;
    p.a->drive(0, false, 0);
    p.sim.run_until(ns(1));
    p.a->drive(0, true, ns(10)); // inertial: cancelled by the next line
    p.sim.run_until(ns(5));
    p.a->drive(0, false, ns(10));
    p.sim.run_until(ns(50));
    CHECK(p.b->in(0) == Level::Low && p.b->calls == 1);

    p.a->drive(0, Level::High, ns(10), Strength::Strong, DelayMode::Transport);
    p.a->drive(0, Level::Low, ns(12), Strength::Strong, DelayMode::Transport);
    p.sim.run_until(ns(61));
    CHECK(p.b->in(0) == Level::High);
    p.sim.run_until(ns(70));
    CHECK(p.b->in(0) == Level::Low && p.b->last == ns(62));
}

void bus_is_one_call() {
    Pair p(8);
    p.a->drive_bus(0, 8, 0xff, ns(3));
    p.sim.run_until(ns(10));
    CHECK(p.b->calls == 1);
}

void edges() {
    Pair p(1, Edge::Rise);
    p.a->drive(0, true, 0); // from undriven: not an edge
    p.sim.run_until(ns(1));
    CHECK(p.b->calls == 0);
    p.a->drive(0, false, 0);
    p.sim.run_until(ns(2));
    p.a->drive(0, true, 0);
    p.sim.run_until(ns(3));
    CHECK(p.b->calls == 1);
}

void strengths_and_conflicts() {
    Pair p;
    p.a->drive(0, Level::High, 0, Strength::Weak);
    p.sim.run_until(ns(1));
    CHECK(p.b->in(0) == Level::High);
    p.b->drive(0, Level::Low, 0); // open collector against a pull-up
    p.sim.run_until(ns(2));
    CHECK(p.b->in(0) == Level::Low && p.sim.warnings().empty());
    p.a->drive(0, Level::High, 0);
    p.sim.run_until(ns(5));
    CHECK(p.b->in(0) == Level::X && p.sim.warnings().empty()); // short overlaps are normal
    p.sim.run_until(ns(50));
    auto w = p.sim.warnings();
    CHECK(w.size() == 1 && w[0].code == "bus-conflict");
    p.b->drive(0, Level::Z, 0);
    p.sim.run_until(ns(60));
    CHECK(p.b->in(0) == Level::High);
}

void setup_check() {
    Pair p(8);
    p.a->drive_bus(0, 8, 0x5a, ns(1), false); // on its way, not valid yet
    p.sim.run_until(ns(5));
    CHECK(p.b->sample(0, 8, ns(10), "t1", "late") == 0x5a);
    CHECK(p.sim.warnings().size() == 1);
    p.a->drive_bus(0, 8, 0x5a, ns(1));
    p.sim.run_until(ns(50));
    CHECK(p.b->sample(0, 8, ns(10), "t2", "late") == 0x5a);
    CHECK(p.sim.warnings().size() == 1);
}

const char *modules_folder;

std::string load_error(const std::string &text) {
    const char *file = "test_circuit.json";
    std::ofstream(file) << text;
    Library lib;
    lib.scan(modules_folder);
    Simulator sim({});
    std::string err;
    try {
        load_circuit(file, lib, {}, sim);
    } catch (const std::exception &e) {
        err = e.what();
    }
    std::remove(file);
    return err;
}

void wiring_errors() {
    auto has = [](const std::string &s, const char *t) { return s.find(t) != std::string::npos; };
    CHECK(has(load_error(R"({"components":{"U1":{"module":"nope"}},"nets":{}})"), "unknown module"));
    CHECK(has(load_error(R"({"components":{"X":{"module":"clock"}},"nets":{"A":["X.Q"]}})"), "no pin"));
    CHECK(has(load_error(R"({"components":{"X":{"module":"clock"}},"nets":{"A":["X.OUT"],"B":["X.1"]}})"), "both"));
    { // a resistor with a pin that meets nothing is left out, with a warning, as a pull-up whose pin has no pad
        const char *file = "test_circuit.json";
        std::ofstream(file) << R"({"components":{"R":{"module":"resistor"}},"nets":{"A":["R.1"]}})";
        Library lib;
        lib.scan(modules_folder);
        Simulator sim({});
        std::vector<Warning> w;
        bool loaded = true;
        try {
            w = load_circuit(file, lib, {}, sim);
        } catch (const std::exception &) {
            loaded = false;
        }
        std::remove(file);
        CHECK(loaded && w.size() == 1 && w[0].source == "R" && w[0].code == "open");
    }
    CHECK(has(load_error(R"({"components":{"X":{"module":"clock"}},"nets":{"A[0..1]":["X.OUT"]}})"), "width"));
    CHECK(has(load_error(R"({"components":{"X":{"module":"clock","params":{"freq":1}}},"nets":{}})"), "no parameter"));
}

void numbers() {
    auto is = [](const char *s, double want) {
        double v = -1;
        return parse_number(s, v) && std::abs(v - want) <= std::abs(want) * 1e-12;
    };
    auto bad = [](const char *s) {
        double v;
        return !parse_number(s, v);
    };
    CHECK(is("4700", 4700) && is("4.7k", 4700) && is("4k7", 4700) && is("100n", 1e-7) && is("2M2", 2.2e6));
    CHECK(is("4R7", 4.7) && is("1e6", 1e6) && is("-1m5", -1.5e-3));
    CHECK(bad("") && bad("k") && bad("4.7k7") && bad("10x") && bad("10 k"));
}

void clock_is_exact() {
    Simulator sim({});
    Params p;
    p.values["frequency"] = "7372800";
    int c = sim.add_module("X", make_primitive("clock", p), 1), n = sim.add_net("N");
    sim.connect(c, 0, n);
    std::uint64_t rises = 0;
    sim.on_net = [&](int, Level l) { rises += l == Level::High; };
    sim.start();
    sim.run_until(100 * kMs);
    CHECK(rises >= 737279 && rises <= 737280);
}

// Events must come out in time order, and in the order of scheduling when the times are equal,
// however many of them are waiting.
void event_order() {
    struct Timer : Module {
        std::vector<Time> due;
        std::vector<std::uint32_t> fired;
        bool in_time = true;
        void start() override {
            for (std::uint32_t i = 0; i < 3000; i++)
                add(i);
        }
        void add(std::uint32_t tag) {
            Time delay = static_cast<Time>(random() % 500);
            due.push_back(now() + delay);
            schedule(delay, tag);
        }
        void on_event(std::uint32_t tag) override {
            in_time &= now() == due[tag];
            fired.push_back(tag);
            if (due.size() < 20000)
                add(static_cast<std::uint32_t>(due.size()));
        }
    };
    Simulator sim({});
    auto owned = std::make_unique<Timer>();
    Timer &t = *owned;
    sim.add_module("T", std::move(owned), 0);
    sim.start();
    sim.run_until(kMs);
    bool ordered = true;
    for (std::size_t i = 1; i < t.fired.size(); i++) {
        auto a = t.fired[i - 1], b = t.fired[i];
        ordered &= t.due[a] < t.due[b] || (t.due[a] == t.due[b] && a < b);
    }
    CHECK(t.in_time && ordered && t.fired.size() == 20000);
}

// A 10 MHz clock through two inverters of 5 ns. `watch` attaches a listener to the last net,
// `intruder` a module that can drive the net between the inverters.
struct ClockTree {
    Simulator sim{{}};
    Probe *watcher = nullptr, *intruder = nullptr;
    int nets[3];

    ClockTree(bool watch, bool intrude) {
        ModuleInfo inv;
        inv.name = "inv";
        for (const char *n : {"A", "Y"})
            inv.pins.push_back({n, n, n[0] == 'A' ? "in" : "out"});
        inv.behavior = theseus::Json::parse(
            R"({"tplh":[5,5,5],"tphl":[5,5,5],"gates":[{"op":"not","in":["A"],"out":"Y"}]})");
        Params p;
        p.values["frequency"] = "10000000";
        for (int i = 0; i < 3; i++)
            nets[i] = sim.add_net("N" + std::to_string(i));
        sim.connect(sim.add_module("X", make_primitive("clock", p), 1), 0, nets[0]);
        for (int i = 0; i < 2; i++) {
            int u = sim.add_module("U" + std::to_string(i), make_gates(inv), 2);
            sim.connect(u, 0, nets[i], true);
            sim.connect(u, 1, nets[i + 1]);
        }
        auto probe = [&](int net, bool listens_only) {
            auto m = std::make_unique<Probe>();
            Probe *raw = m.get();
            raw->edge = Edge::None;
            sim.connect(sim.add_module("P" + std::to_string(net), std::move(m), 1), 0, net, listens_only);
            return raw;
        };
        if (watch)
            watcher = probe(nets[2], true);
        if (intrude)
            intruder = probe(nets[1], false);
        sim.start();
    }
};

void clock_tree() {
    // First rising edge of the clock at 50 ns, so the last net rises at 60, falls at 110...
    ClockTree plain(false, false), watched(true, false);
    for (Time t : {ns(30), ns(59), ns(61), ns(109), ns(111), ns(161)}) {
        plain.sim.run_until(t);
        watched.sim.run_until(t);
        Level expected = level(t > ns(60) && (t - ns(60)) % ns(100) < ns(50));
        CHECK(plain.sim.net_level(plain.nets[2]) == expected);
        CHECK(watched.sim.net_level(watched.nets[2]) == expected);
    }

    // A module may start to listen while the clock runs.
    CHECK(watched.watcher->calls == 0);
    watched.watcher->sensitive(0);
    watched.sim.run_until(ns(1001));
    CHECK(watched.watcher->calls == 16 && watched.watcher->last == ns(960));

    // One that waits for one edge only sees no difference: the other edges happen without a visit, and every
    // level and time is right whenever somebody looks.
    ClockTree one(true, false);
    one.watcher->sensitive(0, Edge::Rise);
    one.sim.run_until(ns(1001));
    CHECK(one.watcher->calls == 10 && one.watcher->last == ns(960));
    for (Time t : {ns(1009), ns(1011), ns(1059), ns(1061), ns(1111), ns(5009), ns(5011)}) {
        one.sim.run_until(t);
        const bool high = (t - ns(60)) % ns(100) < ns(50);
        CHECK(one.sim.net_level(one.nets[2]) == level(high) && one.watcher->in(0) == level(high));
        CHECK(one.watcher->changed_at(0) == t - (t - ns(60)) % ns(50));
    }
    one.watcher->sensitive(0, Edge::Both); // from now on it wants the others too
    one.watcher->calls = 0;
    one.sim.run_until(ns(6001));
    CHECK(one.watcher->calls == 19 && one.watcher->last == ns(5960));
    one.watcher->sensitive(0, Edge::Fall);
    one.watcher->calls = 0;
    one.sim.run_until(ns(7001));
    CHECK(one.watcher->calls == 10 && one.watcher->last == ns(6910));
    one.watcher->sensitive(0, Edge::None);
    one.sim.run_until(ns(8001));
    CHECK(one.watcher->calls == 10 && one.sim.net_level(one.nets[2]) == Level::High);
    one.watcher->sensitive(0, Edge::Rise);
    one.sim.run_until(ns(9001));
    CHECK(one.watcher->calls == 20 && one.watcher->last == ns(8960));

    // Another output on the way disturbs everything behind it.
    ClockTree fought(false, true);
    fought.sim.run_until(ns(70)); // the middle net is low since 55 ns
    CHECK(fought.sim.net_level(fought.nets[2]) == Level::High);
    fought.intruder->drive(0, true, 0);
    fought.sim.run_until(ns(80));
    CHECK(fought.sim.net_level(fought.nets[1]) == Level::X);
    CHECK(fought.sim.net_level(fought.nets[2]) == Level::X);
}

// Page write with polling, and software data protection.
void eeprom() {
    enum { D = 15, CE = 23, OE, WE, kPins };
    Library lib;
    lib.scan(modules_folder);
    const ModuleInfo &info = lib.info("28c256");
    Simulator sim{{}};
    auto probe = std::make_unique<Probe>();
    Probe &p = *probe;
    p.pins = kPins;
    const int a = sim.add_module("P", std::move(probe), kPins);
    const int u = sim.add_module("U", lib.create(info, Params{}), int(info.pins.size()));
    for (int i = 0; i < kPins; i++) {
        const int n = sim.add_net("N" + std::to_string(i));
        sim.connect(a, i, n);
        sim.connect(u, i, n);
    }
    sim.start();
    auto wait = [&](Time t) { sim.run_until(sim.now() + t); };
    auto write = [&](unsigned addr, unsigned data) {
        p.drive_bus(0, D, addr, 0);
        p.drive_bus(D, 8, data, 0);
        p.drive(WE, Level::Low, ns(20), Strength::Strong, DelayMode::Transport);
        p.drive(WE, Level::High, ns(220), Strength::Strong, DelayMode::Transport);
        wait(ns(400));
    };
    auto read = [&](unsigned addr) {
        p.fill_bus(D, 8, Level::Z, 0);
        p.drive_bus(0, D, addr, 0);
        p.drive(OE, false, 0);
        wait(ns(300));
        const unsigned v = static_cast<unsigned>(p.bus(D, 8));
        p.drive(OE, true, 0);
        wait(ns(100));
        return v;
    };
    p.drive(CE, false, 0);
    p.drive(OE, true, 0);
    p.drive(WE, true, 0);
    wait(kUs * (1));
    write(0x1234, 0x81);
    write(0x1235, 0x42);
    const unsigned one = read(0x1235), two = read(0x1235);
    CHECK((one & 0x80) == 0x80 && ((one ^ two) & 0x40)); // inverted D7, toggling D6
    wait(kUs * (12000));
    CHECK(read(0x1234) == 0x81 && read(0x1235) == 0x42 && read(0x1236) == 0xff);

    write(0x5555, 0xaa);
    write(0x2aaa, 0x55);
    write(0x5555, 0xa0);
    write(0x0010, 0x33); // stored, and protected from now on
    wait(kUs * (12000));
    write(0x0010, 0x44);
    wait(kUs * (12000));
    CHECK(read(0x0010) == 0x33 && read(0x5555) == 0xff);
    for (auto [x, d] : {std::pair{0x5555, 0xaa}, {0x2aaa, 0x55}, {0x5555, 0x80}, {0x5555, 0xaa}, {0x2aaa, 0x55}, {0x5555, 0x20}})
        write(x, d);
    wait(kUs * (12000));
    write(0x0010, 0x44);
    wait(kUs * (12000));
    CHECK(read(0x0010) == 0x44);
}

// Instruments: a clock seen by a scope and a probe, with one channel open.
void instruments() {
    Library lib;
    lib.scan(modules_folder);
    const auto circuit = theseus::Json::parse(R"({"theseus": 1, "components": {
        "X1": {"module": "clock", "params": {"frequency": "10M"}}, "S": {"module": "oscilloscope"},
        "P": {"module": "logic-probe"}, "V": {"module": "vcc"}},
        "nets": {"CLK": ["X1.OUT", "S.CH1", "P.TIP"], "VCC": ["V.1", "S.CH2"]}})");
    Simulator sim{{}};
    CHECK(load_circuit(circuit, "", lib, {}, sim).empty()); // open inputs of instruments are no problem
    RecorderHeader h{};
    std::vector<ScopeSample> samples;
    ProbeReading reading{};
    int frames = 0;
    sim.on_emit = [&](int, std::string_view channel, std::span<const std::uint8_t> b) {
        if (channel == "reading") {
            std::memcpy(&reading, b.data(), sizeof reading);
            return;
        }
        frames++;
        std::memcpy(&h, b.data(), sizeof h);
        samples.resize(h.samples);
        std::memcpy(samples.data(), b.data() + sizeof h, h.samples * sizeof(ScopeSample));
        CHECK(b.size() == sizeof h + h.samples * sizeof(ScopeSample));
    };
    sim.start();
    const int scope = sim.find_module("S"), probe = sim.find_module("P");
    auto arm = [&](const RecorderSettings &s) {
        sim.input(scope, "arm", {reinterpret_cast<const std::uint8_t *>(&s), sizeof s});
    };
    sim.run_until(kUs + ns(30));
    const auto idle = sim.events();
    sim.run_until(100 * kUs);
    CHECK(sim.events() - idle < 10); // nobody listens to the clock

    RecorderSettings s;
    s.before = ns(250);
    s.after = ns(750);
    s.used = 15;
    s.channel = 0;
    arm(s);
    sim.run_until(102 * kUs);
    CHECK(frames == 1 && h.triggered && !h.full && h.trigger - h.start == ns(250) && h.end - h.trigger == ns(750));
    int rises = 0;
    for (std::size_t i = 1; i < samples.size(); i++) {
        const bool jump = samples[i].volts[0] != samples[i - 1].volts[0];
        CHECK(!jump || samples[i].time == samples[i - 1].time);
        rises += jump && samples[i].volts[0] == 5;
        if (samples[i].volts[0] == 5 && samples[i - 1].volts[0] == 0 && std::abs(samples[i].time - h.trigger) < ns(10))
            CHECK(samples[i].time == h.trigger);
    }
    CHECK(rises == 10 || rises == 11);
    CHECK(samples[0].time <= h.start && samples[0].volts[1] == 5 && std::isnan(samples[0].volts[2]));
    const auto after = sim.events();
    sim.run_until(200 * kUs);
    CHECK(sim.events() - after < 10); // and the clock is free again

    s.edges = 2;
    arm(s);
    sim.run_until(202 * kUs);
    CHECK(frames == 2);
    bool low = false;
    for (const ScopeSample &x : samples)
        low |= x.time == h.trigger && x.volts[0] == 0;
    CHECK(low);
    s.channel = 2; // an open input never triggers
    arm(s);
    sim.run_until(300 * kUs);
    CHECK(frames == 2);
    s.timeout = kUs;
    arm(s);
    sim.run_until(400 * kUs);
    CHECK(frames == 3 && !h.triggered);
    s.channel = 0;
    s.timeout = 0;
    s.level = 6; // never reached
    arm(s);
    sim.run_until(500 * kUs);
    CHECK(frames == 3);
    s = {.before = 0, .after = 20 * kMs, .used = 15}; // more than it can hold: 400 000 edges
    arm(s);
    sim.run_until(30 * kMs);
    CHECK(frames == 4 && h.full && h.samples == 1 << 18);

    for (int i = 1; i <= 3; i++) {
        sim.input(probe, "look", {});
        sim.run_until(sim.now() + 100 * kUs);
    }
    CHECK(reading.hertz > 9.99e6 && reading.hertz < 10.01e6);
}

// Two isolated supplies, an optocoupler between them, and a supply that is switched.
void supplies() {
    CHECK(volts_of_name("VCC") == 5 && volts_of_name("+15V") == 15 && volts_of_name("-12V") == -12 &&
          volts_of_name("3V3") == 3.3 && volts_of_name("+3.3V_IO") == 3.3);
    Library lib;
    lib.scan(modules_folder);
    // X1 - U1 (5 V) - R1 - PC817 - U2 (bench output) - and U3 on the same output.
    const char *const text = R"({"theseus": 1, "components": {
        "X1": {"module": "clock", "params": {"frequency": "1k"}},
        "U1": {"module": "74hct04"}, "U2": {"module": "74hct04"}, "U3": {"module": "628128"},
        "R1": {"module": "resistor", "params": {"ohms": "330"}}, "R2": {"module": "resistor"},
        "OC": {"module": "pc817"}, "V": {"module": "vcc"}, "G": {"module": "gnd"},
        "PSU": {"module": "bench-supply", "params": {"volts_1": "5"}}},
        "nets": {"IN": ["X1.OUT", "U1.1A"], "SIG": ["U1.1Y", "R1.1"], "LED": ["R1.2", "OC.A"],
        "VCC": ["V.1", "U1.VCC"], "GND": ["G.1", "U1.GND", "OC.K"],
        "V2": ["PSU.OUT1+", "U2.VCC", "R2.1", "U3.VCC", "U3.CS2", "U3.WE"],
        "G2": ["PSU.OUT1-", "U2.GND", "OC.E", "U3.GND", "U3.CS1", "U3.OE"],
        "COL": ["OC.C", "R2.2", "U2.1A"], "OUT": ["U2.1Y"], "D0": ["U3.D0"],
        "MINUS": ["PSU.OUT2-"], "PLUS": ["PSU.OUT2+"]}})";
    const auto base = theseus::Json::parse(text);
    auto codes = [&](const theseus::Json &c) {
        Simulator sim{{}};
        std::set<std::string> out;
        for (const Warning &w : load_circuit(c, "", lib, {}, sim))
            if (w.code != "floating-input")
                out.insert(w.source + ":" + w.code);
        return out;
    };
    CHECK(codes(base).empty());
    auto with = [&](auto change) {
        auto c = base;
        change(c);
        return codes(c);
    };
    using J = theseus::Json;
    // The output of one side straight into the other.
    CHECK((with([](J &c) {
               c["nets"]["COL"].push_back("U1.2Y");
           }).contains("Net COL:isolation")));
    CHECK(with([](J &c) { c["components"]["PSU"]["params"]["volts_1"] = "15"; }).contains("U2:overvoltage"));
    CHECK(with([](J &c) { c["components"]["PSU"]["params"]["volts_1"] = "4.2"; }).contains("U2:undervoltage"));
    CHECK(with([](J &c) { c["components"]["PSU"]["params"]["volts_1"] = "2"; }).contains("U2:undervoltage")); // off, and says so
    CHECK(with([](J &c) { c["components"]["PSU"]["params"]["volts_1"] = "0"; }).empty()); // switched off
    CHECK((with([](J &c) {
               c["nets"]["V2"].erase(1);
               c["nets"]["GND"].push_back("U2.VCC");
           }).contains("U2:no-supply")));
    // 15 V on an input of a chip that runs at 5 V.
    CHECK((with([](J &c) {
               c["nets"]["PLUS"].push_back("U2.2A");
               c["nets"]["MINUS"] = J::array();
               c["nets"]["G2"].push_back("PSU.OUT2-");
           }).contains("U2:input-voltage")));

    Simulator sim{{}};
    load_circuit(base, "", lib, {}, sim);
    sim.start();
    const int out = sim.find_net("OUT"), in = sim.find_net("IN"), d0 = sim.find_net("D0"), v2 = sim.find_net("V2");
    const int psu = sim.find_module("PSU"), ram = sim.find_module("U3");
    auto set = [&](const std::string &s) {
        sim.input(psu, "set", {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()});
    };
    // IN low: LED on, COL low, OUT high. And the other way round.
    auto follows = [&] {
        for (int i = 0; i < 6; i++) {
            sim.run_until((sim.now() / (500 * kUs) + 1) * 500 * kUs - 10 * kUs);
            if (sim.net_level(out) != (sim.net_level(in) == Level::Low ? Level::High : Level::Low))
                return false;
            sim.run_until(sim.now() + 20 * kUs);
        }
        return true;
    };
    CHECK(follows() && sim.net_level(d0) == Level::X && sim.net_level(v2) == Level::High);
    sim.module(ram).memories()[0].bytes[99] = 1;
    const std::vector<std::uint8_t> before(sim.module(ram).memories()[0].bytes.begin(), sim.module(ram).memories()[0].bytes.end());
    set("output_1=false");
    sim.run_until(sim.now() + kMs);
    CHECK(sim.net_level(out) == Level::Z && sim.net_level(d0) == Level::Z && sim.net_level(v2) == Level::Low);
    sim.run_until(sim.now() + 5 * kMs);
    set("output_1=true");
    CHECK(follows() && sim.net_level(d0) == Level::X && sim.net_level(v2) == Level::High);
    const auto now = sim.module(ram).memories()[0].bytes;
    CHECK(!std::equal(before.begin(), before.end(), now.begin())); // a RAM forgets
    set("volts_1=2");
    sim.run_until(sim.now() + kMs);
    CHECK(sim.net_level(out) == Level::Z);
    set("volts_1=20");
    bool told = false;
    for (const Warning &w : sim.warnings())
        told |= w.source == "U2" && w.code == "overvoltage";
    CHECK(told);

    // Plus of one output to minus of the other: a chip between them sees the sum, the middle is ground.
    Simulator dual{{}};
    const auto split = J::parse(R"({"theseus": 1, "components": {"G": {"module": "gnd"},
        "PSU": {"module": "bench-supply", "params": {"volts_1": "2.5", "volts_2": "2.5"}}, "U1": {"module": "74hct04"}},
        "nets": {"GND": ["G.1", "PSU.OUT1-", "PSU.OUT2+"], "P": ["PSU.OUT1+", "U1.VCC"],
        "N": ["PSU.OUT2-", "U1.GND", "U1.1A"], "Y": ["U1.1Y"]}})");
    for (const Warning &w : load_circuit(split, "", lib, {}, dual))
        CHECK(w.code == "floating-input");
    dual.start();
    dual.run_until(kUs);
    CHECK(dual.net_level(dual.find_net("Y")) == Level::High && dual.net_level(dual.find_net("N")) == Level::Low);
}

// A clock through buffers whose supply goes away and comes back.
void switched_clock() {
    Library lib;
    lib.scan(modules_folder);
    const auto circuit = theseus::Json::parse(R"({"theseus": 1, "components": {
        "X1": {"module": "clock", "params": {"frequency": "10M"}}, "U1": {"module": "74hct04"}, "B": {"module": "battery", "params": {"volts": 5}},
        "PSU": {"module": "bench-supply"}, "U2": {"module": "74hct04"}, "S": {"module": "oscilloscope"}},
        "nets": {"C0": ["X1.OUT", "U1.1A"], "C1": ["U1.1Y", "U2.1A"], "C2": ["U2.1Y", "U1.2A"], "C3": ["U1.2Y", "S.CH1"],
        "V": ["B.+", "U1.VCC"], "G": ["B.-", "PSU.5V-", "U1.GND", "U2.GND"], "V2": ["PSU.5V+", "U2.VCC"]}})");
    Simulator sim{{}};
    for (const Warning &w : load_circuit(circuit, "", lib, {}, sim))
        CHECK(w.code == "floating-input");
    sim.start();
    const int net = sim.find_net("C3"), psu = sim.find_module("PSU");
    auto set = [&](const std::string &s) {
        sim.input(psu, "set", {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()});
    };
    auto edges = [&] {
        int n = 0;
        Level last = sim.net_level(net);
        for (int i = 0; i < 1000; i++) {
            sim.run_until(sim.now() + ns(10));
            if (const Level l = sim.net_level(net); is_valid(l) && l != last) {
                n++;
                last = l;
            }
        }
        return n;
    };
    const int all = edges();
    CHECK(all >= 199 && all <= 201);
    const auto idle = sim.events();
    sim.run_until(sim.now() + 100 * kUs);
    CHECK(sim.events() - idle < 10);
    set("output_5v=false");
    sim.run_until(sim.now() + kUs);
    CHECK(sim.net_level(sim.find_net("C2")) == Level::Z && edges() == 0);
    set("output_5v=true");
    sim.run_until(sim.now() + kUs);
    const int again = edges();
    CHECK(again >= 199 && again <= 201);
    const auto after = sim.events();
    sim.run_until(sim.now() + 100 * kUs);
    CHECK(sim.events() - after < 10); // as fast as before
}

// Inverted gate inputs, a diode that joins two buttons, and an LED.
void small_parts() {
    Library lib;
    lib.scan(modules_folder);
    const auto circuit = theseus::Json::parse(R"({"theseus": 1, "components": {
        "V1": {"module": "vcc"}, "G1": {"module": "gnd"}, "U1": {"module": "74ls138"}, "D1": {"module": "1n4148"},
        "D2": {"module": "led"}, "R1": {"module": "resistor"}, "R2": {"module": "resistor"}, "R3": {"module": "resistor"},
        "S1": {"module": "button"}, "S2": {"module": "button"}},
        "nets": {"VCC": ["V1.1", "U1.VCC", "U1.G1", "R1.1", "R2.1", "R3.1"], "GND": ["G1.1", "U1.GND", "U1.G2A", "U1.C", "S1.2", "S2.2"],
        "P": ["R1.2", "S1.1", "D1.K", "U1.A"], "Q": ["R2.2", "S2.1", "D1.A", "U1.B"],
        "Y0": ["U1.Y0"], "Y1": ["U1.Y1"], "Y3": ["U1.Y3", "D2.K"], "LA": ["R3.2", "D2.A"], "E": ["U1.G2B"]}})");
    auto tied = circuit;
    tied["nets"].erase("E");
    tied["nets"]["GND"].push_back("U1.G2B");
    Simulator sim{{}};
    load_circuit(tied, "", lib, {}, sim);
    int light = -1;
    sim.on_emit = [&](int, std::string_view, std::span<const std::uint8_t> b) { light = b[0]; };
    sim.start();
    auto press = [&](const char *button, std::uint8_t down) {
        sim.input(sim.find_module(button), "press", {&down, 1});
        sim.run_until(sim.now() + kUs);
    };
    auto look = [&] {
        sim.input(sim.find_module("D2"), "look", {});
        sim.run_until(sim.now() + kUs);
        sim.input(sim.find_module("D2"), "look", {});
        return light;
    };
    auto y = [&](const char *net) { return sim.net_level(sim.find_net(net)); };
    sim.run_until(kUs);
    CHECK(y("Y0") == Level::High && y("Y1") == Level::High && y("Y3") == Level::Low && look() > 60); // 0.2 mA
    press("S2", 1); // only Q
    CHECK(y("P") == Level::High && y("Y1") == Level::Low && y("Y3") == Level::High && look() == 0);
    press("S2", 0);
    press("S1", 1); // both, through the diode
    CHECK(y("Q") == Level::Low && y("Y0") == Level::Low);
    press("S1", 0);
    CHECK(y("Q") == Level::High && y("Y3") == Level::Low);

    Simulator open{{}}; // an open TTL input reads high, which disables the decoder
    load_circuit(circuit, "", lib, {}, open);
    open.start();
    open.run_until(kUs);
    CHECK(open.net_level(open.find_net("Y3")) == Level::High);
}

// Listens to a clock and does all that may upset the short ways of the simulator with it: waits for other edges,
// sleeps, drives at once or later, drives the clock itself, sets alarms and stops the run.
struct Fickle : Module { // pins: clock, output, input
    std::vector<Time> seen;
    void (*stop)(void *) = nullptr;
    void *sim = nullptr;
    void look() {
        seen.insert(seen.end(), {now(), static_cast<Time>(in(0)), changed_at(0), changed(0), static_cast<Time>(in(2)),
                                 changed_at(2), changed(2)});
    }
    void act() {
        look();
        const std::uint64_t r = random();
        if (r % 16 < 3)
            sensitive(0, static_cast<Edge>(1 + r % 3));
        if (r >> 8 & 1)
            drive(1, r >> 9 & 1, (r >> 10 & 3) * ns(23));
        if ((r >> 12 & 255) == 0) {
            sensitive(0, Edge::None);
            schedule(ns(777), 1);
        }
        if ((r >> 20 & 511) == 0) {
            drive(0, true, ns(3));
            drive(0, Level::Z, ns(90), Strength::Strong, DelayMode::Transport);
        }
        if ((r >> 32 & 31) == 0)
            schedule(static_cast<Time>(r >> 40 & 0x3ffff), 2);
        if ((r >> 32 & 1023) == 1)
            stop(sim);
    }
    void start() override {
        sensitive(0, Edge::Rise);
        sensitive(2);
    }
    void on_change() override { act(); }
    void on_event(std::uint32_t tag) override {
        look();
        if (tag == 1)
            sensitive(0, Edge::Rise);
    }
};

void short_ways() {
    for (int chips : {1, 2, 3})
        for (std::uint64_t seed = 1; seed <= 20; seed++) {
            std::vector<Time> seen[2];
            for (int shown : {0, 1}) { // a simulator that shows every change goes the long way
                Simulator sim{{Corner::Typ, false, seed}};
                Params p;
                p.values["frequency"] = "10000000";
                const int clock = sim.add_net("CLK"), ring = sim.add_net("A");
                sim.connect(sim.add_module("X", make_primitive("clock", p), 1), 0, clock);
                std::vector<Fickle *> all;
                std::vector<int> nets{ring};
                for (int i = 1; i < chips; i++)
                    nets.push_back(sim.add_net("A" + std::to_string(i)));
                for (int i = 0; i < chips; i++) {
                    auto m = std::make_unique<Fickle>();
                    m->sim = &sim;
                    m->stop = [](void *s) { static_cast<Simulator *>(s)->stop(); };
                    all.push_back(m.get());
                    const int id = sim.add_module("F" + std::to_string(i), std::move(m), 3);
                    sim.connect(id, 0, clock);
                    sim.connect(id, 1, nets[i]);
                    sim.connect(id, 2, nets[(i + 1) % chips], true);
                }
                if (shown)
                    sim.on_net = [](int, Level) {};
                sim.start();
                for (int k = 1; k <= 200; k++) {
                    sim.run_until(k * ns(1013));
                    seen[shown].insert(seen[shown].end(), {sim.now(), static_cast<Time>(sim.net_level(clock)),
                                                           static_cast<Time>(sim.events())});
                }
                for (Fickle *f : all)
                    seen[shown].insert(seen[shown].end(), f->seen.begin(), f->seen.end());
            }
            CHECK(seen[0].size() > 1000 && seen[0] == seen[1]);
        }
}

// Our own JSON: reading with comments, faults with their place, and the text written back.
void json_text() {
    const Json j = Json::parse("// a comment\n{\"b\": [1, -2, 2.5, 1e-5, true, null], /* more */ \"a\": \"x\\u00e9\\n\"}", true);
    CHECK(j.dump() == R"({"a":"xé\n","b":[1,-2,2.5,1e-05,true,null]})");
    CHECK(j.dump(2) == "{\n  \"a\": \"xé\\n\",\n  \"b\": [\n    1,\n    -2,\n    2.5,\n    1e-05,\n    true,\n    null\n  ]\n}");
    CHECK(j.at("b").size() == 6 && j.at("b")[0] == 1 && j.at("b")[0] == 1.0 && j.at("b")[1].get<int>() == -2);
    CHECK(j.value("c", 7) == 7 && j.value("a", "") == "xé\n" && !j.contains("c"));
    CHECK(Json(3.0).dump() == "3.0" && Json(0.0001).dump() == "0.0001" && Json(1e16).dump() == "1e+16");
    CHECK((Json{{"k", 1}}).is_object() && (Json{1, 2}).is_array() && Json::array().dump() == "[]");
    auto fault = [](const char *text) {
        try {
            Json::parse(text);
        } catch (const Json::exception &e) {
            return std::string(e.what());
        }
        return std::string();
    };
    CHECK(fault("{\"a\": 1,\n \"b\" 2}") == "line 2, column 6: expected ':' after the key");
    CHECK(fault("[1, 2") == "line 1, column 6: expected ']' or ',' in the array");
    CHECK(fault("// no comments\n1") != "" && fault("01") != "" && fault("\"\\q\"") != "");
    Json k;
    k["x"]["y"] = 1;
    k["list"].push_back("a");
    CHECK(k.dump() == R"({"list":["a"],"x":{"y":1}})");
    bool threw = false;
    try {
        (void)k.at("z");
    } catch (const Json::exception &) {
        threw = true;
    }
    CHECK(threw);
}

} // namespace

// A resistor between two buses that both have drivers, as a CPU's data bus and its memory's, and a key between two
// signals: each side follows the other's drivers, beating a pull-up, until a driver of its own takes over.
void joints() {
    Library lib;
    lib.scan(modules_folder);
    // The enables and the input of U1 are pulled up, and buttons to ground pull them down.
    const auto circuit = theseus::Json::parse(R"({"theseus": 1, "components": {
        "V1": {"module": "vcc"}, "G1": {"module": "gnd"}, "U1": {"module": "74ls125"},
        "R1": {"module": "resistor", "params": {"ohms": "470"}}, "R2": {"module": "resistor", "params": {"ohms": "10k"}},
        "R3": {"module": "resistor", "params": {"ohms": "10k"}}, "K1": {"module": "button"},
        "RA": {"module": "resistor"}, "RB": {"module": "resistor"}, "RC": {"module": "resistor"}, "RI": {"module": "resistor"},
        "SA": {"module": "button"}, "SB": {"module": "button"}, "SC": {"module": "button"}, "SI": {"module": "button"}},
        "nets": {"VCC": ["V1.1", "U1.VCC", "R2.1", "R3.1", "RA.1", "RB.1", "RC.1", "RI.1"],
        "GND": ["G1.1", "U1.GND", "U1.1A", "U1.3A", "SA.2", "SB.2", "SC.2", "SI.2"],
        "A": ["U1.1Y", "R1.1"], "B": ["R1.2", "R2.2", "U1.2Y", "K1.1"], "C": ["K1.2", "R3.2", "U1.3Y"],
        "IN": ["U1.2A", "RI.2", "SI.1"], "EA": ["U1.1OE", "RA.2", "SA.1"], "EB": ["U1.2OE", "RB.2", "SB.1"],
        "EC": ["U1.3OE", "RC.2", "SC.1"]}})");
    Simulator sim{{}};
    load_circuit(circuit, "", lib, {}, sim);
    sim.start();
    auto press = [&](const char *button, std::uint8_t down) {
        sim.input(sim.find_module(button), "press", {&down, 1});
        sim.run_until(sim.now() + kUs);
    };
    auto y = [&](const char *net) { return sim.net_level(sim.find_net(net)); };
    sim.run_until(kUs);
    CHECK(y("A") == Level::High && y("B") == Level::High); // the pull-up, through the resistor
    press("SA", 1);
    CHECK(y("A") == Level::Low && y("B") == Level::Low); // A beats the pull-up of B
    press("SB", 1);
    CHECK(y("A") == Level::Low && y("B") == Level::High); // B's own driver wins, and A keeps its level
    press("SI", 1);
    CHECK(y("B") == Level::Low);
    press("SB", 0);
    press("SA", 0);
    CHECK(y("A") == Level::High && y("B") == Level::High && y("C") == Level::High);
    press("K1", 1);
    press("SC", 1);
    CHECK(y("C") == Level::Low && y("B") == Level::Low && y("A") == Level::Low); // through the key and the resistor
    press("K1", 0);
    CHECK(y("C") == Level::Low && y("B") == Level::High);
    CHECK(sim.warnings().empty());
}

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    modules_folder = argv[1];
    delays();
    bus_is_one_call();
    edges();
    strengths_and_conflicts();
    setup_check();
    wiring_errors();
    numbers();
    clock_is_exact();
    event_order();
    clock_tree();
    short_ways();
    eeprom();
    instruments();
    supplies();
    switched_clock();
    small_parts();
    joints();
    json_text();
    std::printf("%s\n", failures ? "FAILED" : "engine ok");
    return failures != 0;
}
