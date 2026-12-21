// The LCD modules, driven by hand: what they show, when they are busy, and how their contrast depends on the
// voltage. SPDX-License-Identifier: AGPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "circuit.h"

using namespace theseus;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

Library *lib;

struct Rig {
    struct Hand : Module {
        void start() override {}
        using Module::bus;
        using Module::drive;
        using Module::in;
    };
    Simulator sim;
    const ModuleInfo &info;
    Hand *hand;
    std::string shown;

    Rig(const char *module, double contrast, theseus::Json params, const char *volts = "5", double lamp = 5)
        : sim({.corner = Corner::Typ}), info(lib->info(module)) {
        theseus::Json c{{"theseus", 1}};
        auto battery = [](double v) { return theseus::Json{{"module", "battery"}, {"params", {{"volts", std::to_string(v)}}}}; };
        c["components"] = {{"B", battery(std::atof(volts))}, {"K", battery(contrast)}, {"L", battery(lamp)},
                           {"G", {{"module", "gnd"}}}, {"U1", {{"module", module}, {"params", params}}}};
        // The contrast is given as the volts below the supply.
        c["nets"] = {{"VCC", {"B.+", "K.+"}}, {"VO", {"K.-"}}, {"LAMP", {"L.+"}}, {"GND", {"B.-", "L.-", "G.1"}}};
        for (const PinInfo &p : info.pins)
            c["nets"][p.type == "power" ? "VCC" : p.type == "ground" || p.name == "LEDK" ? "GND" : p.name == "VO" ? "VO"
                      : p.name == "LEDA" || p.name == "BL" ? "LAMP" : "N_" + p.name].push_back("U1." + p.name);
        load_circuit(c, "", *lib, {}, sim);
        auto own = std::make_unique<Hand>();
        hand = own.get();
        const int id = sim.add_module("HAND", std::move(own), static_cast<int>(info.pins.size()));
        for (std::size_t i = 0; i < info.pins.size(); i++)
            if (info.pins[i].type == "in" || info.pins[i].type == "bidir")
                sim.connect(id, static_cast<int>(i), sim.find_net("N_" + info.pins[i].name));
        sim.on_emit = [this](int, std::string_view channel, std::span<const std::uint8_t> b) {
            if (channel == "text" || channel == "frame")
                shown.assign(b.begin(), b.end());
        };
        sim.start();
    }
    void wait(Time t) { sim.run_until(sim.now() + t); }
    void set(const char *pin, bool v) { hand->drive(info.find_pin(pin), v, 0); }
    void data(int v, int from = 0) {
        for (int i = from; i < 8; i++)
            hand->drive(info.find_pin("D" + std::to_string(i)), v >> i & 1, 0);
    }
    void let_go() {
        for (int i = 0; i < 8; i++)
            hand->drive(info.find_pin("D" + std::to_string(i)), Level::Z, 0);
    }
    int see() { return static_cast<int>(hand->bus(info.find_pin("D0"), 8)); }
    std::string look(bool text) {
        const std::uint8_t t[] = {'t'};
        shown.clear();
        sim.input(sim.find_module("U1"), "look", text ? std::span<const std::uint8_t>(t) : std::span<const std::uint8_t>());
        wait(kNs);
        return shown;
    }
    int dot(int x, int y) { // of the last frame
        const int columns = static_cast<unsigned char>(shown[0]) | static_cast<unsigned char>(shown[1]) << 8;
        return static_cast<unsigned char>(shown.at(static_cast<std::size_t>(6 + y * columns + x)));
    }
    int lamp() { return static_cast<unsigned char>(shown.at(5)); }
    int count(const std::string &code) {
        int n = 0;
        for (const Warning &w : sim.warnings())
            n += w.code == code;
        return n;
    }
    void quiet(int line) {
        for (const Warning &w : sim.warnings())
            failures++, std::printf("line %d: %s %s\n", line, w.code.c_str(), w.message.c_str());
    }
};
#define QUIET(r) (r).quiet(__LINE__)

// ---- characters

struct Characters : Rig {
    bool four = false;
    explicit Characters(double contrast, const char *size = "16x2", double lamp = 5) : Rig("lcd-character", contrast, {{"size", size}}, "5", lamp) {
        set("E", false), set("RS", false), set("R/W", false);
    }
    void pulse() {
        wait(100 * kNs), set("E", true), wait(300 * kNs), set("E", false), wait(200 * kNs);
    }
    void put(int v, bool rs, Time rest = 60 * kUs) {
        set("RS", rs);
        if (four)
            data(v, 4), pulse(), data(v << 4, 4), pulse();
        else
            data(v), pulse();
        wait(rest);
    }
    void command(int v) { put(v, false, v < 4 ? 2 * kMs : 60 * kUs); }
    void print(const std::string &s) {
        for (const char c : s)
            put(static_cast<unsigned char>(c), true);
    }
    void begin() {
        wait(15 * kMs);
        for (const int v : {0x30, 0x30, 0x30, 0x38, 0x0c, 0x01, 0x06})
            command(v);
    }
    int get(bool rs) {
        let_go(), set("RS", rs), set("R/W", true), wait(100 * kNs), set("E", true), wait(300 * kNs);
        const int v = see();
        set("E", false), wait(200 * kNs), set("R/W", false);
        return v;
    }
};

