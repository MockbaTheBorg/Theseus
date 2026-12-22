// Parts and circuits treated badly: nothing may crash, hang or give voltages that are no numbers. Random
// logic and resistor networks are compared with a plain calculation. SPDX-License-Identifier: AGPL-3.0-or-later
#ifndef _WIN32
#include <unistd.h>
#endif

#include <chrono>
#include <csignal>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <set>

#include "circuit.h"
#include "project.h"
#include "theseus/recorder.h"

using namespace theseus;
namespace fs = std::filesystem;
using json = theseus::Json;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

std::mt19937 chance(2024);
int below(int n) { return static_cast<int>(chance() % static_cast<unsigned>(n)); }
template <class T> const T &any(const std::vector<T> &v) { return v[static_cast<std::size_t>(below(static_cast<int>(v.size())))]; }

std::string now_testing; // printed if it crashes

json empty() { return {{"theseus", 1}, {"components", json::object()}, {"nets", json::object()}}; }

void send(Simulator &sim, int m, const char *channel, const std::string &bytes) {
    sim.input(m, channel, {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
}

// Runs a circuit for a while with a limit on real time. Refusing it is fine.
bool survives(const std::string &name, const json &c, Time length, bool poke, const Library &lib) {
    now_testing = name + "\n" + c.dump();
#ifndef _WIN32
    alarm(60);
#endif
    try {
        Simulator sim{{.corner = any<Corner>({Corner::Min, Corner::Typ, Corner::Max}), .strict = below(2) == 0}};
        load_circuit(c, "", lib, {}, sim);
        sim.on_emit = [](int, std::string_view, std::span<const std::uint8_t>) {};
        sim.start();
        const auto t0 = std::chrono::steady_clock::now();
        const int slices = 20;
        for (int i = 1; i <= slices; i++) {
            if (poke)
                for (int k = 0; k < 3; k++) {
                    const int m = below(sim.module_count());
                    RecorderSettings r{};
                    r.before = below(1000) * kNs;
                    r.after = below(100000) * kNs;
                    r.used = chance();
                    r.channel = below(40) - 2;
                    const std::string armed(reinterpret_cast<const char *>(&r), sizeof r);
                    send(sim, m, any<const char *>({"press", "tty", "set", "look", "arm", "nonsense"}),
                         any<std::string>({"", "x", std::string(1, '\0'), "\x01", "volts_1=1e9", "volts_1=nan", "position=-5",
                                           "position=1000", "output_1=false", "output_1=true", "=", "a=b", "ohms=0", armed,
                                           armed.substr(0, 5), std::string(5000, 'U')}));
                }
            sim.run_until(length / slices * i);
            if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(4)) {
                // Outputs that fight and oscillate take long, but time has to go on.
                std::printf("slow: %s reached only %.3g of %.3g s\n", name.c_str(), sim.now() * 1e-12, length * 1e-12);
                if (std::getenv("SHOW"))
                    std::printf("%s\n", c.dump().c_str());
                return true;
            }
        }
        for (int n = 0; n < sim.net_count(); n++)
            if (const double v = sim.net_voltage(n); std::isinf(v) || std::abs(v) > 1e7) {
                std::printf("%s: %s is at %g V\n%s\n", name.c_str(), sim.net_name(n).c_str(), v, c.dump().c_str());
                failures++;
                return false;
            }
        (void)sim.warnings();
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

// Every number has limits, and they are kept.
void limits(const Library &lib) {
    for (const auto &[name, m] : lib.modules())
        for (const ParamInfo &p : m.params) {
            double low, high, v;
            if (!value_problem(p, p.value).empty())
                std::printf("%s: the default of %s is refused\n", name.c_str(), p.name.c_str()), failures++;
            if (!p.choices.empty()) {
                for (const std::string &c : p.choices)
                    CHECK(value_problem(p, c).empty());
                CHECK(!value_problem(p, "1e14").empty());
            } else if (parse_number(p.value, v) || !p.min.empty()) {
                if (!parse_number(p.min, low) || !parse_number(p.max, high) || !(low < high)) {
                    std::printf("%s: %s has no limits\n", name.c_str(), p.name.c_str()), failures++;
                    continue;
                }
                CHECK(value_problem(p, p.min).empty() && value_problem(p, p.max).empty());
                for (double bad : {low - std::abs(low) * 0.01 - 1e-12, high * 1.01})
                    if (bad > high || low != 0 || bad < 0) {
                        char text[40];
                        std::snprintf(text, sizeof text, "%.12g", bad);
                        CHECK(!value_problem(p, text).empty());
                    }
                for (const char *bad : {"", "abc", "nan", "inf", "1e300"})
                    CHECK(bad == p.value || !value_problem(p, bad).empty());
            }
        }
}

// ---------------------------------------------------------------- one part at a time

void alone(const Library &lib) {
    int accepted = 0;
    for (const auto &[name, m] : lib.modules()) {
        json c = empty();
        c["components"]["X1"] = {{"module", name}};
        survives(name + " without any wire", c, kMs, true, lib);
        json powered = c;
        powered["components"]["V"] = {{"module", "vcc"}};
        powered["components"]["G"] = {{"module", "gnd"}};
        powered["nets"] = {{"VCC", {"V.1"}}, {"GND", {"G.1"}}};
        for (const PinInfo &p : m.pins)
            if (p.type == "power" || p.type == "ground")
                powered["nets"][p.type == "power" ? "VCC" : "GND"].push_back("X1." + p.name);
        if (!is_supply_symbol(name))
            survives(name + " with only its supply", powered, kMs, true, lib);
        // Every pin on one net, and every pin on its own net.
        for (bool one : {true, false}) {
            json x = c;
            for (const PinInfo &p : m.pins)
                x["nets"][one ? "N" : "N" + p.number].push_back("X1." + p.name);
            survives(name + (one ? " shorted" : " open"), x, kMs, true, lib);
        }
        // Backwards.
        json wrong = powered;
        std::swap(wrong["nets"]["VCC"], wrong["nets"]["GND"]);
        if (!is_supply_symbol(name))
            survives(name + " with its supply the wrong way round", wrong, kMs, true, lib);
        for (const ParamInfo &p : m.params)
            for (const char *value : {"", "0", "-1", "abc", "nan", "inf", "-inf", "1e300", "1e-300", "1e30", "0x10", "99999999999999999999",
                                      "4k7", "true", "/nonexistent/file", "/", "\n"}) {
                json x = powered;
                if (is_supply_symbol(name))
                    x = c;
                x["components"]["X1"]["params"][p.name] = value;
                for (const PinInfo &q : m.pins)
                    if (q.type != "power" && q.type != "ground")
                        x["nets"]["P" + q.number].push_back("X1." + q.name);
                accepted += survives(name + " with " + p.name + "=" + value, x, 100 * kUs, false, lib);
            }
    }
    CHECK(accepted > 100);
}

// ---------------------------------------------------------------- circuits that nobody would draw

void nonsense(const Library &lib, int rounds) {
    std::vector<const ModuleInfo *> small, all;
    for (const auto &[name, m] : lib.modules()) {
        all.push_back(&m);
        if (m.pins.size() < 17)
            small.push_back(&m);
    }
    int ran = 0;
    for (int round = 0; round < rounds; round++) {
        const unsigned seed = chance();
        chance.seed(seed);
        json c = empty();
        c["components"]["V"] = {{"module", "vcc"}};
        c["components"]["G"] = {{"module", "gnd"}};
        c["nets"] = {{"VCC", {"V.1"}}, {"GND", {"G.1"}}};
        const int parts = 2 + below(10), nets = 2 + below(12);
        for (int i = 0; i < parts; i++) {
            const ModuleInfo &m = *any(below(6) ? small : all);
            const std::string ref = "X" + std::to_string(i);
            c["components"][ref] = {{"module", m.name}};
            for (const ParamInfo &p : m.params)
                if (!p.file && below(3) == 0) {
                    std::vector<std::string> possible = p.choices;
                    for (const std::string &v : {p.value, p.min, p.max, std::string("1"), std::string("0.01"), std::string("1k"),
                                                 std::string("10M"), std::string("1u"), std::string("10p")})
                        if (p.choices.empty() && !v.empty() && value_problem(p, v).empty())
                            possible.push_back(v);
                    if (!possible.empty() && m.name != "compactflash")
                        c["components"][ref]["params"][p.name] = any(possible);
                }
            for (const PinInfo &p : m.pins) {
                const std::string pin = ref + "." + p.name;
                if (p.type == "power" && below(10))
                    c["nets"]["VCC"].push_back(pin);
                else if (p.type == "ground" && below(10))
                    c["nets"]["GND"].push_back(pin);
                else if (below(8))
                    c["nets"][below(8) ? "N" + std::to_string(below(nets)) : below(2) ? "VCC" : "GND"].push_back(pin);
            }
        }
        ran += survives("nonsense " + std::to_string(seed), c, 200 * kUs, true, lib);
    }
    std::printf("%d of %d random circuits ran\n", ran, rounds);
    CHECK(ran > rounds / 5);
}

// ---------------------------------------------------------------- against a plain calculation

// Resistors between random nodes, two supplies, and Kirchhoff by hand.
void resistors(const Library &lib) {
    double worst = 0;
    for (int round = 0; round < 150; round++) {
        const int nodes = 1 + below(12), count = nodes + below(2 * nodes + 1); // nodes + 0: GND, + 1: VCC, + 2: 12 V
        std::vector<std::vector<double>> g(nodes, std::vector<double>(nodes + 1, 0));
        json c = empty();
        c["components"] = {{"V", {{"module", "vcc"}}}, {"G", {{"module", "gnd"}}}, {"W", {{"module", "vcc"}, {"params", {{"net", "+12V"}}}}},
                           // an analog part, so that levels are not enough
                           {"VM", {{"module", "voltmeter"}}}};
        c["nets"] = {{"VCC", {"V.1"}}, {"GND", {"G.1", "VM.-"}}, {"+12V", {"W.1"}}};
        auto net = [&](int n) { return n < nodes ? "N" + std::to_string(n) : n == nodes ? "GND" : n == nodes + 1 ? "VCC" : "+12V"; };
        c["nets"]["N0"].push_back("VM.+");
        auto add = [&](int a, int b, double ohms, int i) {
            const std::string ref = "R" + std::to_string(i);
            char text[40];
            std::snprintf(text, sizeof text, "%.10g", ohms);
            c["components"][ref] = {{"module", "resistor"}, {"params", {{"ohms", text}, {"watts", "5"}}}};
            c["nets"][net(a)].push_back(ref + ".1");
            c["nets"][net(b)].push_back(ref + ".2");
            for (const auto &[p, q] : {std::pair{a, b}, std::pair{b, a}})
                if (p < nodes) {
                    g[p][p] += 1 / ohms;
                    if (q < nodes)
                        g[p][q] -= 1 / ohms;
                    else
                        g[p][nodes] += (q == nodes ? 0 : q == nodes + 1 ? 5 : 12) / ohms;
                }
        };
        auto ohms = [&] { return std::pow(10, 1 + below(5000) / 1000.0); }; // 10 ohms to 1 megohm
        int i = 0;
        for (int n = 0; n < nodes; n++) // every node has a way to a supply
            add(n, n == 0 ? nodes + below(3) : below(2) ? below(n) : nodes + below(3), ohms(), i++);
        for (; i < count; i++)
            if (const int a = below(nodes), b = below(nodes + 3); a != b)
                add(a, b, ohms(), i);
        add(0, nodes, 1e7, 999); // the voltmeter
        c["components"].erase("R999");
        for (auto &[name, pins] : c["nets"].items())
            for (std::size_t k = pins.size(); k-- > 0;)
                if (pins[k].get<std::string>().starts_with("R999."))
                    pins.erase(k);
        for (int p = 0; p < nodes; p++) { // Gauss
            int best = p;
            for (int q = p; q < nodes; q++)
                if (std::abs(g[q][p]) > std::abs(g[best][p]))
                    best = q;
            std::swap(g[p], g[best]);
            for (int q = 0; q < nodes; q++)
                if (q != p)
                    for (int k = nodes; k >= p; k--)
                        g[q][k] -= g[p][k] * g[q][p] / g[p][p];
        }
        now_testing = "resistors " + c.dump();
        Simulator sim{{}};
        load_circuit(c, "", lib, {}, sim);
        sim.start();
        sim.run_until(kMs);
        for (int n = 0; n < nodes; n++) {
            const double want = g[n][nodes] / g[n][n], is = sim.net_voltage(sim.find_net(net(n)));
            if (std::isnan(is)) // a level was enough: no part looks at this voltage
                continue;
            worst = std::max(worst, std::abs(is - want));
            if (std::abs(is - want) > 1e-3)
                std::printf("node %d of %d is at %.6g V and not %.6g: %s\n", n, nodes, is, want, c.dump().c_str()), failures++;
        }
    }
    std::printf("resistor networks: worst error %.2g V\n", worst);
}

// Gates in random order, after everything has settled, at random inputs.
void logic(const Library &lib) {
    struct Kind {
        const char *module;
        int inputs;
        bool (*f)(bool, bool);
    };
    const std::vector<Kind> kinds = {{"74hct00", 2, [](bool a, bool b) { return !(a && b); }},
                                     {"74ls00", 2, [](bool a, bool b) { return !(a && b); }},
                                     {"74ls32", 2, [](bool a, bool b) { return a || b; }},
                                     {"cd4001", 2, [](bool a, bool b) { return !(a || b); }},
                                     {"cd4011", 2, [](bool a, bool b) { return !(a && b); }},
                                     {"cd4093", 2, [](bool a, bool b) { return !(a && b); }},
                                     {"cd40106", 1, [](bool a, bool) { return !a; }},
                                     {"74hct04", 1, [](bool a, bool) { return !a; }}};
    for (int round = 0; round < 120; round++) {
        json c = empty();
        c["components"] = {{"V", {{"module", "vcc"}}}, {"G", {{"module", "gnd"}}}};
        c["nets"] = {{"VCC", {"V.1"}}, {"GND", {"G.1"}}};
        std::vector<std::string> nets;
        std::vector<bool> level;
        const int inputs = 1 + below(5), gates = 1 + below(40);
        std::vector<std::string> buttons;
        for (int i = 0; i < inputs; i++) { // a button with a pull-up
            const std::string n = "I" + std::to_string(i);
            c["components"]["S" + n] = {{"module", "button"}};
            c["components"]["R" + n] = {{"module", "resistor"}, {"params", {{"ohms", "1k"}}}};
            c["nets"][n] = {"S" + n + ".1", "R" + n + ".2"};
            c["nets"]["GND"].push_back("S" + n + ".2");
            c["nets"]["VCC"].push_back("R" + n + ".1");
            buttons.push_back("S" + n);
            nets.push_back(n);
        }
        struct Gate {
            const Kind *kind;
            int a, b;
        };
        std::vector<Gate> list;
        for (int i = 0; i < gates; i++) {
            const Kind &k = any(kinds);
            const std::string ref = "U" + std::to_string(i), gate = std::to_string(1 + below(4)), out = "Y" + std::to_string(i);
            const int a = below(static_cast<int>(nets.size())), b = below(static_cast<int>(nets.size()));
            c["components"][ref] = {{"module", k.module}};
            const ModuleInfo &m = lib.info(k.module);
            for (const PinInfo &p : m.pins)
                if (p.type == "power" || p.type == "ground")
                    c["nets"][p.type == "power" ? "VCC" : "GND"].push_back(ref + "." + p.name);
            c["nets"][nets[a]].push_back(ref + "." + gate + "A");
            if (k.inputs == 2)
                c["nets"][nets[b]].push_back(ref + "." + gate + "B");
            c["nets"][out] = {ref + "." + gate + "Y"};
            nets.push_back(out);
            list.push_back({&k, a, b});
        }
        now_testing = "logic " + c.dump();
        Simulator sim{{.corner = any<Corner>({Corner::Min, Corner::Typ, Corner::Max})}};
        load_circuit(c, "", lib, {}, sim);
        sim.start();
        for (int step = 0; step < 6; step++) {
            level.assign(static_cast<std::size_t>(inputs), true);
            for (int i = 0; i < inputs; i++) {
                const bool down = below(2);
                send(sim, sim.find_module(buttons[i]), "press", std::string(1, down ? '\1' : '\0'));
                level[i] = !down;
            }
            for (const Gate &g : list)
                level.push_back(g.kind->f(level[g.a], level[g.b]));
            sim.run_until(sim.now() + 100 * kUs);
            for (std::size_t i = 0; i < nets.size(); i++)
                if (sim.net_level(sim.find_net(nets[i])) != (level[i] ? Level::High : Level::Low)) {
                    std::printf("%s should be %d: %s\n", nets[i].c_str(), int(level[i]), c.dump().c_str());
                    failures++;
                    return;
                }
        }
    }
}

// Time may be cut into slices in any way.
void slices(const Library &lib, const fs::path &circuits) {
    json c = empty();
    c["components"] = {{"V", {{"module", "vcc"}}}, {"G", {{"module", "gnd"}}}, {"X", {{"module", "clock"}, {"params", {{"frequency", "3333333"}}}}},
                       {"U", {{"module", "cd4060"}}}, {"W", {{"module", "cd4017"}}}, {"Q", {{"module", "ne555"}}},
                       {"R1", {{"module", "resistor"}}}, {"R2", {{"module", "resistor"}}}, {"C", {{"module", "capacitor"}, {"params", {{"farads", "1n"}}}}}};
    c["nets"] = {{"VCC", {"V.1", "U.VDD", "W.VDD", "Q.VCC", "Q.R", "R1.1"}}, {"GND", {"G.1", "U.VSS", "W.VSS", "Q.GND", "U.RESET", "W.EN", "W.RESET", "C.2"}},
                 {"CK", {"X.OUT", "U.OSC1"}}, {"D", {"U.Q4", "W.CLK"}}, {"Q0", {"W.Q0"}}, {"CO", {"W.CO"}},
                 {"DIS", {"Q.DIS", "R1.2", "R2.1"}}, {"CAP", {"R2.2", "Q.TR", "Q.THR", "C.1"}}, {"OUT", {"Q.Q"}}};
    auto run = [&](int mode) {
        Simulator sim{{}};
        load_circuit(c, "", lib, {}, sim);
        std::uint64_t hash = 0;
        sim.on_net = [&](int net, Level l) { hash = hash * 1099511628211u + static_cast<std::uint64_t>(sim.now()) * 64 + net * 8 + static_cast<int>(l); };
        sim.start();
        const Time end = 2 * kMs;
        while (sim.now() < end) {
            sim.run_until(mode == 0 ? end : std::min<Time>(end, sim.now() + (mode == 1 ? 777777 : 1 + below(20000000))));
            if (mode == 2 && sim.net_count())
                (void)sim.net_voltage(below(sim.net_count()));
        }
        return hash;
    };
    const auto a = run(0);
    CHECK(a == run(1));
    CHECK(a == run(2));
    (void)circuits;
}

// ---------------------------------------------------------------- whole computers that run garbage

void garbage(const Library &lib, const fs::path &circuits) {
    const fs::path folder = fs::temp_directory_path() / ("theseus-garbage" + std::to_string(getpid()));
    fs::create_directories(folder);
    // The Z80 computers of the examples, as they are drawn. Their programs need not be made: the ROM gets garbage.
    for (const char *name : {"examples/z80-pio-leds/z80-pio-leds", "examples/z80-ctc-lamps/z80-ctc-lamps"}) {
        Project project;
        project.load(circuits / (std::string(name) + ".theseus"));
        SymbolStore store(lib);
        define(store, project.insides);
        const json c = project.netlist(View::Sheet, store).circuit;
        std::string rom;
        for (const auto &[ref, p] : c["components"].items())
            if (const std::string m = p["module"]; m == "2764" || m == "27128" || m == "28c256")
                rom = ref;
        for (int round = 0; round < 6; round++) {
            const unsigned seed = chance();
            chance.seed(seed);
            now_testing = std::string(name) + " with random ROM " + std::to_string(seed);
            json x = c;
            std::string bytes(1 + below(8192), '\0');
            for (char &b : bytes)
                b = round % 2 ? any<char>({'\xd3', '\xdb', '\xed', '\xb3', '\x00', '\x80', '\x18', '\x02', '\x03', '\x06', '\x76', '\xfb', char(chance())})
                              : static_cast<char>(chance());
            if (bytes[0] == ':') // would be read as HEX
                bytes[0] = 0;
            std::ofstream(folder / "rom.bin", std::ios::binary) << bytes;
            Overrides o;
            o[rom]["image"] = (folder / "rom.bin").string();
            for (const auto &[ref, p] : c["components"].items())
                if (p["module"] == "compactflash")
                    o[ref] = {{"image", ""}, {"size_mb", "16"}};
            try {
                Simulator sim{{.seed = seed}};
                load_circuit(x, project.folder(), lib, o, sim);
                sim.start();
                for (int m = 0; m < sim.module_count(); m++)
                    if (sim.module_name(m) == "SW1") { // the reset button
                        send(sim, m, "press", "\1");
                        sim.run_until(kMs);
                        send(sim, m, "press", std::string(1, '\0'));
                    }
                for (int i = 2; i <= 20; i++) {
                    for (int m = 0; m < sim.module_count(); m++)
                        if (sim.module_name(m).starts_with("TERM") && below(2))
                            send(sim, m, "tty", std::string(1, static_cast<char>(chance())));
                        else if (below(40) == 0)
                            send(sim, m, "press", std::string(1, static_cast<char>(below(2))));
                    sim.run_until(i * kMs);
                }
            } catch (const std::exception &e) {
                std::printf("%s: %s\n", now_testing.c_str(), e.what());
                failures++;
            }
        }
    }
    // Contents that do not fit, are cut off or are not what they say.
    auto loads = [&](const std::string &text, const char *module = "2764") {
        std::ofstream(folder / "x.hex", std::ios::binary) << text;
        json c = empty();
        c["components"]["U"] = {{"module", module}, {"params", {{"image", (folder / "x.hex").string()}}}};
        Simulator sim{{}};
        try {
            load_circuit(c, "", lib, {}, sim);
            sim.start();
            return true;
        } catch (const std::exception &) {
            return false;
        }
    };
    CHECK(loads(std::string(8192, 'x')) && !loads(std::string(8193, 'x')));
    CHECK(loads(":0400000001020304F2\n:00000001FF\n"));
    CHECK(!loads(":0400000001020304F3\n:00000001FF\n")); // check sum
    CHECK(!loads(":04FFFE0001020304F5\n:00000001FF\n")); // beyond the chip
    for (const char *bad : {":", ":0", ":04000000", ":zz000000\n", ":FF000000\n", ":0000000"})
        CHECK(!loads(bad));
    for (int i = 0; i < 300; i++) { // must not crash, whatever it decides
        std::string s = ":0400000001020304F2\n:020000021000EC\n:00000001FF\n";
        for (int k = 0; k < 3; k++)
            s[static_cast<std::size_t>(below(static_cast<int>(s.size())))] = static_cast<char>(chance());
        (void)loads(s, i % 2 ? "2764" : "28c256");
    }
    fs::remove_all(folder);
}

void numbers() {
    double v = 7;
    for (const char *bad : {"", " ", "nan", "inf", "-inf", "NAN", "1e999", "k", "4k7k", "4.7k7", "1 2", "--1", "5 V", "1e", "0x", ".", "-"})
        if (parse_number(bad, v))
            std::printf("'%s' was taken for the number %g\n", bad, v), failures++;
    CHECK(v == 7);
    for (const auto &[text, want] : {std::pair{"4k7", 4700.0}, std::pair{"-4k7", -4700.0}, std::pair{"2R2", 2.2}, std::pair{"1M", 1e6},
                                     std::pair{"0", 0.0}, std::pair{"1e3", 1000.0}, std::pair{"100n", 1e-7}, std::pair{"0R47", 0.47}})
        CHECK(parse_number(text, v) && std::abs(v - want) <= std::abs(want) * 1e-12);
}

} // namespace

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc < 3)
        return 2;
    const int rounds = argc > 3 ? std::atoi(argv[3]) : 300;
    if (argc > 4)
        chance.seed(static_cast<unsigned>(std::strtoul(argv[4], nullptr, 10)));
#ifndef _WIN32 // a run that hangs ends the test
    std::signal(SIGALRM, [](int) {
        std::printf("hangs: %s\n", now_testing.c_str());
        _exit(1);
    });
#endif
    std::set_terminate([] {
        std::printf("crashed while testing: %s\n", now_testing.c_str());
        std::fflush(stdout);
        std::abort();
    });
    Library lib;
    lib.scan(argv[1]);
    auto timed = [](const char *name, auto f) {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        std::printf("%s: %.1f s\n", name, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        std::fflush(stdout);
    };
    timed("numbers", numbers);
    timed("limits", [&] { limits(lib); });
    timed("resistors", [&] { resistors(lib); });
    timed("logic", [&] { logic(lib); });
    timed("slices", [&] { slices(lib, argv[2]); });
    timed("garbage", [&] { garbage(lib, argv[2]); });
    timed("alone", [&] { alone(lib); });
    timed("nonsense", [&] { nonsense(lib, rounds); });
    std::printf("%s\n", failures ? "FAILED" : "abuse ok");
    return failures != 0;
}
