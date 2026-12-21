// Runs Frank Cringle's ZEXDOC/ZEXALL on the pin-level Z80, one process per test.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// usage: test_z80_zex MODULES ZEXALL.COM [JOBS]
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>

#include "z80_rig.h"

using namespace theseus;

namespace {

// BDOS calls 2 (character) and 9 (string), sending text to port 1.
constexpr std::uint8_t kBdos[] = {0x79, 0xfe, 0x02, 0x28, 0x0c, 0xfe, 0x09, 0xc0, 0x1a, 0xfe, 0x24,
                                  0xc8, 0xd3, 0x01, 0x13, 0x18, 0xf7, 0x7b, 0xd3, 0x01, 0xc9};

// Returns the exit status: 0 passed, 1 failed, 2 broken.
int run_one(const char *modules, const std::vector<char> &com, std::size_t table, int test) {
    Z80Rig rig(modules, [](std::uint8_t) { return 0xff; });
    std::uint8_t *m = rig.memory->mem;
    rig.memory->log_writes = false;
    std::copy(com.begin(), com.end(), m + 0x100);
    std::copy(std::begin(kBdos), std::end(kBdos), m + 0xf000);
    const std::uint8_t boot[] = {0xc3, 0x00, 0x01}, bdos[] = {0xc3, 0x00, 0xf0};
    const std::uint8_t done[] = {0xd3, 0x00, 0x18, 0xfe}; // reached by the final JP 0
    std::copy(std::begin(boot), std::end(boot), m);
    std::copy(std::begin(bdos), std::end(bdos), m + 5);
    m[table] = m[table + 2 * test]; // only this test, then the end marker
    m[table + 1] = m[table + 2 * test + 1];
    m[table + 2] = m[table + 3] = 0;

    rig.reset();
    rig.sim.run_until(rig.sim.now() + 10 * kUs);
    std::copy(std::begin(done), std::end(done), m);

    std::string text;
    for (bool running = true; running;) {
        rig.sim.run_until(rig.sim.now() + kMs);
        for (const Out &o : rig.memory->out) {
            if (o.port == 0)
                running = false;
            else
                text += static_cast<char>(o.value);
        }
        rig.memory->out.clear();
    }
    // Drop the banner and the closing line.
    std::string line;
    for (std::size_t a = 0; a < text.size();) {
        std::size_t b = text.find_first_of("\r\n", a);
        b = std::min(b, text.size());
        std::string l = text.substr(a, b - a);
        if (l.find("OK") != std::string::npos || l.find("ERROR") != std::string::npos)
            line = l;
        a = b + 1;
    }
    std::printf("%2d %s\n", test, line.empty() ? text.c_str() : line.c_str());
    std::fflush(stdout);
    if (!rig.sim.warnings().empty())
        std::printf("%2d unexpected: %s\n", test, rig.sim.warnings()[0].message.c_str());
    return line.empty() ? 2 : line.find("ERROR") != std::string::npos;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 3)
        return 2;
    std::ifstream f(argv[2], std::ios::binary);
    std::vector<char> com((std::istreambuf_iterator<char>(f)), {});
    auto byte = [&](std::size_t a) { return static_cast<std::uint8_t>(com.at(a - 0x100)); };

    // The main loop starts with LD HL,tests / LD A,(HL) / INC HL / OR (HL).
    std::size_t table = 0;
    for (std::size_t a = 0x100; a < 0x180 && a + 6 < 0x100 + com.size(); a++)
        if (byte(a) == 0x21 && byte(a + 3) == 0x7e && byte(a + 4) == 0x23 && byte(a + 5) == 0xb6)
            table = byte(a + 1) | byte(a + 2) << 8;
    if (!table) {
        std::fprintf(stderr, "%s: not ZEXDOC or ZEXALL\n", argv[2]);
        return 2;
    }
    int tests = 0;
    while (byte(table + 2 * tests) | byte(table + 2 * tests + 1))
        tests++;

    int jobs = argc > 3 ? std::atoi(argv[3]) : static_cast<int>(std::thread::hardware_concurrency());
    auto t0 = std::chrono::steady_clock::now();
    int next = 0, running = 0, passed = 0, bad = 0;
    while (next < tests || running) {
        if (next < tests && running < jobs) {
            std::fflush(stdout);
            pid_t pid = fork();
            if (pid == 0) {
                int r = run_one(argv[1], com, table, next);
                std::fflush(stdout);
                _exit(r);
            }
            if (pid < 0)
                return 2;
            next++;
            running++;
            continue;
        }
        int st = 0;
        wait(&st);
        running--;
        (WIFEXITED(st) && WEXITSTATUS(st) == 0 ? passed : bad)++;
    }
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%d of %d tests passed in %.0f s\n", passed, tests, s);
    return bad != 0;
}