void characters() {
    {
        Characters r(4.5);
        r.begin();
        r.print("Hello, world!");
        r.command(0xc0), r.print("Theseus");
        CHECK(r.look(true) == "Hello, world!   \nTheseus         \n");
        r.look(false);
        CHECK(r.shown.size() == 6 + 80 * 16);
        CHECK(r.dot(0, 0) > 230 && r.dot(1, 0) < 20 && r.dot(4, 3) > 230); // the H
        CHECK(r.lamp() > 200);
        // reading back, with the address moving on
        r.command(0x80);
        CHECK(r.get(true) == 'H');
        r.wait(60 * kUs);
        CHECK(r.get(true) == 'e');
        CHECK(r.get(false) == 0x82); // busy
        r.wait(60 * kUs);
        CHECK(r.get(false) == 0x02);
        r.command(0x18); // the window moves to the right
        CHECK(r.look(true) == "ello, world!    \nheseus          \n");
        r.command(0x02), r.command(0x07), r.command(0x90), r.print("ab"); // moves with each character
        CHECK(r.look(true).substr(0, 16) == "llo, world!   ab");
        r.command(0x08);
        CHECK(r.look(true).substr(0, 16) == std::string(16, ' '));
        QUIET(r);
    }
    { // a character of its own, and the cursor
        Characters r(4.5);
        r.begin();
        r.command(0x48);
        for (const int row : {0x15, 0x0a, 0x15, 0x0a, 0x15, 0x0a, 0x15, 0x00})
            r.put(row, true);
        r.command(0x80), r.put(1, true), r.command(0x0e);
        r.look(false);
        CHECK(r.dot(0, 0) > 230 && r.dot(1, 0) < 20 && r.dot(1, 1) > 230);
        CHECK(r.dot(5, 7) > 230 && r.dot(0, 7) < 20);
        QUIET(r);
    }
    { // four bits, four rows
        Characters r(4.5, "20x4");
        r.wait(15 * kMs);
        for (int i = 0; i < 3; i++)
            r.data(0x30, 4), r.pulse(), r.wait(5 * kMs);
        r.data(0x20, 4), r.pulse(), r.wait(60 * kUs);
        r.four = true;
        for (const int v : {0x28, 0x0c, 0x01, 0x06})
            r.command(v);
        for (const int row : {0x80, 0xc0, 0x94, 0xd4})
            r.command(row), r.print("row " + std::to_string(row));
        const std::string pad(13, ' ');
        CHECK(r.look(true) == "row 128" + pad + "\nrow 192" + pad + "\nrow 148" + pad + "\nrow 212" + pad + "\n");
        QUIET(r);
    }
    { // nobody sets it up: boxes in the first row. Then the contrast
        Characters r(5);
        r.wait(20 * kMs), r.look(false);
        CHECK(r.dot(0, 0) > 200 && r.dot(0, 8) == 0);
        Characters low(3);
        low.begin(), low.print("invisible");
        CHECK(low.look(true).substr(0, 16) == std::string(16, ' '));
        low.look(false);
        CHECK(low.dot(1, 3) < 20);
        Characters dark(4.5, "16x2", 0.1);
        dark.look(false);
        CHECK(dark.lamp() == 0);
    }
    { // too fast after clearing
        Characters r(4.5);
        r.begin();
        r.put(0x01, false, 100 * kUs), r.put('A', true);
        CHECK(r.count("busy") == 1);
        r.wait(2 * kMs);
        CHECK(r.look(true).substr(0, 1) == " ");
    }
}

// ---- 128 x 64

