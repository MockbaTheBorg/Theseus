// Breakpoints and steps of every CPU, through the runner as the window uses it. SPDX-License-Identifier: AGPL-3.0-or-later
#include <chrono>
#include <cstdio>
#include <thread>

#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QShortcut>
#include <QTableWidget>

#include "debugger_window.h"
#include "project.h"
#include "runner.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

// Waits until the thread of the simulation stands still, or reports the chip that stopped it.
std::string wait(Runner &r, int ms = 10000) {
    for (int i = 0; i < ms / 5 && !r.still(); i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (ms < 10000 && !r.still()) { // allowed to go on: paused by hand
        r.set_paused(true);
        return wait(r).empty() ? std::string() : "?";
    }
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

    // Step over, as the window gives it: a call runs to its end, anything else is one step. A jump never lets the
    // chip run away.
    {
        DebuggerWindow w(QString::fromStdString(ref));
        QObject::connect(&w, &DebuggerWindow::step, [&] { r.resume(ref, true); });
        QObject::connect(&w, &DebuggerWindow::step_over, [&](std::uint64_t next) { r.resume(ref, false, next); });
        QPushButton *over = nullptr;
        for (QPushButton *b : w.findChildren<QPushButton *>())
            if (b->text().startsWith("Step over"))
                over = b;
        CHECK(over);
        int calls = 0, jumps = 0;
        auto step_over = [&] {
            const std::uint64_t n = c->instructions(), pc = c->pc();
            const Instruction ins = c->disassemble(pc);
            w.show_state(c, r.memories(), false);
            over->click();
            CHECK(wait(r) == ref);
            CHECK(c->instructions() > n);
            if (ins.over)
                calls++, CHECK(c->pc() == pc + std::uint64_t(ins.length));
            else if (c->pc() != pc + std::uint64_t(ins.length))
                jumps++;
        };
        for (int i = 0; over && i < 40; i++)
            step_over();
        // Then at the calls of the program, where it gets to one soon. Without breakpoints while stepping, or one
        // inside the call would stop it there.
        std::vector<std::uint64_t> at;
        for (std::uint64_t a = 0; a < std::min<std::uint64_t>(c->code_size(), 0x20000);) {
            const Instruction ins = c->disassemble(a);
            if (ins.over)
                at.push_back(a);
            a += std::uint64_t(std::max(ins.length, 1));
        }
        for (int i = 0; over && i < 3; i++) {
            r.set_breakpoints(ref, at);
            r.set_paused(false);
            const bool there = wait(r, 1000) == ref;
            r.set_breakpoints(ref, {});
            if (!there)
                break;
            CHECK(c->disassemble(c->pc()).over);
            step_over();
        }
        std::printf("  %zu calls in the program, %d stepped over, %d jumps taken\n", at.size(), calls, jumps);
        CHECK(jumps > 0);
    }

    // Watchpoints: each space over all its addresses, first for writes, then for reads. The chip stops before the
    // instruction after the one that wrote, and tells what it wrote where.
    const std::vector<std::string> spaces = c->spaces();
    CHECK(!spaces.empty());
    int caught = 0;
    for (int s = 0; s < static_cast<int>(spaces.size()); s++)
        for (bool write : {true, false}) {
            r.set_watchpoints(ref, {{s, 0, ~std::uint64_t(0) >> 1, !write, write}});
            r.set_paused(false);
            const bool there = wait(r, 1000) == ref;
            r.set_watchpoints(ref, {});
            if (!there)
                continue; // nothing touches it so soon
            caught++;
            CHECK(c->hit && c->hit->space == s && c->hit->write == write);
            CHECK(!c->disassemble(c->pc()).text.empty());
            if (c->hit)
                std::printf("  %s %s %llx: %lld\n", spaces[std::size_t(s)].c_str(), write ? "write" : "read",
                            static_cast<unsigned long long>(c->hit->address), static_cast<long long>(c->hit->value));
        }
    CHECK(caught >= 2);
    // A narrow one that nothing touches lets the chip run; a breakpoint then forgets the old hit.
    r.set_watchpoints(ref, {{0, 0x7ff0, 0x7ff0, false, false}});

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
    CHECK(!c->hit);
    r.set_watchpoints(ref, {});
    r.set_breakpoints(ref, {}); // before going on, or the loop may stop there once more
    r.set_paused(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    r.set_paused(true);
    CHECK(wait(r).empty()); // paused by hand, not stopped by the chip
    CHECK(!r.memories().empty());
    { // a watched place shows the bytes of the memory
        const auto memories = r.memories();
        const auto &[name, view] = memories.front();
        DebuggerWindow w(QString::fromStdString(ref));
        w.set_debugging({{}, {}, {{name, 1, 2}}});
        w.show_state(c, memories, false);
        QTableWidget *list = nullptr;
        for (QTableWidget *t : w.findChildren<QTableWidget *>())
            if (t->horizontalHeaderItem(0)->text() == "Where")
                list = t;
        CHECK(list && list->rowCount() == 1);
        if (list && list->rowCount() == 1 && view.bytes.size() > 2)
            CHECK(list->item(0, 1)->text().startsWith(QString("%1 %2").arg(view.bytes[1], 2, 16, QChar('0'))
                                                         .arg(view.bytes[2], 2, 16, QChar('0')).toUpper()));
    }
    if (!picture.empty()) { // to look at the window
        DebuggerWindow w(QString::fromStdString(ref));
        w.set_spaces(r.spaces(ref));
        w.set_debugging({{}, {{r.spaces(ref)[0], 0x40, 0x4f, false, true}},
                         {{r.memories().front().first, 0, 1}, {r.memories().front().first, 0x10, 8}}});
        w.show_state(r.cpu(ref), r.memories(), false);
        w.show();
        QApplication::processEvents();
        w.grab().save(QString::fromStdString(picture + "-" + project.stem().string() + ".png"));
    }
    r.stop();
    CHECK(r.cpu(ref) == nullptr);
}

// The window: a watchpoint typed in comes out in what the project keeps, and Delete takes it away.
void window() {
    DebuggerWindow w("U9");
    int changes = 0;
    QObject::connect(&w, &DebuggerWindow::debugging_changed, [&] { changes++; });
    w.set_debugging({{0x10}, {}});
    w.set_spaces({"memory", "I/O"});
    for (QComboBox *c : w.findChildren<QComboBox *>())
        if (c->findText("I/O") >= 0)
            c->setCurrentText("I/O");
    QLineEdit *from = nullptr, *to = nullptr;
    for (QLineEdit *e : w.findChildren<QLineEdit *>())
        (e->placeholderText() == "from" ? from : e->placeholderText() == "to" ? to : e) = e;
    CHECK(from && to);
    if (!from || !to)
        return;
    from->setText("8");
    to->setText("f");
    Q_EMIT from->returnPressed();
    const Debugging d = w.debugging();
    CHECK(changes == 1 && d.breakpoints == std::vector<std::uint64_t>{0x10});
    CHECK(d.watches.size() == 1 && d.watches[0] == (Watch{"I/O", 8, 15, false, true}));
    from->setText("zz"); // not an address
    Q_EMIT from->returnPressed();
    CHECK(w.debugging().watches.size() == 1);
    QListWidget *list = nullptr;
    for (QListWidget *l : w.findChildren<QListWidget *>())
        if (l->count() == 1)
            list = l;
    CHECK(list);
    if (!list)
        return;
    list->setCurrentRow(0);
    for (QShortcut *s : w.findChildren<QShortcut *>())
        if (s->key() == QKeySequence(QKeySequence::Delete))
            Q_EMIT s->activated();
    CHECK(w.debugging().watches.empty() && changes == 2);
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc > 3)
        picture = argv[3];
    Library lib;
    lib.scan(argv[1]);
    const fs::path circuits = argv[2];
    window();
    cpu(lib, circuits / "examples/pic-clock/pic-clock.theseus", "U1");
    cpu(lib, circuits / "examples/87c51-lights/87c51-lights.theseus", "U1");
    cpu(lib, circuits / "examples/z80-pio-leds/z80-pio-leds.theseus", "U1");
    cpu(lib, circuits / "examples/msp430-meter/msp430-meter.theseus", "U1");
    cpu(lib, circuits / "examples/avr-meter/avr-meter.theseus", "U1");
    cpu(lib, circuits / "examples/pic18-meter/pic18-meter.theseus", "U1");
    std::printf(failures ? "%d failures\n" : "debugger ok\n", failures);
    return failures != 0;
}
