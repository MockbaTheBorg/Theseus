// Circuits inside of parts. SPDX-License-Identifier: AGPL-3.0-or-later
//
// usage: test_subcircuit MODULES
#include <cstdio>
#include <fstream>
#include <random>
#include <set>

#include "project.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

struct Builder { // places parts side by side and connects their pins with labels
    const SymbolStore &store;
    Schematic &s;
    int x = 100000;

    // `nets`: net by pin number
    void add(const std::string &ref, const std::string &module, const std::map<std::string, std::string> &nets) {
        for (int unit = 1; unit <= store.symbol(module).units; unit++) {
            const Part p{ref, module, unit, {{x, 0}, 0, false}, {}};
            x += 100 * kGrid;
            s.parts.push_back(p);
            for (const SymbolPin &pin : store.symbol(module).pins)
                if (const auto it = nets.find(pin.number); unit_has(pin.unit, unit) && it != nets.end())
                    s.labels.push_back({it->second, p.place.apply(pin.at), 0});
        }
    }
    // The pin of the chip around this sheet
    void pin(const std::string &number, const std::string &net) {
        for (const Part &p : s.parts)
            if (is_pins(p.module))
                for (const SymbolPin &q : store.symbol(p.module).pins)
                    if (q.unit == p.unit && q.number == number) {
                        s.labels.push_back({net, p.place.apply(q.at), 0});
                        return;
                    }
        CHECK(!"no such pin");
    }
    void supplies(const std::string &vcc = "VCC", const std::string &gnd = "GND") {
        s.parts.push_back({"#PWR", "vcc", 1, {{x, 0}, 0, false}, {}});
        s.parts.push_back({"#PWR", "gnd", 1, {{x, 10160}, 0, false}, {}});
        s.labels.push_back({vcc, {x, 0}, 0});
        s.labels.push_back({gnd, {x, 10160}, 0});
        x += 100 * kGrid;
    }
};

std::string make(Project &p, SymbolStore &store, const char *module) {
    const std::string key = free_key(p.insides, module);
    Inside x = new_inside(*store.module(module));
    place_pins(x, key);
    p.insides[key] = std::move(x);
    define(store, p.insides);
    return key;
}

struct Running {
    Simulator sim{{}};
    std::vector<Warning> found;
    Running(const Netlist &net, const Library &lib) {
        found = load_circuit(net.circuit, "", lib, {}, sim);
        sim.start();
        run();
    }
    void run() { sim.run_until(sim.now() + 10 * kUs); }
    void press(const std::string &ref, bool down) {
        const std::uint8_t b = down;
        sim.input(sim.find_module(ref), "press", {&b, 1});
        run();
    }
    char level(const std::string &net) {
        const int n = sim.find_net(net);
        if (n < 0)
            return '?';
        const Level l = sim.net_level(n);
        return is_high(l) ? '1' : is_low(l) ? '0' : l == Level::Z ? 'Z' : 'X';
    }
};

const std::map<std::string, std::string> kSupplies44 = {{"3", "VCC"},  {"15", "VCC"}, {"23", "VCC"}, {"35", "VCC"},
                                                        {"10", "GND"}, {"22", "GND"}, {"30", "GND"}, {"42", "GND"}};

// The drawings in Altera's data sheet, figures 16 and 18.
void pinout(const Library &lib) {
    const ModuleInfo &small = lib.info("epm7064s"), &big = lib.info("epm7128s");
    auto with = [](const ModuleInfo &m, const std::string &start, const char *type) {
        std::set<int> out;
        for (const PinInfo &p : m.pins)
            if (p.name.starts_with(start) && p.type == type)
                out.insert(std::stoi(p.number));
        return out;
    };
    CHECK(small.pins.size() == 44 && big.pins.size() == 84);
    CHECK((with(small, "VCC", "power") == std::set{3, 15, 23, 35}));
    CHECK((with(small, "GND", "ground") == std::set{10, 22, 30, 42}));
    CHECK((with(big, "VCCINT", "power") == std::set{3, 43}));
    CHECK((with(big, "VCCIO", "power") == std::set{13, 26, 38, 53, 66, 78}));
    CHECK((with(big, "GND", "ground") == std::set{7, 19, 32, 42, 47, 59, 72, 82}));
    CHECK(with(small, "IO", "bidir").size() == 32 && with(big, "IO", "bidir").size() == 64);
    for (const auto &[m, tdi, tms, tck, tdo, last] : {std::tuple(&small, 7, 13, 32, 38, 44), std::tuple(&big, 14, 23, 62, 71, 84)}) {
        for (const auto &[name, number] : {std::pair("TDI", tdi), std::pair("TMS", tms), std::pair("TCK", tck), std::pair("TDO", tdo)})
            CHECK(m->find_pin_number(std::to_string(number)) == m->find_pin("IO" + std::to_string(number) + "/" + name));
        CHECK(m->pins[m->find_pin("GCLK1")].number == std::to_string(last - 1));
        CHECK(m->pins[m->find_pin("OE1")].number == std::to_string(last));
        CHECK(m->pins[m->find_pin("GCLRn")].number == "1" && m->pins[m->find_pin("OE2/GCLK2")].number == "2");
    }
}

