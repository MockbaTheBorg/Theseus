// Runs random code on the pin-level Z80 and on RunCPM's instruction-level Z80, comparing
// registers, memory writes and port output after every instruction.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "z80_oracle.h"
#include "z80_rig.h"

using namespace theseus;

namespace {

std::uint8_t port_value(std::uint8_t p) { return static_cast<std::uint8_t>(p * 167 + 13); }

std::vector<Out> expected_out;

// Replaces instructions that the two models define differently with NOPs.
void make_comparable(std::uint16_t pc, Z80Rig::Memory &pins) {
    std::uint8_t *oracle = oracle_mem;
    auto at = [&](int i) { return oracle[static_cast<std::uint16_t>(pc + i)]; };
    auto put = [&](int i, std::uint8_t v) {
        auto a = static_cast<std::uint16_t>(pc + i);
        oracle[a] = v;
        pins.patches.push_back({a, v}); // the instruction before may still use this byte
    };
    std::uint8_t op = at(0), op2 = at(1);
    auto nop = [&] { put(0, 0); };
    if (op == 0x76) // HALT
        nop();
    if (op == 0xdd || op == 0xfd) {
        int dst = op2 >> 3 & 7, src = op2 & 7;
        auto h = [](int x) { return x >= 4 && x <= 6; };
        bool ok = false;
        if (op2 < 0x40)
            ok = (op2 & 0xf) == 9 || (op2 >= 0x21 && op2 <= 0x26) || (op2 >= 0x2a && op2 <= 0x2e) ||
                 (op2 >= 0x34 && op2 <= 0x36);
        else if (op2 < 0x80)
            ok = op2 != 0x76 && (h(dst) || h(src));
        else if (op2 < 0xc0)
            ok = h(src);
        else
            ok = op2 == 0xcb || op2 == 0xe1 || op2 == 0xe3 || op2 == 0xe5 || op2 == 0xe9 || op2 == 0xf9;
        // DDCB forms that also copy the result to a register are undocumented.
        if (op2 == 0xcb && (at(3) & 7) != 6)
            put(3, (at(3) & 0xf8) | 6);
        if (!ok)
            nop();
    }
    if (op == 0xed) {
        bool ok = false;
        if (op2 >= 0x40 && op2 < 0x80)
            ok = (op2 & 7) < 4 || op2 == 0x44 || op2 == 0x45 || op2 == 0x4d || op2 == 0x46 || op2 == 0x56 ||
                 op2 == 0x5e || op2 == 0x47 || op2 == 0x4f || op2 == 0x57 || op2 == 0x67 || op2 == 0x6f;
        else if ((op2 & 0xe4) == 0xa0)
            ok = true;
        if (!ok)
            nop();
        else if ((op2 & 0xf4) == 0xb0) // the oracle runs repeats in one go: keep them single
            put(1, op2 & ~0x10);
    }
}

bool fail(std::uint64_t n, const char *what, const std::uint8_t *code, const oracle_regs &before,
          const oracle_regs &want, const oracle_regs &got) {
    std::printf("instruction %llu: %s differs\n  code %02X %02X %02X %02X\n", (unsigned long long)n, what, code[0],
                code[1], code[2], code[3]);
    auto show = [](const char *name, const oracle_regs &r) {
        std::printf("  %-7s PC %04X SP %04X AF %04X BC %04X DE %04X HL %04X IX %04X IY %04X AF' %04X BC' %04X DE' "
                    "%04X HL' %04X\n",
                    name, r.pc, r.sp, r.af, r.bc, r.de, r.hl, r.ix, r.iy, r.af1, r.bc1, r.de1, r.hl1);
    };
    show("before", before);
    show("oracle", want);
    show("pins", got);
    return false;
}

} // namespace