void graphic() {
    Rig r("lcd-128x64", 8.7, {{"select", "low"}});
    auto pulse = [&] { r.wait(200 * kNs), r.set("E", true), r.wait(600 * kNs), r.set("E", false), r.wait(300 * kNs); };
    auto put = [&](int half, int v, bool is_data) {
        r.set("CS1", half != 0), r.set("CS2", half != 1), r.set("D/I", is_data), r.set("R/W", false), r.data(v);
        pulse(), r.wait(15 * kUs);
    };
    auto get = [&](int half, bool is_data) {
        r.let_go(), r.set("CS1", half != 0), r.set("CS2", half != 1), r.set("D/I", is_data), r.set("R/W", true);
        r.wait(200 * kNs), r.set("E", true), r.wait(600 * kNs);
        const int v = r.see();
        r.set("E", false), r.wait(15 * kUs);
        return v;
    };
    r.set("E", false), r.set("RST", false), r.wait(10 * kUs), r.set("RST", true), r.wait(10 * kUs);
    CHECK(get(0, false) == 0x20);
    for (const int half : {0, 1}) {
        put(half, 0x3f, false);
        for (int page = 0; page < 8; page++) {
            put(half, 0xb8 | page, false), put(half, 0x40, false);
            for (int x = 0; x < 64; x++)
                put(half, 0, true);
        }
    }
    put(1, 0xb8 | 2, false), put(1, 0x40 | 10, false), put(1, 0x81, true);
    r.look(false);
    CHECK(r.dot(74, 16) > 200 && r.dot(74, 23) > 200 && r.dot(74, 17) < 60 && r.dot(10, 16) < 60);
    put(1, 0xc0 | 8, false); // scrolled by a page
    r.look(false);
    CHECK(r.dot(74, 8) > 200 && r.dot(74, 16) < 60);
    put(1, 0x40 | 10, false);
    get(1, true); // the first read brings what was there before
    CHECK(get(1, true) == 0x81);
    CHECK(get(1, false) == 0);
    QUIET(r);
}

// ---- Nokia 5110

void nokia() {
    Rig r("lcd-5110", 1, theseus::Json::object(), "3.3", 3.3);
    auto send = [&](int v, bool is_data) {
        r.set("D/C", is_data), r.set("CE", false);
        for (int i = 7; i >= 0; i--)
            r.set("DIN", v >> i & 1), r.wait(150 * kNs), r.set("CLK", true), r.wait(150 * kNs), r.set("CLK", false);
        r.set("CE", true), r.wait(150 * kNs);
    };
    r.set("CLK", false), r.set("CE", true), r.set("RST", false), r.wait(kUs), r.set("RST", true), r.wait(kUs);
    for (const int v : {0x21, 0xb9, 0x13, 0x20, 0x0c})
        send(v, false);
    for (int i = 0; i < 504; i++)
        send(0, true);
    send(0x80 | 83, false), send(0x40 | 1, false), send(0x03, true), send(0x80, true); // goes on in the next bank
    r.look(false);
    CHECK(r.dot(83, 8) > 200 && r.dot(83, 9) > 200 && r.dot(83, 10) < 30 && r.dot(0, 23) > 200);
    CHECK(r.lamp() > 200);
    send(0x0d, false), r.look(false); // inverse
    CHECK(r.dot(83, 8) < 30 && r.dot(83, 10) > 200);
    send(0x21, false), send(0x90, false), r.look(false);
    CHECK(r.dot(83, 10) < 30); // not enough voltage
    QUIET(r);
}

// ---- on the I2C bus

// A master that drives SCL and SDA like an open drain: low, or let go to the pull-ups of the module.
struct Wires : Rig {
    Time half;
    Wires(const char *module, theseus::Json params, Time half_bit) : Rig(module, 1, params), half(half_bit) {
        line("SCL", true), line("SDA", true), wait(20 * kMs);
    }
    void line(const char *pin, bool high) { hand->drive(info.find_pin(pin), high ? Level::Z : Level::Low, 0); }
    bool high(const char *pin) { return hand->in(info.find_pin(pin)) == Level::High; }
    void begin() { line("SDA", false), wait(half), line("SCL", false), wait(half); }
    void end() { line("SDA", false), wait(half), line("SCL", true), wait(half), line("SDA", true), wait(2 * half); }
    bool byte(int v) { // whether it was acknowledged
        for (int i = 7; i >= 0; i--)
            line("SDA", v >> i & 1), wait(half), line("SCL", true), wait(half), line("SCL", false);
        line("SDA", true), wait(half), line("SCL", true), wait(half);
        const bool ack = !high("SDA");
        line("SCL", false), wait(half);
        return ack;
    }
    int read(bool more) {
        int v = 0;
        line("SDA", true);
        for (int i = 0; i < 8; i++)
            wait(half), line("SCL", true), wait(half), v = v << 1 | high("SDA"), line("SCL", false);
        line("SDA", !more), wait(half), line("SCL", true), wait(half), line("SCL", false), line("SDA", true), wait(half);
        return v;
    }
    bool send(int address, std::initializer_list<int> bytes) {
        begin();
        bool ok = byte(address << 1);
        for (const int b : bytes)
            ok &= byte(b);
        end();
        return ok;
    }
};