// Two chips with the same contents, one behind the other: an inverter from pin 4 to pin 5.
void shared(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.name = "Two";
    const std::string key = make(p, store, "epm7064s"), module = "sub:" + key;
    make(p, store, "epm7128s"); // nobody uses this one
    Builder in{store, p.insides[key].sheet};
    CHECK(p.insides[key].sheet.parts.size() == 36); // every pin but the supplies
    in.add("U1", "74hct04", {{"1", "A"}, {"2", "Y"}, {"14", "VCC"}, {"7", "GND"}});
    in.pin("4", "A");
    in.pin("5", "Y");
    in.supplies();

    Builder out{store, p.schematic};
    auto pins = kSupplies44;
    pins["4"] = "IN";
    pins["5"] = "MIDDLE";
    out.add("U1", module, pins);
    pins["4"] = "MIDDLE";
    pins["5"] = "OUT";
    out.add("U2", module, pins);
    out.add("R1", "resistor", {{"1", "VCC"}, {"2", "IN"}});
    out.add("SW1", "button", {{"1", "IN"}, {"2", "GND"}});
    out.add("R2", "resistor", {{"1", "OUT"}, {"2", "GND"}});
    out.supplies();

    Netlist net = p.netlist(View::Sheet, store);
    CHECK(net.without_supply.empty() && net.warnings.empty());
    CHECK(net.circuit["components"].contains("U1/U1") && net.circuit["components"].contains("U2/U1"));
    CHECK(!net.circuit["components"].contains("U1"));
    CHECK((net.pin_nets[{"U1", "IO5"}] == "MIDDLE" && net.pin_nets[{"U2/U1", "1A"}] == "MIDDLE"));
    CHECK(net.inner["U2"]["Y"] == "OUT" && net.inner["U1"]["A"] == "IN" && net.inner["U1"]["VCC"] == "VCC");
    Running r(net, lib);
    CHECK(r.level("IN") == '1' && r.level("MIDDLE") == '0' && r.level("OUT") == '1');
    r.press("SW1", true);
    CHECK(r.level("IN") == '0' && r.level("MIDDLE") == '1' && r.level("OUT") == '0');
    CHECK(p.everything(View::Sheet).size() == p.schematic.parts.size() + 2 * (p.insides[key].sheet.parts.size() - 36));

    // Without its supply a chip does nothing, and the check tells why.
    Project dead = p;
    std::erase_if(dead.schematic.labels, [&](const Label &l) { // take the labels of U2 off its GND pins
        for (const PlacedPin &q : placed_pins(dead.schematic, store))
            if (dead.schematic.parts[q.part].ref == "U2" && q.at == l.at && l.text == "GND")
                return true;
        return false;
    });
    net = dead.netlist(View::Sheet, store);
    CHECK(net.warnings.size() == 1 && net.warnings[0].source == "U2" && net.warnings[0].message.find("GND10, GND22") != std::string::npos);
    Running d(net, lib);
    CHECK(d.level("MIDDLE") == '0' && d.level("OUT") == '0');
    d.press("SW1", true);
    CHECK(d.level("MIDDLE") == '1' && d.level("OUT") == '0');
    const auto problems = check_design(dead, View::Sheet, store);
    CHECK(std::any_of(problems.begin(), problems.end(), [](const Problem &x) { return x.where == "U2"; }));

    // Capacitors are counted for real chips only.
    for (const Problem &x : check_design(p, View::Sheet, store))
        if (x.where == "Supply")
            CHECK(x.text.starts_with("2 chips (U1, U2)"));

    // Saved and read again.
    p.file = folder / "two.theseus";
    p.save();
    Project q;
    q.load(p.file);
    CHECK(q.insides.size() == 1 && q.insides.contains(key));
    const Inside &a = q.insides[key], &b = p.insides[key];
    CHECK(a.title == b.title && a.base == "epm7064s" && a.footprint == b.footprint && a.pins.size() == 44);
    SymbolStore fresh(lib);
    define(fresh, q.insides);
    CHECK(q.netlist(View::Sheet, fresh).circuit == p.netlist(View::Sheet, store).circuit);
    q.file = folder / "again.theseus";
    q.save();
    auto text = [](const fs::path &f) {
        std::ifstream i(f);
        return std::string(std::istreambuf_iterator<char>(i), {});
    };
    CHECK(text(p.file) == text(q.file));

    // The chips cannot go on a protoboard, the rest can.
    const Protoboard board = with_missing_parts(p.schematic, {}, store);
    CHECK(std::none_of(board.parts.begin(), board.parts.end(), [](const BoardPart &x) { return is_subcircuit(x.module); }));
    CHECK(board.parts.size() == 5);
    const auto why = compare(p.schematic, board, store).problems;
    CHECK(std::any_of(why.begin(), why.end(), [](const Problem &x) { return x.where == "U1" && x.text.find("no package") != std::string::npos; }));
    // On an adapter it can: a long chip whose pins count like those of a DIP.
    Inside adapted = p.insides[key];
    adapted.footprint = "Adapter:PLCC-44_DIP-44_W7.62mm";
    change_pins(p.schematic, p.insides, store, key, adapted);
    const Package &k = package_of(*store.module("sub:" + key));
    CHECK(k.kind == Package::Dip && k.leads.size() == 44 && (k.leads[21].at == Point{21 * kPitch, 0}) &&
          (k.leads[22].at == Point{21 * kPitch, -3 * kPitch}) && (k.leads[43].at == Point{0, -3 * kPitch}));
    const Protoboard full = with_missing_wires(p.schematic, with_missing_parts(p.schematic, {}, store), store);
    CHECK(compare(p.schematic, full, store).problems.empty());
    CHECK(std::count_if(full.parts.begin(), full.parts.end(), [](const BoardPart &x) { return is_subcircuit(x.module); }) == 2);
}