std::uint8_t oracle_in(std::uint8_t port) { return port_value(port); }
void oracle_out(std::uint8_t port, std::uint8_t value) { expected_out.push_back({port, value}); }

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    const std::uint64_t total = std::strtoull(argv[2], nullptr, 10);
    Z80Rig rig(argv[1], port_value);
    Z80Rig::Memory &mem = *rig.memory;
    std::fill(std::begin(oracle_mem), std::end(oracle_mem), 0); // NOPs until both sides are in step
    std::mt19937 rng(12345);
    rig.reset();

    auto pins = [&] {
        auto r = rig.cpu->registers();
        oracle_regs o{};
        std::uint16_t *f = &o.pc;
        for (int i = 0; i < 12; i++)
            f[i] = static_cast<std::uint16_t>(r[i].value);
        return o;
    };
    auto step = [&] { return rig.step(); };

    step();
    oracle_reset();
    oracle_regs now = pins();
    oracle_set(&now);

    std::vector<int> seen(7 * 256);
    std::vector<bool> visited(65536);
    for (std::uint64_t n = 0; n < total; n++) {
        if (n % 100 == 0) { // fresh code, except for the instruction already being executed
            visited.assign(65536, false);
            for (int i = 0; i < 65536; i++) {
                if (static_cast<std::uint16_t>(i - now.pc) < 4)
                    continue;
                unsigned r = rng();
                auto v = static_cast<std::uint8_t>(r);
                bool index = i > 0 && (oracle_mem[i - 1] & 0xdf) == 0xdd;
                if ((r >> 8) % 32 == 0)
                    v = (r >> 16 & 1) ? 0xdd : 0xfd;
                else if (index && (r >> 8) % 4 == 0)
                    v = 0xcb; // DDCB and FDCB are too rare otherwise
                mem.mem[i] = oracle_mem[i] = v;
            }
        }

        std::uint8_t code[4];
        for (int i = 0; i < 4; i++)
            code[i] = oracle_mem[static_cast<std::uint16_t>(now.pc + i)];
        mem.writes.clear();
        mem.out.clear();
        expected_out.clear();

        oracle_step();
        oracle_regs want;
        oracle_get(&want);
        mem.patches.clear();
        mem.patch_pc = want.pc;
        // Code seen before means a loop: change its opcode.
        visited[now.pc] = true;
        if (visited[want.pc]) {
            auto v = static_cast<std::uint8_t>(rng());
            oracle_mem[want.pc] = v;
            mem.patches.push_back({want.pc, v});
        }
        make_comparable(want.pc, mem);

        if (!step()) {
            std::printf("the CPU stopped fetching\n");
            fail(n, "progress", code, now, want, pins());
            return 1;
        }
        oracle_regs got = pins();

        bool block_io = code[0] == 0xed && (code[1] & 0xe6) == 0xa2; // undocumented flags
        int mask = block_io ? 0xff42 : 0xffd7;                       // bits 3 and 5 are undocumented
        if (((got.af ^ want.af) & mask) == 0)
            want.af = got.af;
        if (((got.af1 ^ want.af1) & 0xffd7) == 0)
            want.af1 = got.af1;
        const char *bad = nullptr;
        if (std::memcmp(&want, &got, sizeof want))
            bad = "register state";
        for (int i = 0; i < oracle_write_count; i++)
            if (mem.mem[oracle_writes[i]] != oracle_mem[oracle_writes[i]])
                bad = "memory";
        for (std::uint16_t a : mem.writes)
            if (mem.mem[a] != oracle_mem[a])
                bad = "memory";
        if (mem.out != expected_out)
            bad = "port output";
        if (bad) {
            fail(n, bad, code, now, want, got);
            return 1;
        }
        int page = code[0] == 0xcb ? 1 : code[0] == 0xed ? 2 : code[0] == 0xdd ? 3 : code[0] == 0xfd ? 4 : 0;
        if (page >= 3 && code[1] == 0xcb)
            seen[(page + 2) * 256 + code[3]]++;
        else
            seen[page * 256 + code[page ? 1 : 0]]++;

        oracle_set(&got);
        now = got;
    }

    const char *const names[] = {"plain", "CB", "ED", "DD", "FD", "DDCB", "FDCB"};
    const int least[] = {251, 256, 51, 85, 85, 32, 32};
    bool thin = false;
    std::printf("%llu instructions agree. Distinct opcodes:", (unsigned long long)total);
    for (int i = 0; i < 7; i++) {
        auto first = seen.begin() + i * 256;
        int covered = static_cast<int>(256 - std::count(first, first + 256, 0));
        thin |= covered < least[i];
        std::printf(" %s %d", names[i], covered);
    }
    std::printf("\n");
    auto w = rig.sim.warnings();
    for (const Warning &x : w)
        std::printf("unexpected warning: %s: %s\n", x.source.c_str(), x.message.c_str());
    if (thin)
        std::printf("coverage is too low\n");
    return w.empty() && !thin ? 0 : 1;
}
