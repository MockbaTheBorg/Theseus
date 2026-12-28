// Runs the NMOS 6502 core through tests of one instruction each, cycle by cycle. SPDX-License-Identifier: AGPL-3.0-or-later
//
// usage: test_m6502_steps FOLDER [OPCODE...]
//
// FOLDER holds a JSON file per opcode, 00.json to ff.json: an array of tests, each with the registers and the
// memory before ("initial") and after ("final"), and the bus cycles between ("cycles", as [address, value,
// "read" or "write"]). The memory is all RAM. Prints the first failures of each opcode, and exits with 1 if any.
//
// The JAM opcodes never end: they are followed for as many cycles as the file gives.
#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "../modules/cpu/m6502_core.h"
#include "json.h"

using namespace theseus;

namespace {

struct Seen {
    unsigned address, value;
    bool write;
};

int run_file(const std::string &path, int op) {
    std::ifstream in(path);
    if (!in) {
        std::printf("%02x: no file\n", op);
        return 0;
    }
    std::stringstream text;
    text << in.rdbuf();
    const Json tests = Json::parse(text.str());
    static std::array<std::uint8_t, 0x10000> mem{};
    int failed = 0, shown = 0;
    for (const Json &t : tests.get<Json::Array>()) {
        const Json &a = t["initial"], &b = t["final"];
        for (const Json &r : a["ram"].get<Json::Array>())
            mem[r[0].get<unsigned>()] = static_cast<std::uint8_t>(r[1].get<unsigned>());
        m6502::Core c;
        c.pc = static_cast<std::uint16_t>(a["pc"].get<unsigned>());
        c.s = static_cast<std::uint8_t>(a["s"].get<unsigned>());
        c.a = static_cast<std::uint8_t>(a["a"].get<unsigned>());
        c.x = static_cast<std::uint8_t>(a["x"].get<unsigned>());
        c.y = static_cast<std::uint8_t>(a["y"].get<unsigned>());
        c.p = static_cast<std::uint8_t>(a["p"].get<unsigned>() | 0x30);
        c.begin(false);
        std::vector<Seen> seen;
        const std::size_t want = t["cycles"].get<Json::Array>().size();
        for (std::size_t n = 0; n < 16 && !(n && c.cycle.sync) && !(c.cycle.jam && n >= want); n++) {
            const m6502::Cycle &y = c.cycle;
            if (y.write) {
                mem[y.address] = y.data;
                seen.push_back({y.address, y.data, true});
                c.next(0);
            } else {
                seen.push_back({y.address, mem[y.address], false});
                c.next(mem[y.address]);
            }
        }
        std::string why;
        const Json::Array &cycles = t["cycles"].get<Json::Array>();
        if (cycles.size() != seen.size())
            why = "takes " + std::to_string(seen.size()) + " cycles, not " + std::to_string(cycles.size());
        for (std::size_t i = 0; why.empty() && i < cycles.size(); i++) {
            const Json &e = cycles[i];
            if (e[0].get<unsigned>() != seen[i].address || e[1].get<unsigned>() != seen[i].value ||
                (e[2].get<std::string>() == "write") != seen[i].write) {
                char s[80];
                std::snprintf(s, sizeof s, "cycle %zu: %s %04x %02x, not %s %04x %02x", i + 1,
                              seen[i].write ? "write" : "read", seen[i].address, seen[i].value,
                              e[2].get<std::string>().c_str(), e[0].get<unsigned>(), e[1].get<unsigned>());
                why = s;
            }
        }
        auto reg = [&](const char *name, unsigned have, unsigned mask = 0xff) {
            const unsigned want = b[name].get<unsigned>() & mask;
            if (why.empty() && (have & mask) != want) {
                char s[60];
                std::snprintf(s, sizeof s, "%s is %x, not %x", name, have & mask, want);
                why = s;
            }
        };
        reg("pc", c.cycle.sync ? c.cycle.address : c.pc, 0xffff); // the next opcode is being fetched
        reg("s", c.s);
        reg("a", c.a);
        reg("x", c.x);
        reg("y", c.y);
        reg("p", c.p, 0xcf);
        for (const Json &r : b["ram"].get<Json::Array>())
            if (why.empty() && mem[r[0].get<unsigned>()] != r[1].get<unsigned>()) {
                char s[60];
                std::snprintf(s, sizeof s, "memory %04x is %02x, not %02x", r[0].get<unsigned>(),
                              mem[r[0].get<unsigned>()], r[1].get<unsigned>());
                why = s;
            }
        for (const Json &r : a["ram"].get<Json::Array>())
            mem[r[0].get<unsigned>()] = 0;
        for (const Json &r : b["ram"].get<Json::Array>())
            mem[r[0].get<unsigned>()] = 0;
        if (!why.empty()) {
            failed++;
            if (shown++ < 3)
                std::printf("%02x %s: %s\n", op, t["name"].get<std::string>().c_str(), why.c_str());
        }
    }
    std::printf("%02x: %zu tests, %d failed\n", op, tests.get<Json::Array>().size(), failed);
    return failed;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: test_m6502_steps FOLDER [OPCODE...]\n");
        return 2;
    }
    std::vector<int> ops;
    for (int i = 2; i < argc; i++)
        ops.push_back(std::stoi(argv[i], nullptr, 16));
    if (ops.empty())
        for (int i = 0; i < 256; i++)
            ops.push_back(i);
    int failed = 0;
    for (int op : ops) {
        char name[16];
        std::snprintf(name, sizeof name, "/%02x.json", op);
        failed += run_file(argv[1] + std::string(name), op);
    }
    return failed ? 1 : 0;
}