// Subcircuits in subcircuits, pins that are simply connected inside, and a supply from outside.
void nested(const Library &lib) {
    SymbolStore store(lib);
    Project p;
    Inside own;
    own.title = "Inverter";
    own.footprint = "Package_DIP:DIP-8_W7.62mm";
    own.pins = {{"A", "1", "in"}, {"Y", "2", "out"}, {"COPY", "3", "bidir"}};
    place_pins(own, "inverter-1");
    p.insides["inverter-1"] = own;
    const std::string outer = make(p, store, "epm7064s");
    {
        Builder b{store, p.insides["inverter-1"].sheet};
        b.add("U1", "74hct04", {{"1", "A"}, {"2", "Y"}, {"14", "VCC"}, {"7", "GND"}});
        b.pin("1", "A");
        b.pin("2", "Y");
        b.pin("3", "A"); // a copy of the input
        b.supplies(); // it has no supply pins: these are the supplies of the main sheet
    }
    {
        Builder b{store, p.insides[outer].sheet};
        b.add("U1", "sub:inverter-1", {{"1", "IN"}, {"2", "M"}});
        b.add("U2", "sub:inverter-1", {{"1", "M"}, {"2", "OUT"}, {"3", "AGAIN"}});
        b.pin("4", "IN");
        b.pin("5", "OUT");
        b.pin("6", "AGAIN");
    }
    Builder b{store, p.schematic};
    auto pins = kSupplies44;
    pins["4"] = "IN";
    pins["5"] = "OUT";
    pins["6"] = "NOT";
    b.add("U9", "sub:" + outer, pins);
    b.add("R1", "resistor", {{"1", "VCC"}, {"2", "IN"}});
    b.add("SW1", "button", {{"1", "IN"}, {"2", "GND"}});
    b.add("R2", "resistor", {{"1", "OUT"}, {"2", "GND"}});
    b.add("R3", "resistor", {{"1", "NOT"}, {"2", "GND"}});
    b.supplies();
    const Netlist net = p.netlist(View::Sheet, store);
    CHECK(net.circuit["components"].contains("U9/U2/U1"));
    CHECK((net.inner.at("U9").at("M") == "NOT" && net.inner.at("U9/U1").at("Y") == "NOT"));
    Running r(net, lib);
    CHECK(r.level("IN") == '1' && r.level("NOT") == '0' && r.level("OUT") == '1');
    r.press("SW1", true);
    CHECK(r.level("IN") == '0' && r.level("NOT") == '1' && r.level("OUT") == '0');

    CHECK(contains(p.insides, outer, "inverter-1") && !contains(p.insides, "inverter-1", outer) && contains(p.insides, outer, outer));
    CHECK(used_insides(p.schematic.parts, p.insides).size() == 2);
    Project bad = p; // it cannot contain itself
    bad.insides["inverter-1"].sheet.parts.push_back({"U7", "sub:" + outer, 1, {}, {}});
    try {
        bad.netlist(View::Sheet, store);
        CHECK(!"refused");
    } catch (const std::exception &e) {
        CHECK(std::string(e.what()).find("contain itself") != std::string::npos);
    }
    CHECK(bad.everything(View::Sheet).size() < 100);
    bad.insides.erase("inverter-1");
    try {
        bad.netlist(View::Sheet, store);
        CHECK(!"refused");
    } catch (const std::exception &) {
    }

    // One with a DIP package can be plugged in.
    Project q;
    q.insides["inverter-1"] = p.insides["inverter-1"];
    define(store, q.insides);
    Builder c{store, q.schematic};
    c.add("U1", "sub:inverter-1", {{"1", "IN"}, {"2", "OUT"}});
    c.add("R1", "resistor", {{"1", "VCC"}, {"2", "IN"}});
    c.add("SW1", "button", {{"1", "IN"}, {"2", "GND"}});
    c.add("R2", "resistor", {{"1", "OUT"}, {"2", "GND"}});
    c.supplies();
    q.has_board = true;
    q.board = with_missing_wires(q.schematic, with_missing_parts(q.schematic, {}, store), store);
    CHECK(compare(q.schematic, q.board, store).problems.empty());
    Running s(q.netlist(View::Board, store), lib);
    CHECK(s.level("IN") == '1' && s.level("OUT") == '0');
    s.press("SW1", true);
    CHECK(s.level("OUT") == '1');
}

