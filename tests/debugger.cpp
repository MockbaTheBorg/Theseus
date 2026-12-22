// Breakpoints and steps of every CPU, through the runner as the window uses it. SPDX-License-Identifier: AGPL-3.0-or-later
#include <chrono>
#include <cstdio>
#include <thread>

#include <QApplication>

#include "debugger_window.h"
#include "project.h"
#include "runner.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

// Waits until the thread of the simulation stands still, or reports the chip that stopped it.
std::string wait(Runner &r) {
    for (int i = 0; i < 2000 && !r.still(); i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(r.still());
    const Runner::News n = r.take_news(false);
    if (n.error) {
        std::printf("error: %s\n", n.error->c_str());
        failures++;
    }
    return n.halted;
}

std::string picture; // where to save pictures of the window, if anywhere

void cpu(const Library &lib, const fs::path &project, const std::string &ref) {
    std::printf("%s\n", project.filename().string().c_str());
    Project p;
    p.load(project);
    SymbolStore store(lib);
    define(store, p.insides);
    Runner r;
    Runner::Options o;
    o.speed = 0;
    r.start(p.netlist(View::Sheet, store).circuit, p.folder(), lib, o);
    CHECK(r.cpus() == std::vector<std::string>{ref});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    r.set_paused(true);
    wait(r);
    const CpuDebug *c = r.cpu(ref);
    CHECK(c != nullptr);
    if (!c)
        return;

    // Steps: one instruction each, and the PC moves on to where the previous one led.
    for (int i = 0; i < 20; i++) {
        const std::uint64_t n = c->instructions(), pc = c->pc();
        const Instruction ins = c->disassemble(pc);
        CHECK(!ins.text.empty() && ins.length > 0);
        r.resume(ref, true);
        CHECK(wait(r) == ref);
        // An interrupt counts as one more: its call is made by the chip, and the step ends in the handler.
        CHECK(c->instructions() == n + 1 || c->instructions() == n + 2);
        if (c->instructions() > n + 2 || ins.text.empty()) {
            std::printf("  at %04llx: %s\n", static_cast<unsigned long long>(pc), ins.text.c_str());
            break;
        }
    }

    // A breakpoint where the program has been: a loop comes back to it.
    const std::uint64_t here = c->pc();
    r.set_breakpoints(ref, {here});
    r.set_paused(false);
    for (int round = 0; round < 3; round++) {
        CHECK(wait(r) == ref);
        CHECK(c->pc() == here);
        if (round < 2)
            r.set_paused(false);
    }
    r.set_breakpoints(ref, {}); // before going on, or the loop may stop there once more
    r.set_paused(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    r.set_paused(true);
    CHECK(wait(r).empty()); // paused by hand, not stopped by the chip
    CHECK(!r.memories().empty());
    if (!picture.empty()) { // to look at the window
        DebuggerWindow w(QString::fromStdString(ref));
        w.show_state(r.cpu(ref), r.memories(), false);
        w.show();
        QApplication::processEvents();
        w.grab().save(QString::fromStdString(picture + "-" + project.stem().string() + ".png"));
    }
    r.stop();
    CHECK(r.cpu(ref) == nullptr);
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc > 3)
        picture = argv[3];
    Library lib;
    lib.scan(argv[1]);
    const fs::path circuits = argv[2];
    cpu(lib, circuits / "examples/pic-clock/pic-clock.theseus", "U1");
    cpu(lib, circuits / "examples/87c51-lights/87c51-lights.theseus", "U1");
    cpu(lib, circuits / "examples/z80-pio-leds/z80-pio-leds.theseus", "U1");
    cpu(lib, circuits / "examples/msp430-meter/msp430-meter.theseus", "U1");
    std::printf(failures ? "%d failures\n" : "debugger ok\n", failures);
    return failures != 0;
}