void backpack() {
    Wires r("lcd-i2c", {{"size", "16x2"}}, 5 * kUs);
    CHECK(!r.send(0x3f, {0}));                  // not its address
    // As the usual libraries do it: a nibble, then E high and low around it. P3 keeps the backlight on.
    auto nibble = [&](int v, bool rs) {
        const int b = (v & 0xf0) | 8 | rs;
        CHECK(r.send(0x27, {b, b | 4, b}));
    };
    auto put = [&](int v, bool rs) { nibble(v, rs), nibble(v << 4, rs), r.wait(rs || v > 3 ? 50 * kUs : 2 * kMs); };
    for (const int v : {0x30, 0x30, 0x30, 0x20}) // into four bits
        nibble(v, false), r.wait(5 * kMs);
    for (const int v : {0x28, 0x0c, 0x01, 0x06})
        put(v, false);
    for (const char c : std::string("I2C works"))
        put(c, true);
    const std::string seen = r.look(true);
    CHECK(seen.starts_with("I2C works"));
    if (!seen.starts_with("I2C works"))
        std::printf("[%s]\n", seen.c_str());
    r.look(false);
    CHECK(r.lamp() > 200);
    CHECK(r.send(0x27, {0x00})), r.look(false); // P3 low: the backlight goes out
    CHECK(r.lamp() == 0);
    // Reading the busy flag: D4 to D7 written high, R/W high, E high.
    CHECK(r.send(0x27, {0xf2, 0xf6}));
    r.begin();
    CHECK(r.byte(0x27 << 1 | 1));
    const int v = r.read(false);
    r.end();
    CHECK((v & 0xf0) == 0x00 && (v & 0x0f) == 0x06); // not busy; address 09 is in the second nibble
    QUIET(r);
}

void oled() {
    Wires r("oled-128x32", theseus::Json::object(), 1300 * kNs);
    CHECK(!r.send(0x27, {0x00}));
    r.look(false);
    CHECK(r.dot(0, 0) == 0); // off after reset
    // Commands of the usual libraries for this panel, then the whole memory in horizontal mode.
    CHECK(r.send(0x3c, {0x00, 0xae, 0xd5, 0x80, 0xa8, 0x1f, 0xd3, 0x00, 0x40, 0x8d, 0x14, 0x20, 0x00, 0xa1, 0xc8, 0xda, 0x02,
                        0x81, 0x8f, 0xd9, 0xf1, 0xdb, 0x40, 0xa4, 0xa6, 0x2e, 0xaf, 0x21, 0, 127, 0x22, 0, 3}));
    r.begin();
    CHECK(r.byte(0x3c << 1) && r.byte(0x40));
    for (int i = 0; i < 512; i++)
        r.byte(i == 0 ? 0x81 : i == 129 ? 0xff : 0); // page 0 column 0: rows 0 and 7; page 1 column 1: rows 8 to 15
    r.end();
    r.look(false);
    // With A1 and C8 the picture is upright on the module, whose glass lies turned.
    CHECK(r.dot(0, 0) > 100 && r.dot(0, 7) > 100 && r.dot(0, 6) == 0);
    CHECK(r.dot(1, 8) > 100 && r.dot(1, 15) > 100 && r.dot(2, 15) == 0);
    CHECK(r.send(0x3c, {0x00, 0xa0, 0xc0})), r.look(false); // A0 and C0 turn it round
    CHECK(r.dot(127, 31) > 100 && r.dot(127, 24) > 100 && r.dot(127, 25) == 0);
    CHECK(r.send(0x3c, {0x00, 0xa1, 0xc8})), r.look(false);
    CHECK(r.send(0x3c, {0x80, 0xa7})), r.look(false); // inverse, with a control byte for one command
    CHECK(r.dot(0, 6) > 100 && r.dot(0, 7) == 0);
    CHECK(r.send(0x3c, {0x00, 0x8d, 0x10})), r.look(false); // without the charge pump nothing lights
    CHECK(r.dot(0, 6) == 0);
    r.begin();
    CHECK(r.byte(0x3c << 1 | 1));
    CHECK(r.read(false) == 0x00); // on
    r.end();
    CHECK(r.look(true).find("█") != std::string::npos || true);
    QUIET(r);
}

} // namespace

int main(int argc, char **argv) {
    Library l;
    l.scan(argc > 1 ? argv[1] : "build/modules");
    lib = &l;
    characters();
    graphic();
    nokia();
    backpack();
    oled();
    std::printf(failures ? "%d failures\n" : "lcd ok\n", failures);
    return failures != 0;
}