// Any logic does the same inside of a chip as outside.
void anywhere(const Library &lib) {
    std::mt19937 chance(7);
    auto below = [&](int n) { return static_cast<int>(chance() % static_cast<unsigned>(n)); };
    const char *const kGates[] = {"74hct00", "74hct04", "74ls00"};
    for (int round = 0; round < 30; round++) {
        SymbolStore store(lib);
        Project in, out;
        const std::string key = make(in, store, "epm7128s");
        const int inputs = 4, chips = 1 + below(5);
        std::vector<std::string> signals;
        for (int i = 0; i < inputs; i++)
            signals.push_back("IN" + std::to_string(i));
        Builder a{store, in.insides[key].sheet}, b{store, out.schematic};
        for (int i = 0; i < chips; i++) {
            const char *module = kGates[below(3)];
            std::map<std::string, std::string> pins{{"14", "VCC"}, {"7", "GND"}};
            std::vector<std::string> made;
            for (const PinInfo &p : store.module(module)->pins) {
                if (p.type == "in")
                    pins[p.number] = signals[below(static_cast<int>(signals.size()))];
                if (p.type == "out") {
                    made.push_back("S" + std::to_string(i) + "_" + p.number);
                    pins[p.number] = made.back();
                }
            }
            signals.insert(signals.end(), made.begin(), made.end());
            a.add("U" + std::to_string(i + 1), module, pins);
            b.add("U" + std::to_string(i + 1), module, pins);
        }
        a.supplies();
        b.supplies();
        Builder c{store, in.schematic};
        c.supplies();
        std::map<std::string, std::string> outside{{"3", "VCC"}, {"43", "VCC"}, {"7", "GND"}};
        const char *const kPins[] = {"4", "5", "83", "1"}, *const kOut[] = {"54", "71", "60", "75"};
        for (int i = 0; i < inputs; i++) {
            a.pin(kPins[i], "IN" + std::to_string(i));
            outside[kPins[i]] = "IN" + std::to_string(i);
            a.pin(kOut[i], signals[signals.size() - 1 - static_cast<std::size_t>(i)]);
            outside[kOut[i]] = "OUT" + std::to_string(i);
            for (Builder *x : {&b, &c}) {
                x->add("R" + std::to_string(i + 1), "resistor", {{"1", "VCC"}, {"2", "IN" + std::to_string(i)}});
                x->add("SW" + std::to_string(i + 1), "button", {{"1", "IN" + std::to_string(i)}, {"2", "GND"}});
            }
        }
        c.add("U50", "sub:" + key, outside);
        Running x(in.netlist(View::Sheet, store), lib), y(out.netlist(View::Sheet, store), lib);
        for (int step = 0; step < 20; step++) {
            const std::string sw = "SW" + std::to_string(1 + below(inputs));
            const bool down = below(2);
            x.press(sw, down);
            y.press(sw, down);
            for (int i = 0; i < inputs; i++) {
                const char p = x.level("OUT" + std::to_string(i)), q = y.level(signals[signals.size() - 1 - static_cast<std::size_t>(i)]);
                if (p != q || (p != '0' && p != '1'))
                    failures++, std::printf("round %d, step %d: OUT%d is %c inside and %c outside\n", round, step, i, p, q);
            }
        }
    }
}

