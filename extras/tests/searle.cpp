// The drawn Searle computers against their netlists, and the design check of the first. None of this needs the ROMs.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// usage: test_searle MODULES EXTRAS_CIRCUITS
#include <cstdio>
#include <map>
#include <set>

#include "project.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

// The drawing in a folder must have the same connections as the netlist next to it.
Project same_circuit(const Library &lib, const fs::path &folder) {
    const SymbolStore store(lib);
    Project p;
    p.load(folder / (folder.filename().string() + ".theseus"));
    const Netlist drawn = extract_netlist(p.schematic, store);
    const theseus::Json listed = read_json(folder / "circuit.json");
    const std::map<std::string, std::string> renamed{{"RESET", "SW1"}, {"TERM", "TERM1"}, {"COLD", "SW1"}, {"WARM", "SW2"}};

    std::map<std::string, std::set<std::string>> nets;
    for (const auto &[range, members] : listed.at("nets").items()) {
        const auto names = expand_range(range);
        for (const std::string member : members) {
            const auto dot = member.find('.');
            std::string ref = member.substr(0, dot);
            if (ref == "VCC1" || ref == "GND1")
                continue;
            if (auto it = renamed.find(ref); it != renamed.end())
                ref = it->second;
            const auto pins = expand_range(member.substr(dot + 1));
            for (std::size_t i = 0; i < pins.size(); i++)
                nets[names[i]].insert(ref + "." + pins[i]);
        }
    }
    std::set<std::set<std::string>> a, b;
    for (const auto &[name, pins] : nets)
        a.insert(pins);
    std::map<std::string, std::set<std::string>> other;
    for (const auto &[pin, net] : drawn.pin_nets)
        if (pin.first[0] != 'C' || pin.first.starts_with("CF")) // the netlist has no capacitors
            other[net].insert(pin.first + "." + pin.second);
    for (const auto &[name, pins] : other)
        b.insert(pins);
    CHECK(a == b);

    for (const Problem &x : check_design(p, View::Sheet, store))
        if (x.where != "Circuit") // the ROM may be missing
            std::printf("%s: %s: %s\n", folder.filename().c_str(), x.where.c_str(), x.text.c_str()), failures++;
    return p;
}

void searle(const Library &lib, const fs::path &circuits) {
    const SymbolStore store(lib);
    same_circuit(lib, circuits / "searle-cpm");
    same_circuit(lib, circuits / "searle-cpm-sio0");
    same_circuit(lib, circuits / "searle-cpm-sd");
    Project p = same_circuit(lib, circuits / "searle-z80");

    // One capacitor less, and a wire to nowhere.
    std::erase_if(p.schematic.parts, [](const Part &x) { return x.ref == "C3" || x.ref == "R1" || x.ref == "U6"; });
    const auto found = check_design(p, View::Sheet, store);
    auto mentions = [&](const char *text) {
        for (const Problem &x : found)
            if (x.text.find(text) != std::string::npos)
                return true;
        return false;
    };
    CHECK(!mentions("capacitors of about")); // five chips, five capacitors
    CHECK(mentions("wire ends"));
    std::erase_if(p.schematic.parts, [](const Part &x) { return x.ref == "C4"; });
    bool missing = false;
    for (const Problem &x : check_design(p, View::Sheet, store))
        missing |= x.where == "Supply";
    CHECK(missing);
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    Library lib;
    lib.scan(argv[1]);
    searle(lib, argv[2]);
    std::printf("%s\n", failures ? "FAILED" : "searle ok");
    return failures != 0;
}