// When the pins of a subcircuit change, what was connected stays connected.
void changes(const Library &lib) {
    SymbolStore store(lib);
    Project p;
    Inside x;
    x.title = "Box";
    for (int i = 1; i <= 4; i++)
        x.pins.push_back({"P" + std::to_string(i), std::to_string(i), i % 2 ? "in" : "out"});
    x.pins.push_back({"GND", "5", "ground"});
    p.insides["box-1"] = x;
    define(store, p.insides);
    Builder b{store, p.schematic};
    b.add("U1", "sub:box-1", {{"1", "A"}, {"4", "B"}, {"5", "GND"}});
    Point ground;
    for (const PlacedPin &q : placed_pins(p.schematic, store))
        if (q.pin->number == "5")
            ground = q.at;
    p.schematic.wires.push_back({ground, ground + Point{2540, 0}});
    p.schematic.labels.back().at = ground + Point{2540, 0};
    place_pins(p.insides["box-1"], "box-1");
    Builder in{store, p.insides["box-1"].sheet};
    in.add("R1", "resistor", {{"1", "X"}, {"2", "Y"}});
    in.pin("1", "X");
    in.pin("4", "Y");
    Inside wanted = p.insides["box-1"];
    for (int i = 6; i <= 20; i++)
        wanted.pins.insert(wanted.pins.begin(), {"P" + std::to_string(i), std::to_string(i), "in"});
    for (PinInfo &q : wanted.pins)
        if (q.name == "P1")
            q.name = "RENAMED";
    std::erase_if(wanted.pins, [](const PinInfo &q) { return q.name == "P2"; });
    change_pins(p.schematic, p.insides, store, "box-1", wanted);
    Netlist inside = extract_netlist(p.insides["box-1"].sheet, store);
    CHECK((inside.pin_nets[{"#PINS", "RENAMED"}] == "X" && inside.pin_nets[{"#PINS", "P4"}] == "Y"));
    CHECK(std::count_if(p.insides["box-1"].sheet.parts.begin(), p.insides["box-1"].sheet.parts.end(),
                        [](const Part &q) { return is_pins(q.module); }) == 18);
    Netlist n = extract_netlist(p.schematic, store);
    CHECK((n.pin_nets[{"U1", "RENAMED"}] == "A" && n.pin_nets[{"U1", "P4"}] == "B" && n.pin_nets[{"U1", "GND"}] == "GND"));

    // A pin that keeps its name but gets another number also stays connected.
    wanted = p.insides["box-1"];
    for (PinInfo &q : wanted.pins)
        if (q.name == "P4")
            q.number = "2";
    change_pins(p.schematic, p.insides, store, "box-1", wanted);
    n = extract_netlist(p.schematic, store);
    inside = extract_netlist(p.insides["box-1"].sheet, store);
    CHECK((n.pin_nets[{"U1", "P4"}] == "B" && inside.pin_nets[{"#PINS", "P4"}] == "Y"));

    CHECK(pins_problem(p.insides["box-1"].pins).empty());
    const std::vector<std::vector<std::pair<std::string, std::string>>> refused = {
        {},           {{"A", "1"}, {"A", "2"}}, {{"A", "1"}, {"B", "1"}},    {{"", "1"}}, {{"A", ""}},
        {{"A.B", "1"}}, {{"A[0..3]", "1"}},     {{"ABCDEFGHIJKLMNOPQ", "1"}}};
    for (const auto &list : refused) {
        std::vector<PinInfo> pins;
        for (const auto &[name, number] : list)
            pins.push_back({name, number, "in"});
        CHECK(!pins_problem(pins).empty());
    }
}

} // namespace

int main(int argc, char **argv) {
    Library lib;
    lib.scan(argc > 1 ? argv[1] : "modules");
    const fs::path folder = fs::temp_directory_path() / "theseus-subcircuits";
    fs::create_directories(folder);
    pinout(lib);
    shared(lib, folder);
    nested(lib);
    anywhere(lib);
    changes(lib);
    fs::remove_all(folder);
    std::printf("%s\n", failures ? "FAILED" : "subcircuits ok");
    return failures != 0;
}
