// Memories, timers, interfaces and clocks, each alone on the bench with its pins driven by hand.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <cstdio>
#include <functional>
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
        using Module::drive;
        using Module::drive_bus;
        using Module::fill_bus;
        using Module::bus;
        using Module::in;
    };
    Simulator sim;
    const ModuleInfo &info;
    Hand *hand;

    // `high` names the inputs that rest at a high level. `more` adds parts to the circuit, and `free` names the
    // inputs that those parts drive.
    Rig(const char *module, const std::vector<std::string> &high, theseus::Json params = theseus::Json::object(),
        Corner corner = Corner::Max, double vpp = 12, const std::function<void(theseus::Json &)> &more = {},
        const std::vector<std::string> &free = {})
        : sim({.corner = corner}), info(lib->info(module)) {
        theseus::Json c{{"theseus", 1}};
        c["components"] = {{"B", {{"module", "battery"}, {"params", {{"volts", "5"}}}}},
                           {"V", {{"module", "battery"}, {"params", {{"volts", std::to_string(vpp)}}}}},
                           {"N", {{"module", "battery"}, {"params", {{"volts", "5"}}}}},
                           {"G", {{"module", "gnd"}}},
                           {"U1", {{"module", module}, {"params", params}}}};
        c["nets"] = {{"VCC", {"B.+"}}, {"VPP", {"V.+"}}, {"VNEG", {"N.-"}}, {"GND", {"B.-", "V.-", "N.+", "G.1"}}};
        for (const PinInfo &p : info.pins) {
            const std::string power = p.min_volts > 6 ? "VPP" : p.min_volts < 0 ? "VNEG" : "VCC";
            c["nets"][p.type == "power" ? power : p.type == "ground" ? "GND" : p.name == "VPP" ? "VPP" : "N_" + p.name]
                .push_back("U1." + p.name);
        }
        if (more)
            more(c);
        load_circuit(c, "", *lib, {}, sim);
        auto own = std::make_unique<Hand>();
        hand = own.get();
        const int id = sim.add_module("HAND", std::move(own), static_cast<int>(info.pins.size()));
        for (std::size_t i = 0; i < info.pins.size(); i++)
            if (const std::string &t = info.pins[i].type; t != "power" && t != "ground" && t != "passive")
                sim.connect(id, static_cast<int>(i), sim.find_net("N_" + info.pins[i].name));
        sim.start();
        for (const PinInfo &p : info.pins)
            if (p.type == "in" && std::find(free.begin(), free.end(), p.name) == free.end())
                set(p.name, std::find(high.begin(), high.end(), p.name) != high.end());
        wait(2000);
    }
    void wait(double nanoseconds) { sim.run_until(sim.now() + ns(nanoseconds)); }
    void milli(double t) { wait(t * 1e6); }
    int pin(const std::string &name) const { return info.find_pin(name); }
    void set(const std::string &name, bool v) { hand->drive(pin(name), v, 0); }
    void put(const std::string &name, bool v, double t = 200) { set(name, v), wait(t); }
    void bits(const std::string &first, int count, unsigned v) { hand->drive_bus(pin(first), count, v, 0); }
    void open(const std::string &first, int count) { hand->fill_bus(pin(first), count, Level::Z, 0); }
    unsigned see(const std::string &first, int count) const {
        return static_cast<unsigned>(hand->bus(pin(first), count));
    }
    char at(const std::string &name) const {
        const Level l = hand->in(pin(name));
        return l == Level::Low ? '0' : l == Level::High ? '1' : l == Level::Z ? 'z' : 'x';
    }
    int count(const std::string &code) {
        int n = 0;
        for (const Warning &w : sim.warnings())
            n += w.code == code;
        return n;
    }
    void quiet(std::initializer_list<const char *> expected = {}) {
        for (const Warning &w : sim.warnings()) {
            if (std::any_of(expected.begin(), expected.end(), [&](const char *e) { return w.code == e; }))
                continue;
            failures++;
            std::printf("%s: %s %s\n", info.name.c_str(), w.code.c_str(), w.message.c_str());
        }
    }
};

void latches() {
    for (const char *name : {"74hc573", "74ls373"}) {
        Rig r(name, {"LE"});
        r.bits("D0", 8, 0xa5), r.wait(60);
        CHECK(r.see("Q0", 8) == 0xa5); // transparent
        r.bits("D0", 8, 0x3c), r.wait(60);
        CHECK(r.see("Q0", 8) == 0x3c);
        r.put("LE", 0), r.bits("D0", 8, 0xff), r.wait(60);
        CHECK(r.see("Q0", 8) == 0x3c);
        r.put("OE", 1);
        CHECK(r.at("Q3") == 'z');
        r.put("OE", 0);
        CHECK(r.see("Q0", 8) == 0x3c);
        r.put("LE", 1);
        CHECK(r.see("Q0", 8) == 0xff);
        r.quiet();
    }
}

// ---- memories

struct MemoryRig : Rig {
    int address_bits, data_bits;
    std::string select;
    bool enable;
    MemoryRig(const char *module, int a, theseus::Json params = theseus::Json::object(), Corner corner = Corner::Max)
        : Rig(module, {"CE", "CS", "OE", "WE", "RESET"}, params, corner), address_bits(a),
          data_bits(info.find_pin("D7") < 0 ? 4 : 8), select(info.find_pin("CE") < 0 ? "CS" : "CE"),
          enable(info.find_pin("OE") >= 0) {}
    void write(unsigned a, unsigned v) {
        bits("A0", address_bits, a), bits("D0", data_bits, v);
        wait(20);
        set(select, 0), put("WE", 0, 150);
        put("WE", 1, 10);
        set(select, 1), open("D0", data_bits), wait(100);
    }
    unsigned read(unsigned a) {
        bits("A0", address_bits, a);
        set(select, 0);
        if (enable)
            set("OE", 0);
        wait(300);
        const unsigned v = see("D0", data_bits);
        if (enable)
            set("OE", 1);
        set(select, 1), wait(100);
        return v;
    }
    void unlock(unsigned v, unsigned a = 0x5555, unsigned b = 0x2aaa) { write(a, 0xaa), write(b, 0x55), write(a, v); }
    void unlock_twice(unsigned at, unsigned v, unsigned a = 0x5555, unsigned b = 0x2aaa) {
        unlock(0x80, a, b), write(a, 0xaa), write(b, 0x55), write(at, v);
    }
};

void rams() {
    for (const auto &[name, bits] : {std::pair("62256", 15), std::pair("2114", 10)}) {
        MemoryRig r(name, bits);
        const unsigned mask = (1u << r.data_bits) - 1;
        for (unsigned a = 0; a < 1u << bits; a = a * 2 + 1)
            r.write(a, (a * 7 + 3) & mask);
        for (unsigned a = 0; a < 1u << bits; a = a * 2 + 1)
            CHECK(r.read(a) == ((a * 7 + 3) & mask));
        CHECK(r.at("D0") == 'z');
        r.quiet();
    }
}

// EPROMs of 5 V and of three supplies: an image of our own, read back. A 2708 has only CS.
void eproms() {
    for (const auto &[name, bits] : {std::pair("2708", 10), std::pair("2716", 11)}) {
        std::vector<char> image(1u << bits);
        for (std::size_t i = 0; i < image.size(); i++)
            image[i] = static_cast<char>(i * 5 + 1);
        std::FILE *out = std::fopen("eprom.bin", "wb");
        std::fwrite(image.data(), 1, image.size(), out);
        std::fclose(out);
        {
            MemoryRig r(name, bits, {{"image", "eprom.bin"}}, Corner::Min); // the rig waits 300 ns, less than 450
            for (unsigned a = 0; a < 1u << bits; a = a * 2 + 1)
                CHECK(r.read(a) == ((a * 5 + 1) & 0xff));
            CHECK(r.at("D0") == 'z');
            r.quiet();
        }
        std::remove("eprom.bin");
    }
}

void flashes() {
    {
        MemoryRig r("39sf010", 17);
        CHECK(r.read(0x1ffff) == 0xff);
        r.unlock(0xa0), r.write(0x12345, 0x5a);
        const unsigned a = r.read(0x12345), b = r.read(0x12345);
        CHECK((a & 0x80) == 0x80 && ((a ^ b) & 0x40)); // D7 is the complement, D6 toggles
        r.wait(20e3);
        CHECK(r.read(0x12345) == 0x5a && r.read(0x12344) == 0xff);
        r.write(0x12344, 0); // without a command
        CHECK(r.read(0x12344) == 0xff && r.count("command") == 1);
        r.unlock(0x90);
        CHECK(r.read(0) == 0xbf && r.read(1) == 0xb5);
        r.write(0, 0xf0);
        r.unlock(0xa0), r.write(0x13000, 0x11), r.wait(20e3);
        r.unlock_twice(0x12fff, 0x30);
        CHECK(!(r.read(0x12345) & 0x80));
        r.milli(10);
        CHECK(r.read(0x12345) == 0xff && r.read(0x13000) == 0x11);
        r.unlock_twice(0x5555, 0x10), r.milli(20);
        CHECK(r.read(0x13000) == 0xff);
        r.quiet({"command"});
    }
    {
        MemoryRig r("29f010", 17, {}, Corner::Typ);
        r.unlock(0xa0, 0x555, 0x2aa), r.write(0x4000, 0x0f), r.wait(10e3);
        r.unlock(0xa0, 0x555, 0x2aa), r.write(0x8000, 0x77), r.wait(10e3);
        r.unlock(0xa0, 0x555, 0x2aa), r.write(0x4000, 0xf0); // needs an erase
        r.wait(400e3);
        CHECK((r.read(0x4000) & 0x20) && r.count("not-erased") == 1);
        r.write(0, 0xf0);
        CHECK(r.read(0x4000) == 0);
        r.unlock_twice(0x4000, 0x30, 0x555, 0x2aa);
        r.write(0xc000, 0x30); // another sector within the time allowed
        CHECK(!(r.read(0x4000) & 8));
        r.milli(500);
        CHECK((r.read(0x4000) & 0x88) == 8);
        r.write(0, 0xb0); // suspend
        CHECK(r.read(0x8000) == 0x77 && r.read(0x4000) == 0x80);
        r.write(0, 0x30);
        CHECK(!(r.read(0x8000) & 0x80));
        r.milli(1600);
        CHECK(r.read(0x4000) == 0xff && r.read(0x8000) == 0x77);
        r.unlock(0x90, 0x555, 0x2aa);
        CHECK(r.read(0) == 1 && r.read(1) == 0x20 && r.read(2) == 0);
        r.quiet({"not-erased"});
    }
    {
        MemoryRig r("49f002", 18);
        for (unsigned a : {0x3c000u, 0x3a000u, 0x1ffffu}) {
            r.unlock(0xa0), r.write(a, 0x42), r.wait(50e3);
            CHECK(r.read(a) == 0x42);
        }
        r.unlock_twice(0x5555, 0x40); // lock the boot block
        r.unlock(0x90);
        CHECK(r.read(0) == 0xda && r.read(1) == 0x0b && r.read(2) == 1);
        r.unlock(0xf0);
        r.unlock_twice(0x3a123, 0x30), r.milli(200);
        CHECK(r.read(0x3a000) == 0xff && r.read(0x1ffff) == 0x42);
        r.unlock_twice(0x5555, 0x10), r.milli(200);
        CHECK(r.read(0x3c000) == 0x42 && r.read(0x1ffff) == 0xff);
        r.unlock_twice(0, 0x30), r.put("RESET", 0);
        CHECK(r.count("aborted") == 1);
        r.put("RESET", 1);
        CHECK(r.read(0x3c000) == 0x42);
        r.quiet({"aborted"});
    }
    {
        MemoryRig r("29c51002", 18);
        r.unlock(0xa0), r.write(0x3ffff, 0x99), r.wait(20e3);
        CHECK(r.read(0x3ffff) == 0x99);
        r.unlock_twice(0x3fe00, 0x30), r.milli(10);
        CHECK(r.read(0x3ffff) == 0xff);
        r.quiet();
    }
    for (const auto &[name, maker, device, page_time] :
         {std::tuple("29c010", 0x1fu, 0xd5u, 10.2), std::tuple("29ee010", 0xbfu, 0x07u, 10.3)}) {
        MemoryRig r(name, 17);
        for (unsigned i = 0; i < 128; i++)
            r.write(0x1080 + i, i);
        CHECK((r.read(0x10ff) & 0x80) == 0x80);
        r.milli(page_time);
        CHECK(r.read(0x1080) == 0 && r.read(0x10ff) == 127);
        r.unlock(0xa0), r.write(0x1081, 0x44), r.milli(page_time); // the rest of the page is lost
        CHECK(r.read(0x1081) == 0x44 && r.read(0x1082) == 0xff);
        r.write(0x1081, 0), r.milli(page_time); // protected now
        CHECK(r.read(0x1081) == 0x44 && r.count("protected") == 1);
        r.unlock(0x90), r.milli(page_time);
        CHECK(r.read(0) == maker && r.read(1) == device);
        r.unlock(0xf0), r.milli(page_time);
        r.unlock_twice(0x5555, 0x10), r.milli(20.3);
        CHECK(r.read(0x1081) == 0xff);
        r.quiet({"protected"});
    }
    {
        MemoryRig r("28f020", 18);
        r.write(0, 0x90);
        CHECK(r.read(0) == 1 && r.read(1) == 0x2a);
        r.write(0, 0x40), r.write(0x2aaaa, 0x3c), r.wait(10e3), r.write(0, 0xc0);
        CHECK(r.read(0) == 0x3c);
        r.write(0, 0);
        CHECK(r.read(0x2aaaa) == 0x3c);
        r.write(0, 0x20), r.write(0, 0x20), r.milli(10), r.write(0x2aaaa, 0xa0);
        CHECK(r.read(0) == 0xff);
        r.quiet({"over-erase"});
    }
    {
        Rig r("28f020", {"CE", "OE", "WE"}, {}, Corner::Max, 5); // VPP at 5 V
        r.set("CE", 0), r.put("WE", 0), r.put("WE", 1);
        CHECK(r.count("vpp") == 1);
    }
}

// ---- 82C54

struct TimerRig : Rig {
    explicit TimerRig(const char *module = "82c54", double pulse = 200)
        : Rig(module, {"CS", "RD", "WR", "GATE0", "GATE1", "GATE2"}), pulse(pulse) {}
    double pulse; // of WR, RD and the clocks
    void write(unsigned a, unsigned v) {
        bits("A0", 2, a), bits("D0", 8, v), set("CS", 0), wait(20);
        put("WR", 0, pulse), put("WR", 1, pulse), set("CS", 1), open("D0", 8), wait(200);
    }
    unsigned read(unsigned a) {
        bits("A0", 2, a), set("CS", 0), wait(40), put("RD", 0, pulse);
        const unsigned v = see("D0", 8);
        put("RD", 1, pulse), set("CS", 1), wait(200);
        return v;
    }
    void clock(int i, int n = 1) {
        for (const std::string c = "CLK" + std::to_string(i); n--;)
            put(c, 1, pulse), put(c, 0, pulse);
    }
    // The output after each of the next clocks.
    std::string wave(int i, int n) {
        std::string s;
        while (n--)
            clock(i), s += at("OUT" + std::to_string(i));
        return s;
    }
};

// ---- 8257

struct DmaRig : Rig {
    DmaRig() : Rig("8257", {"CS", "READY"}) {
        put("RESET", 1, 600), put("RESET", 0);
        bus_free();
    }
    void bus_free() { open("D0", 8), open("A0", 4), open("IOR", 2); }
    void write(unsigned a, unsigned v) {
        set("IOR", 1), set("IOW", 1), bits("A0", 4, a), bits("D0", 8, v), set("CS", 0), wait(50);
        put("IOW", 0, 300), put("IOW", 1, 50), set("CS", 1), bus_free(), wait(200);
    }
    unsigned read(unsigned a) {
        open("D0", 8), set("IOR", 1), set("IOW", 1), bits("A0", 4, a), set("CS", 0), wait(50), put("IOR", 0, 400);
        const unsigned v = see("D0", 8);
        put("IOR", 1, 50), set("CS", 1), bus_free(), wait(200);
        return v;
    }
    // One clock period of 500 ns.
    void clock() { put("CLK", 1, 250), put("CLK", 0, 250); }
};

// A block of three reads from memory on channel 2, which stops at its terminal count.
void dma() {
    DmaRig r;
    r.write(4, 0x34), r.write(4, 0x12); // channel 2 address, low then high
    r.write(5, 0x02), r.write(5, 0x80); // three transfers, reads from memory
    CHECK(r.read(4) == 0x34 && r.read(4) == 0x12);
    r.write(8, 0x44);                   // enable channel 2, stop at TC
    r.set("DRQ2", 1);
    for (int i = 0; i < 3; i++)
        r.clock();
    CHECK(r.at("HRQ") == '1' && r.at("AEN") == '0');
    r.set("HLDA", 1);
    std::string acks, tcs;
    unsigned high = 0, low = 0, strobes = 0;
    for (int i = 0; i < 20; i++) {
        r.put("CLK", 1, 250), r.put("CLK", 0, 250);
        if (r.at("ADSTB") == '1' && high == 0)
            high = r.see("D0", 8);
        acks += r.at("DACK2"), tcs += r.at("TC");
        if (r.at("MEMR") == '0' && r.at("IOW") == '0')
            strobes++, low = r.see("A0", 8);
    }
    CHECK(high == 0x12);
    CHECK(low == 0x36); // the last transfer
    CHECK(strobes >= 3);
    CHECK(acks.find("0") != std::string::npos);
    CHECK(tcs.find("1") != std::string::npos);
    CHECK(r.at("HRQ") == '0' && r.at("AEN") == '0');
    r.set("HLDA", 0), r.set("DRQ2", 0), r.wait(500);
    CHECK((r.read(8) & 0x04) != 0); // TC of channel 2
    CHECK((r.read(8) & 0x04) == 0); // reading cleared it
    CHECK(r.read(4) == 0x37);
    r.read(4);
    r.quiet();
}

// ---- 8275

struct CrtRig : Rig {
    CrtRig() : Rig("8275", {"CS", "RD", "WR", "DACK"}) {}
    void write(unsigned a, unsigned v) {
        set("A0", a), bits("D0", 8, v), set("CS", 0), wait(50);
        put("WR", 0, 300), put("WR", 1, 50), set("CS", 1), open("D0", 8), wait(200);
    }
    unsigned status() {
        set("A0", 1), set("CS", 0), wait(50), put("RD", 0, 300);
        const unsigned v = see("D0", 8);
        put("RD", 1, 50), set("CS", 1), wait(200);
        return v;
    }
    // One character clock, then the DMA it asks for: the first row while VRTC is high, the second otherwise.
    void clock() {
        put("CCLK", 1, 300), put("CCLK", 0, 300);
        for (int n = 0; at("DRQ") == '1' && n < 8; n++) {
            const char *row = at("VRTC") == '1' ? "ABCD" : "12\x90" "3";
            bits("D0", 8, static_cast<unsigned char>(row[sent++ % 4])), set("DACK", 0), wait(50);
            put("WR", 0, 300), put("WR", 1, 50), set("DACK", 1), open("D0", 8), wait(100);
        }
        if (at("VRTC") == '1' && last_vrtc == '0')
            sent = 0;
        last_vrtc = at("VRTC");
    }
    // What a clock shows: a blank, or the character with _ for LTEN and ~ for RVV.
    std::string cell() {
        if (at("VSP") == '1')
            return ".";
        std::string s(1, static_cast<char>(see("CC0", 7)));
        return s + (at("LTEN") == '1' ? "_" : "") + (at("RVV") == '1' ? "~" : "");
    }
    int sent = 0;
    char last_vrtc = '0';
};

// Two rows of four characters with two lines each, a cursor under B and a field attribute for reverse video.
void crt() {
    CrtRig r;
    r.write(1, 0x00); // reset
    for (unsigned p : {0x03, 0x01, 0x11, 0x70})
        r.write(0, p);
    r.write(1, 0x80), r.write(0, 1), r.write(0, 0); // the cursor in column 1 of row 0
    r.write(1, 0x20);                               // start display, one byte in each burst
    for (int i = 0; i < 36 * 3; i++)
        r.clock();
    std::string seen;
    for (int i = 0; i < 36 * 2; i++)
        r.clock(), seen += r.cell();
    CHECK(seen.find("ABCD..AB_CD..12.3~..12.3~..............") != std::string::npos);
    CHECK((r.status() & 0x24) == 0x24); // IR and VE
    CHECK((r.status() & 0x20) == 0);
    r.quiet();
}

// The 8253: the counters of the 82C54 at its own speed; the read-back command does nothing.
void timer_8253() {
    TimerRig r("8253", 450);
    r.write(3, 0x16), r.write(0, 4); // mode 3
    CHECK(r.wave(0, 9) == "110011001");
    r.write(3, 0x10), r.write(0, 3); // mode 0
    r.write(3, 0xc2);                // read back counter 0: ignored
    r.clock(0, 2);                   // the first loads the count
    CHECK(r.read(0) == 2);
    r.quiet();
}

void timer() {
    TimerRig r;
    r.write(3, 0x10), r.write(0, 4); // counter 0, mode 0, low byte
    CHECK(r.wave(0, 7) == "0000111");
    r.write(0, 2), r.clock(0);
    r.put("GATE0", 0);
    CHECK(r.wave(0, 3) == "000");
    r.put("GATE0", 1);
    CHECK(r.wave(0, 3) == "011");

    r.write(3, 0x52), r.write(1, 3); // counter 1, mode 1
    CHECK(r.wave(1, 2) == "11");
    r.put("GATE1", 0), r.put("GATE1", 1);
    CHECK(r.wave(1, 5) == "00011");
    r.put("GATE1", 0), r.put("GATE1", 1), r.clock(1, 2);
    r.put("GATE1", 0), r.put("GATE1", 1); // again
    CHECK(r.wave(1, 5) == "00011");

    r.write(3, 0x14), r.write(0, 3); // mode 2
    CHECK(r.wave(0, 9) == "110110110");
    r.put("GATE0", 0);
    CHECK(r.at("OUT0") == '1');
    r.clock(0, 2), r.put("GATE0", 1);
    CHECK(r.wave(0, 4) == "1101");

    r.write(3, 0x16), r.write(0, 4); // mode 3
    CHECK(r.wave(0, 9) == "110011001");
    r.write(3, 0x16), r.write(0, 5);
    CHECK(r.wave(0, 11) == "11100111001");

    r.write(3, 0x98), r.write(2, 3); // counter 2, mode 4
    CHECK(r.wave(2, 6) == "111011");
    r.write(3, 0x9a), r.write(2, 2); // mode 5
    CHECK(r.wave(2, 3) == "111");
    r.put("GATE2", 0), r.put("GATE2", 1);
    CHECK(r.wave(2, 5) == "11011");

    r.write(3, 0x34), r.write(0, 0x34), r.write(0, 0x12); // sixteen bits
    r.clock(0, 5);
    r.write(3, 0); // latch
    r.clock(0, 3);
    CHECK(r.read(0) == 0x30 && r.read(0) == 0x12);
    CHECK(r.read(0) == 0x2d && r.read(0) == 0x12);
    r.write(3, 0xc2); // read back count and status
    CHECK(r.read(0) == 0xb4 && r.read(0) == 0x2d && r.read(0) == 0x12);

    r.write(3, 0x31), r.write(0, 0), r.write(0, 1); // BCD
    r.clock(0, 2);
    CHECK(r.read(0) == 0x99 && r.read(0) == 0);
    r.quiet();
}

// ---- 82C55

struct PortRig : Rig {
    PortRig() : Rig("82c55", {"CS", "RD", "WR", "RESET"}) { put("RESET", 0); }
    void write(unsigned a, unsigned v) {
        bits("A0", 2, a), bits("D0", 8, v), set("CS", 0), wait(20);
        put("WR", 0), put("WR", 1), set("CS", 1), open("D0", 8), wait(600);
    }
    unsigned read(unsigned a) {
        bits("A0", 2, a), set("CS", 0), wait(20), put("RD", 0);
        const unsigned v = see("D0", 8);
        put("RD", 1), set("CS", 1), wait(500);
        return v;
    }
};

void ports() {
    PortRig r;
    CHECK(r.at("PA0") == 'z' && r.at("PB7") == 'z' && r.at("PC3") == 'z');
    r.write(3, 0x88); // A and B out, upper C in, lower C out
    r.write(0, 0x5a), r.write(1, 0xc3), r.write(2, 0xff);
    CHECK(r.see("PA0", 8) == 0x5a && r.see("PB0", 8) == 0xc3 && r.see("PC0", 4) == 15 && r.at("PC4") == 'z');
    CHECK(r.read(0) == 0x5a);
    r.write(3, 0x04), r.write(3, 0x0f); // clear bit 2; bit 7 is an input
    r.bits("PC4", 4, 6), r.wait(100);
    CHECK(r.see("PC0", 4) == 11 && r.read(2) == 0x6b);
    r.open("PC4", 4);

    r.write(3, 0xb4); // mode 1: A in, B out
    CHECK(r.at("PC5") == '0' && r.at("PC1") == '1' && r.at("PC3") == '0');
    r.hand->drive(r.pin("PC4"), true, 0), r.hand->drive(r.pin("PC2"), true, 0);
    r.wait(100);
    r.write(3, 0x09), r.write(3, 0x05); // both interrupts on
    CHECK(r.at("PC0") == '1' && r.at("PC3") == '0');
    r.bits("PA0", 8, 0x77);
    r.put("PC4", 0, 500);
    CHECK(r.at("PC5") == '1' && r.at("PC3") == '0');
    r.put("PC4", 1, 500);
    r.bits("PA0", 8, 0), r.wait(10);
    CHECK(r.at("PC3") == '1' && (r.read(2) & 0x3f) == 0x3f);
    CHECK(r.read(0) == 0x77);
    CHECK(r.at("PC5") == '0' && r.at("PC3") == '0');
    r.open("PA0", 8);
    r.write(1, 0x21);
    CHECK(r.see("PB0", 8) == 0x21 && r.at("PC1") == '0' && r.at("PC0") == '0');
    r.put("PC2", 0, 500);
    CHECK(r.at("PC1") == '1' && r.at("PC0") == '0');
    r.put("PC2", 1, 500);
    CHECK(r.at("PC0") == '1');

    r.open("PC0", 8);
    r.write(3, 0xc0); // mode 2
    r.hand->drive(r.pin("PC4"), true, 0), r.hand->drive(r.pin("PC6"), true, 0);
    r.write(0, 0x3c);
    CHECK(r.at("PA0") == 'z' && r.at("PC7") == '0');
    r.put("PC6", 0, 500);
    CHECK(r.see("PA0", 8) == 0x3c && r.at("PC7") == '1');
    r.put("PC6", 1, 500);
    CHECK(r.at("PA0") == 'z');
    r.quiet();
}

// ---- chips on the bus of a Z80

struct Z80Rig : Rig {
    explicit Z80Rig(const char *module) : Rig(module, {"CE", "M1", "IORQ", "RD", "IEI"}) {
        ticks(4);
        set("RESET", 1), ticks(2);
    }
    void tick() { put("CLK", 1, 125), put("CLK", 0, 125); } // 4 MHz
    void ticks(int n) {
        while (n--)
            tick();
    }
    // The address pins have to be set. The chip sees IORQ on the second edge.
    unsigned transfer(int data) {
        set("CE", 0);
        if (data >= 0)
            bits("D0", 8, static_cast<unsigned>(data));
        wait(60), tick();
        set("IORQ", 0), set("RD", data >= 0), tick(), tick();
        const unsigned v = see("D0", 8);
        set("IORQ", 1), set("RD", 1), wait(100);
        set("CE", 1), open("D0", 8), tick();
        return v;
    }
    void fetch(unsigned opcode) {
        put("M1", 0, 50), put("RD", 0, 50);
        bits("D0", 8, opcode), tick(), tick();
        set("RD", 1), set("M1", 1), wait(50), open("D0", 8), tick();
    }
    void return_from_interrupt() { fetch(0xed), fetch(0x4d); }
    unsigned acknowledge() {
        set("M1", 0), ticks(2), set("IORQ", 0), ticks(2);
        const unsigned v = see("D0", 8);
        set("IORQ", 1), set("M1", 1), tick();
        return v;
    }
};

struct CtcRig : Z80Rig {
    CtcRig() : Z80Rig("z80-ctc") {}
    void write(unsigned channel, int v) { bits("CS0", 2, channel), transfer(v); }
    unsigned read(unsigned channel) { return bits("CS0", 2, channel), transfer(-1); }
    void trigger(int i) {
        const std::string name = "CLK/TRG" + std::to_string(i);
        set(name, 1), ticks(3), set(name, 0), ticks(3);
    }
};

void ctc() {
    CtcRig r;
    CHECK(r.at("INT") == 'z' && r.at("IEO") == '1' && r.at("ZC/TO0") == '0');
    r.write(0, 0x50); // vector
    r.write(0, 0xd5), r.write(0, 3); // counter, rising edge, interrupts
    CHECK(r.read(0) == 3);
    r.trigger(0), r.trigger(0);
    CHECK(r.read(0) == 1 && r.at("INT") == 'z');
    r.trigger(0);
    CHECK(r.read(0) == 3 && r.at("INT") == '0' && r.at("IEO") == '0');

    // A timer on channel 2: 16 * 5 clocks, with a pulse of one and a half.
    r.write(2, 0x85), r.write(2, 5);
    int high = 0, rises = 0, between = 0;
    bool was = false;
    for (int i = 0; i < 800; i++) { // half clocks
        r.put("CLK", i % 2 == 0, 125);
        const bool now = r.at("ZC/TO2") == '1';
        rises += now && !was;
        high += now && rises == 1;
        between += rises == 1;
        was = now;
    }
    CHECK((rises == 4 || rises == 5) && high == 3 && between == 160);

    CHECK(r.acknowledge() == 0x50); // channel 0 first
    CHECK(r.at("INT") == 'z'); // channel 2 has to wait
    r.fetch(0), r.return_from_interrupt();
    CHECK(r.at("INT") == '0' && r.acknowledge() == 0x54);
    r.write(2, 0x03); // stop it
    r.return_from_interrupt();
    CHECK(r.at("INT") == 'z' && r.at("IEO") == '1');

    r.write(1, 0x1d), r.write(1, 2); // a timer that waits for its trigger
    r.ticks(100);
    CHECK(r.read(1) == 2);
    r.set("CLK/TRG1", 1), r.ticks(20);
    CHECK(r.read(1) == 1);
    r.quiet();
}

void dart() {
    Z80Rig r("z80-dart");
    auto write = [&](bool channel_b, bool control, int v) {
        r.set("B/A", channel_b), r.set("C/D", control), r.transfer(v);
    };
    auto read = [&](bool channel_b, bool control) {
        return r.set("B/A", channel_b), r.set("C/D", control), r.transfer(-1);
    };
    for (const char *p : {"RXDA", "RXDB", "RIA", "RIB", "CTSA", "DCDA"})
        r.set(p, 1);
    r.ticks(2);
    write(false, true, 0x18);
    for (int v : {4, 0x04, 3, 0xc1, 5, 0xea, 1, 1}) // x1 clock, 8 bits, external interrupts
        write(false, true, v);
    CHECK((read(false, true) & 0x1c) == 0x04);
    r.set("RIA", 0), r.ticks(4); // it rings
    CHECK(r.at("INT") == '0' && (read(false, true) & 0x10));
    write(false, true, 0x10), r.ticks(4);
    CHECK(r.at("INT") == 'z');
    write(false, false, 0x65);
    std::string sent;
    for (int i = 0; i < 14; i++) {
        r.set("RXCA", 1), r.set("TXCA", 1), r.ticks(2);
        r.set("RXCA", 0), r.set("TXCA", 0), r.ticks(2);
        sent += r.at("TXDA");
        r.set("RXDA", r.at("TXDA") == '1'), r.wait(50); // back into its receiver
    }
    CHECK(sent.find("0101001101") != std::string::npos);
    CHECK((read(false, true) & 1) && read(false, false) == 0x65);
    r.quiet();
}

// ---- real time clocks

struct ClockRig : Rig {
    ClockRig(const char *module, const char *time, bool motorola = false)
        : Rig(module, motorola ? std::vector<std::string>{"CS", "MOT", "RESET"}
                               : std::vector<std::string>{"CS", "R/W", "DS", "RESET"}, {{"time", time}}) {}
    void address(unsigned a) {
        set("CS", 0), set("AS", 1), bits("AD0", 8, a), wait(100);
        put("AS", 0, 30), open("AD0", 8), wait(30);
    }
    void write(unsigned a, unsigned v) {
        address(a), bits("AD0", 8, v), put("R/W", 0), put("R/W", 1, 20);
        open("AD0", 8), put("CS", 1);
    }
    unsigned read(unsigned a) {
        address(a), put("DS", 0);
        const unsigned v = see("AD0", 8);
        put("DS", 1), put("CS", 1);
        return v;
    }
};

void clocks() {
    ClockRig r("ds12c887", "2027-12-31 23:59:58");
    CHECK(r.read(0) == 0x58 && r.read(4) == 0x23 && r.read(6) == 6 && r.read(9) == 0x27 && r.read(50) == 0x20);
    r.milli(2100);
    CHECK(r.read(0) == 0 && r.read(2) == 0 && r.read(4) == 0 && r.read(6) == 7 && r.read(7) == 1 && r.read(8) == 1 &&
          r.read(9) == 0x28);
    r.write(0x7f, 0xa5);
    CHECK(r.read(0x7f) == 0xa5);

    r.write(11, 0x86); // stop, binary, 24 hours
    for (const auto &[a, v] : {std::pair(0, 59), {2, 59}, {4, 12}, {6, 3}, {7, 28}, {8, 2}, {9, 27}, {1, 0}, {3, 0xff}, {5, 0xff}})
        r.write(static_cast<unsigned>(a), static_cast<unsigned>(v));
    r.read(12);
    r.write(11, 0x24); // run, with the alarm, 12 hours
    r.write(4, 0x8c); // 12 PM
    r.milli(1000);
    CHECK(r.read(0) == 0 && r.read(4) == 0x81 && r.read(7) == 28 && r.at("IRQ") == '0');
    CHECK((r.read(12) & 0xf0) == 0xf0 && (r.wait(3000), r.at("IRQ") == 'z'));

    r.write(10, 0x2f), r.write(11, 0x4c); // 2 Hz on the pin and as an interrupt
    r.read(12), r.wait(3000);
    int rises = 0, requests = 0;
    for (int i = 0; i < 200; i++) {
        const bool was = r.at("SQW") == '1';
        r.milli(10);
        rises += !was && r.at("SQW") == '1';
        if (r.at("IRQ") == '0')
            requests++, r.read(12), r.wait(3000);
    }
    CHECK(rises == 4 && requests == 4);
    r.put("RESET", 0, 10e3);
    CHECK(r.at("SQW") == '0');
    r.quiet();

    ClockRig m("ds1287", "2026-06-01 08:30:00", true);
    m.address(4), m.put("R/W", 1, 60), m.put("DS", 1);
    CHECK(m.see("AD0", 8) == 8);
    m.put("DS", 0), m.put("CS", 1);
    m.quiet();
}

// ---- dynamic memories

struct DramRig : Rig {
    int lines;
    DramRig(const char *module, int lines, theseus::Json params = theseus::Json::object(), Corner corner = Corner::Max)
        : Rig(module, {"RAS", "CAS", "W"}, params, corner), lines(lines) {
        wait(100e3);
        for (int i = 0; i < 8; i++)
            refresh(i);
    }
    void refresh(unsigned row) {
        bits("A0", lines, row), put("RAS", 0, 200), put("RAS", 1, 150);
    }
    void open_row(unsigned row) { bits("A0", lines, row), wait(5), put("RAS", 0, 30); }
    void write(unsigned row, unsigned column, bool v) {
        open_row(row);
        bits("A0", lines, column), set("D", v), put("W", 0, 10), put("CAS", 0, 100);
        CHECK(at("Q") == 'z'); // an early write leaves the output alone
        set("W", 1), set("CAS", 1), put("RAS", 1, 150);
    }
    char read(unsigned row, unsigned column) {
        open_row(row);
        bits("A0", lines, column), wait(10), put("CAS", 0, 200);
        const char c = at("Q");
        set("CAS", 1), put("RAS", 1, 150);
        CHECK(at("Q") == 'z');
        return c;
    }
};

void drams() {
    for (const auto &[name, lines] : {std::pair{"4164", 8}, {"41256", 9}, {"hm50256", 9}, {"m511000", 10}}) {
        for (Corner c : {Corner::Min, Corner::Typ, Corner::Max}) {
            DramRig r(name, lines, {}, c);
            const unsigned top = (1u << lines) - 1;
            const std::pair<unsigned, unsigned> places[] = {{0, 0}, {top, 0}, {0, top}, {top, top}, {top / 2 + 1, 1}, {1, top / 2 + 1}};
            for (int turn = 0; turn < 2; turn++) {
                int n = turn;
                for (const auto &[row, column] : places)
                    r.write(row, column, n++ & 1);
                n = turn;
                for (const auto &[row, column] : places)
                    CHECK(r.read(row, column) == (n++ & 1 ? '1' : '0'));
            }
            // Page mode, and a late write that reads the old bit first.
            r.write(3, 4, 1), r.write(3, 5, 0);
            r.open_row(3);
            r.bits("A0", lines, 4), r.wait(10), r.put("CAS", 0, 120);
            CHECK(r.at("Q") == '1');
            r.put("CAS", 1, 80), r.bits("A0", lines, 5), r.wait(5), r.put("CAS", 0, 120);
            CHECK(r.at("Q") == '0');
            r.set("D", 1), r.wait(5), r.put("W", 0, 60);
            CHECK(r.at("Q") == '0');
            r.set("W", 1), r.set("CAS", 1), r.put("RAS", 1, 150);
            CHECK(r.read(3, 5) == '1');
            // Hidden refresh: CAS stays low and the output keeps the bit.
            r.open_row(3);
            r.bits("A0", lines, 4), r.wait(10), r.put("CAS", 0, 160), r.put("RAS", 1, 150);
            CHECK(r.at("Q") == '1');
            r.put("RAS", 0, 200);
            CHECK(r.at("Q") == '1');
            r.set("CAS", 1), r.put("RAS", 1, 150);
            r.quiet();
        }
    }
    // Without refresh the datasheet promises nothing, but the bits stay for a while. With refresh all is well.
    {
        DramRig r("4164", 8, {{"holds", "0.05"}});
        for (unsigned c = 0; c < 32; c++)
            r.write(9, c, 1), r.write(10, c, 1);
        for (int ms = 0; ms < 60; ms++)
            r.milli(1), r.refresh(128 + 10); // 7 bits count
        int kept = 0;
        for (unsigned c = 0; c < 32; c++) {
            CHECK(r.read(10, c) == '1');
            kept += r.read(9, c) == '1';
        }
        CHECK(kept < 28);
        CHECK(r.count("refresh"));
        r.quiet({"refresh"});
    }
    {
        DramRig r("41256", 9);
        r.write(200, 7, 1);
        for (int ms = 0; ms < 12; ms++) { // CAS before RAS: the chip counts the rows itself
            for (int i = 0; i < 90; i++)
                r.put("CAS", 0, 20), r.put("RAS", 0, 200), r.set("CAS", 1), r.put("RAS", 1, 150);
            r.milli(1);
        }
        CHECK(r.read(200, 7) == '1');
        r.quiet();
        r.open_row(1), r.put("CAS", 0, 120), r.set("CAS", 1), r.put("RAS", 1, 20), r.put("RAS", 0, 200);
        CHECK(r.count("ras-precharge"));
    }
    Rig early("4164", {"RAS", "CAS", "W"});
    early.put("RAS", 0, 30), early.put("CAS", 0, 200);
    CHECK(early.count("wake-up"));
    // An access time that the rest of the circuit does not wait for.
    DramRig slow("4164", 8, {{"access_ns", "150"}});
    slow.open_row(0), slow.put("CAS", 0, 60);
    CHECK(slow.at("Q") == 'x');
    slow.wait(80);
    CHECK(slow.at("Q") != 'x');
}

// ---- serial EEPROMs

struct WireRig : Rig {
    bool wide;
    double half;
    WireRig(const char *module, bool wide, double half, Corner corner = Corner::Max)
        : Rig(module, {}, {}, corner), wide(wide), half(half) {
        hand->drive(pin("SDA"), Level::High, 0, Strength::Weak);
        put("SCL", 1, 5000);
    }
    void sda(bool v) { hand->drive(pin("SDA"), v ? Level::High : Level::Low, 0, v ? Strength::Weak : Strength::Strong); }
    void begin() {
        sda(1), wait(half), put("SCL", 1, half), sda(0), wait(half), put("SCL", 0, half / 4);
    }
    void stop() { sda(0), wait(half), put("SCL", 1, half), sda(1), wait(2 * half); }
    bool clock(bool v) {
        sda(v), wait(half), set("SCL", 1), wait(half);
        const bool got = at("SDA") == '1';
        put("SCL", 0, half / 4);
        return got;
    }
    bool say(unsigned v) { // whether it is acknowledged
        for (int i = 7; i >= 0; i--)
            clock(v >> i & 1);
        return !clock(1);
    }
    unsigned hear(bool more) {
        unsigned v = 0;
        for (int i = 0; i < 8; i++)
            v = v << 1 | clock(1);
        clock(!more);
        return v;
    }
    bool at_address(unsigned device, unsigned a) {
        begin();
        if (!say(0xa0 | device << 1 | (wide ? 0 : (a >> 8) << 1)))
            return false;
        return (!wide || say(a >> 8)) && say(a & 0xff);
    }
    unsigned read(unsigned device, unsigned a) {
        CHECK(at_address(device, a));
        begin();
        CHECK(say(0xa1 | device << 1 | (wide ? 0 : (a >> 8) << 1)));
        const unsigned v = hear(false);
        stop();
        return v;
    }
};

void serial_memories() {
    for (Corner c : {Corner::Min, Corner::Typ, Corner::Max}) {
        for (const bool wide : {false, true}) {
            WireRig r(wide ? "m24256" : "24c04", wide, wide ? 600 : 1300, c);
            const unsigned last = wide ? 0x7fff : 0x1ff, page = wide ? 64 : 16;
            CHECK(r.read(0, 5) == 0xff);
            CHECK(r.at_address(0, last) && r.say(0x5a));
            r.stop();
            CHECK(!r.at_address(0, 0)); // busy
            r.stop();
            r.milli(5.1);
            CHECK(r.read(0, last) == 0x5a && r.read(0, last - 256) == 0xff);
            // A page turns over at its end, and reading goes on to the next page.
            CHECK(r.at_address(0, 2 * page - 2));
            for (unsigned i = 0; i < 4; i++)
                CHECK(r.say(0x10 + i));
            r.stop(), r.milli(5.1);
            CHECK(r.read(0, 2 * page - 2) == 0x10 && r.read(0, 2 * page - 1) == 0x11);
            CHECK(r.read(0, page) == 0x12 && r.read(0, page + 1) == 0x13 && r.read(0, 2 * page) == 0xff);
            CHECK(r.at_address(0, last));
            r.begin(), CHECK(r.say(wide ? 0xa1 : 0xa3));
            CHECK(r.hear(true) == 0x5a && r.hear(true) == 0xff); // and from the end to the beginning
            r.hear(false), r.stop();
            // Addressing by the pins.
            r.set(wide ? "E2" : "A2", 1);
            CHECK(!r.at_address(0, 0));
            r.stop();
            CHECK(r.read(4, last) == 0x5a);
            r.quiet();
            r.set(wide ? "WC" : "WP", 1);
            CHECK(r.at_address(4, last));
            CHECK(r.say(0) == !wide);
            r.stop(), r.milli(5.1);
            CHECK(r.read(4, last) == 0x5a && r.count("protected"));
        }
    }
    for (Corner c : {Corner::Min, Corner::Typ, Corner::Max}) {
        for (const bool wide : {true, false}) {
            Rig r("93c46", {}, {}, c);
            r.set("ORG", wide);
            auto clock = [&](bool v) {
                r.put("DI", v, 260), r.put("SK", 1, 260);
                const bool got = r.at("DO") == '1';
                r.set("SK", 0);
                return got;
            };
            const int lines = wide ? 6 : 7, width = wide ? 16 : 8;
            auto command = [&](unsigned code, unsigned a) {
                r.put("CS", 1);
                for (int i = lines + 2; i >= 0; i--)
                    clock((4 | code) << lines >> i & 1 || a >> i & 1);
            };
            auto end = [&] { r.wait(100), r.put("CS", 0, 300); };
            auto read = [&](unsigned a) {
                command(2, a);
                CHECK(r.at("DO") == '0');
                unsigned v = 0;
                for (int i = 0; i < width; i++)
                    v = v << 1 | clock(0);
                end();
                return v;
            };
            auto data = [&](unsigned v) {
                for (int i = width - 1; i >= 0; i--)
                    clock(v >> i & 1);
                end();
            };
            auto ready = [&] {
                r.put("CS", 1, 300);
                const bool busy = r.at("DO") == '0';
                r.milli(10.1);
                const bool done = r.at("DO") == '1';
                end();
                CHECK(r.at("DO") == 'z');
                return busy && done;
            };
            const unsigned top = (1u << lines) - 1, ones = (1u << width) - 1, pattern = 0xa53c & ones;
            command(1, 3), data(pattern); // still locked
            CHECK(r.count("not-enabled") == 1 && read(3) == ones);
            command(0, 3u << (lines - 2)), end();
            command(1, 3), data(pattern);
            CHECK(ready() && read(3) == pattern && read(top) == ones);
            command(1, top), data(1);
            CHECK(ready() && read(top) == 1);
            command(3, 3), end();
            CHECK(ready() && read(3) == ones);
            command(0, 1u << (lines - 2)), data(pattern);
            CHECK(ready() && read(0) == pattern && read(top) == pattern);
            command(0, 2u << (lines - 2)), end();
            CHECK(ready() && read(0) == ones && read(top) == ones);
            command(0, 0), end();
            command(1, 3), data(0);
            CHECK(r.count("not-enabled") == 1 && read(3) == ones);
            r.quiet({"not-enabled"});
        }
    }
}

// ---- DAC1600

void pulse_width() {
    for (Corner c : {Corner::Min, Corner::Typ, Corner::Max}) {
        Rig r("dac1600", {"CS", "FA1", "FA2", "FA3"}, {}, c);
        bool level = false;
        auto tick = [&](int n) {
            for (int i = 0; i < 2 * n; i++)
                r.put("CC", level = !level, 500);
        };
        auto load = [&](int at, unsigned v) {
            r.bits("FA1", 3, at), r.bits("IO1", 10, v), r.put("CS", 0, 600), r.put("IS", 1, 100), r.put("IS", 0, 100);
            r.open("IO1", 10), r.put("CS", 1, 4000);
        };
        auto read = [&](int at) {
            r.bits("FA1", 3, 4 + at), r.put("CS", 0, 600);
            const unsigned v = r.see("IO1", 10);
            r.put("CS", 1, 4000);
            return v;
        };
        // How many of 1024 clocks an output is high.
        auto high = [&](const char *pin) {
            int n = 0;
            for (int i = 0; i < 1024; i++)
                tick(1), n += r.at(pin) == '1';
            return n;
        };
        load(1, 511), load(2, 63), load(3, 5);
        CHECK(read(1) == 511 && read(2) == 63 && (read(3) & 7) == 5);
        CHECK(high("SP") == 960); // the examples of the datasheet
        load(2, 1016);
        CHECK(high("SP") == 7);
        CHECK(r.at("LD1") == '1' && r.at("LD2") == '0' && r.at("LD3") == '1');
        r.set("SW1", 1), r.set("SW2", 0), r.set("SW3", 1), r.put("SW6", 1);
        CHECK(read(3) == (1u << 8 | 1u << 6 | 1u << 3 | 5));
        load(0, 1 << 1);
        CHECK(r.at("MB1") == '0' && r.at("MB2") == '0');
        r.put("CM1", 1, 1e5), r.put("CM1", 0);
        CHECK(r.at("MB1") == '1' && r.at("MB2") == '1' && (read(0) & 0x1e) == 0x10);
        r.put("CM3", 1, 1e5), r.put("CM3", 0);
        CHECK(r.at("MB1") == '1' && r.at("MB2") == '0');
        // By hand: 16 steps a second at first.
        r.set("SW3", 0), r.set("MI", 1), r.put("DN1", 1);
        CHECK(r.at("MO") == '1');
        tick(200'000);
        r.put("DN1", 0);
        CHECK(read(1) == 514);
        r.put("UP1", 1), tick(70'000), r.put("UP1", 0);
        CHECK(read(1) == 513);
        load(1, 3);
        CHECK(read(1) == 513 && r.count("manual"));
        r.quiet({"manual"});
    }
}

} // namespace

// The ACIA's DCD: a rise is noted in the status and interrupts until the status and then the data are read, even
// when DCD has gone low again; while DCD is high the status shows no received character.
struct AciaRig : Rig {
    AciaRig() : Rig("68b50", {"CS0", "CS1"}) {}
    unsigned cycle(bool rs, bool read, unsigned v = 0) {
        put("RS", rs, 0), put("RW", read, 0);
        if (!read)
            bits("D0", 8, v);
        put("E", 1, 500);
        const unsigned got = see("D0", 8);
        put("E", 0, 500);
        open("D0", 8);
        return got;
    }
};

void acia() {
    AciaRig r;
    r.cycle(false, false, 0x03); // master reset
    r.cycle(false, false, 0x95); // receive interrupt, 8 bits, 1 stop, clock / 16
    CHECK(!(r.cycle(false, true) & 0x04) && r.at("IRQ") == 'z');
    r.put("DCD", 1, 2000);
    CHECK((r.cycle(false, true) & 0x84) == 0x84 && r.at("IRQ") == '0');
    r.put("DCD", 0, 2000);
    CHECK(r.at("IRQ") == '0');
    CHECK((r.cycle(false, true) & 0x84) == 0x84);
    r.cycle(true, true);
    r.wait(2000);
    CHECK(!(r.cycle(false, true) & 0x84) && r.at("IRQ") == 'z');
    // A data read without the status read first leaves the note.
    r.put("DCD", 1, 2000), r.put("DCD", 0, 2000);
    r.cycle(true, true);
    CHECK((r.cycle(false, true) & 0x04) && r.at("IRQ") == '0');
}

// The 74LS145 pulls down the output that its BCD input names; 10 to 15 choose none.
void bcd_decoder() {
    Rig r("74ls145", {});
    for (int n = 0; n < 16; n++) {
        r.put("A", n & 1), r.put("B", n >> 1 & 1), r.put("C", n >> 2 & 1), r.put("D", n >> 3 & 1);
        for (int k = 0; k < 10; k++)
            CHECK((r.at(std::to_string(k).c_str()) == '0') == (k == n));
    }
    r.quiet();
}

// ---- programmable logic

// A GAL16V8 fuse map built here, written as a JEDEC file: every product term false until rows are given, the
// outputs active low, AC1 clear and the product terms enabled.
struct GalFuses {
    std::string f = std::string(2194, '1');
    GalFuses() {
        for (int i = 0; i < 2048; i++)
            f[i] = '0';
        for (int i = 0; i < 8; i++)
            f[2048 + i] = f[2120 + i] = '0';
    }
    void row(int r, std::initializer_list<int> columns) { // the AND of these columns; none is always true
        for (int c = 0; c < 32; c++)
            f[r * 32 + c] = '1';
        for (int c : columns)
            f[r * 32 + c] = '0';
    }
    void bit(int at, bool v) { f[at] = v ? '1' : '0'; }
    std::string write(const char *name) const {
        const std::string path = std::string(name) + ".jed";
        std::FILE *out = std::fopen(path.c_str(), "w");
        std::fprintf(out, "test fuses\n*QF2194*F0*\n");
        for (int at = 0; at < 2194; at += 32)
            std::fprintf(out, "L%04d %s*\n", at, f.substr(at, 32).c_str());
        std::fclose(out);
        return path;
    }
};

void gals() {
    { // registered: a flip-flop that toggles, an AND gate, and an output that I4 turns on
        GalFuses g;
        g.bit(2192, false), g.bit(2193, true);                         // SYN 0, AC0 1
        g.row(0, {3});                                                  // IO1 (pin 19): D = not IO1
        g.bit(2048, true);                                              // active high
        g.bit(2120 + 7, true), g.row(56, {}), g.row(57, {0, 4});        // IO8 (pin 12): I2 and I3, always on
        g.bit(2048 + 7, true);
        g.bit(2120 + 6, true), g.row(48, {8}), g.row(49, {0});          // IO7 (pin 13): not I2, on while I4
        const std::string file = g.write("gal-registered");
        Rig r("gal16v8", {}, {{"image", file}});
        CHECK(r.at("IO1") == '1'); // the flip-flops start with their outputs high
        r.put("I1/CLK", 1), r.put("I1/CLK", 0);
        CHECK(r.at("IO1") == '0');
        r.put("I1/CLK", 1), r.put("I1/CLK", 0);
        CHECK(r.at("IO1") == '1');
        r.put("I10/OE", 1);
        CHECK(r.at("IO1") == 'z');
        r.put("I1/CLK", 1), r.put("I1/CLK", 0); // the flip-flop goes on while its output is off
        r.put("I10/OE", 0);
        CHECK(r.at("IO1") == '0');
        CHECK(r.at("IO8") == '0');
        r.put("I2", 1), r.put("I3", 1);
        CHECK(r.at("IO8") == '1');
        CHECK(r.at("IO7") == 'z');
        r.put("I4", 1);
        CHECK(r.at("IO7") == '0');
        r.put("I2", 0);
        CHECK(r.at("IO7") == '1');
        r.quiet();
        std::remove(file.c_str());
    }
    { // simple: an OR of pins 1 and 9, an input on IO2 and its inverse on IO3
        GalFuses g;
        g.bit(2192, true), g.bit(2193, false);              // SYN 1, AC0 0
        g.row(0, {2}), g.row(1, {28}), g.bit(2048, true);   // IO1 = I1 or I9
        g.bit(2120 + 1, true);                              // IO2 is an input
        g.row(16, {10});                                    // IO3 = not IO2: active low
        const std::string file = g.write("gal-simple");
        Rig r("gal16v8", {}, {{"image", file}});
        CHECK(r.at("IO1") == '0');
        r.put("I9", 1);
        CHECK(r.at("IO1") == '1');
        r.put("I9", 0), r.put("I1/CLK", 1);
        CHECK(r.at("IO1") == '1');
        r.set("IO2", 1), r.wait(200);
        CHECK(r.at("IO3") == '0');
        r.set("IO2", 0), r.wait(200);
        CHECK(r.at("IO3") == '1');
        r.quiet();
        std::remove(file.c_str());
    }
}

// ---- DS1302

struct Rtc1302Rig : Rig {
    Rtc1302Rig() : Rig("ds1302", {}, {{"time", "2026-12-31 23:59:58"}}) {}
    // A read lets go of I/O after the last rising edge, before the chip answers at the falling one.
    void send(unsigned v, bool reading = false) {
        for (int i = 0; i < 8; i++) {
            bits("I/O", 1, v >> i & 1), wait(100), put("SCLK", 1, 300);
            if (reading && i == 7)
                open("I/O", 1), wait(50);
            put("SCLK", 0, 300);
        }
    }
    unsigned transfer(unsigned command, int value = -1) {
        put("SCLK", 0, 100), put("CE", 1, 1100);
        send(command, value < 0);
        unsigned v = 0;
        if (value >= 0) {
            send(static_cast<unsigned>(value));
        } else {
            for (int i = 0; i < 8; i++) { // each bit comes out at a falling edge
                v |= see("I/O", 1) << i;
                put("SCLK", 1, 300), put("SCLK", 0, 300);
            }
        }
        put("CE", 0, 500), open("I/O", 1);
        return v;
    }
};

// The time from the parameter, two seconds later; the RAM, and the write protection.
void rtc_1302() {
    Rtc1302Rig r;
    r.transfer(0x8e, 0x00); // write protection off
    CHECK(r.transfer(0x8d) == 0x26); // the year
    CHECK(r.transfer(0x85) == 0x23); // the hour
    r.transfer(0xc0, 0x5a);          // RAM byte 0
    CHECK(r.transfer(0xc1) == 0x5a);
    r.transfer(0x8e, 0x80);
    r.transfer(0xc0, 0x11);          // ignored now
    CHECK(r.transfer(0xc1) == 0x5a);
    r.milli(2500);
    CHECK(r.transfer(0x81) == 0x00); // 00:00:00 of the new year
    CHECK(r.transfer(0x8d) == 0x27);
    r.quiet();
}

// ---- WD37C65 with a floppy drive

struct FloppyRig : Rig {
    FloppyRig(const std::string &image)
        : Rig("wd37c65", {"RD", "WR", "CS", "DACK", "LDOR", "LDCR"}, theseus::Json::object(), Corner::Typ, 12,
              [&](theseus::Json &c) {
                  c["components"]["FD"] = {{"module", "floppy-drive"}, {"params", {{"image", image}}}};
                  const std::pair<const char *, const char *> joins[] = {
                      {"RDD", "RDATA"}, {"IDX", "INDEX"},  {"TR00", "TRK00"}, {"WP", "WPT"},
                      {"DS1", "DRVSA"}, {"MO1", "MOTEA"},  {"STEP", "STEP"},  {"DIRC", "DIR"},
                      {"WE", "WGATE"},  {"WD", "WDATA"},   {"HS", "SIDE1"}};
                  int n = 0;
                  for (const auto &[ours, its] : joins) {
                      c["nets"]["N_" + std::string(ours)].push_back("FD." + std::string(its));
                      if (n < 4) { // the pull-ups of the drive's outputs
                          const std::string r = "R" + std::to_string(++n);
                          c["components"][r] = {{"module", "resistor"}, {"params", {{"ohms", "1k"}}}};
                          c["nets"]["VCC"].push_back(r + ".1");
                          c["nets"]["N_" + std::string(ours)].push_back(r + ".2");
                      }
                  }
              },
              {"RDD", "IDX", "TR00", "WP"}) {
        open("DB0", 8);
    }
    void strobe(const char *select, const char *line, bool a0, unsigned v) {
        set("A0", a0), bits("DB0", 8, v), set(select, 0), wait(20);
        put(line, 0, 150), put(line, 1, 20), set(select, 1), open("DB0", 8), wait(100);
    }
    void write(unsigned v) { strobe("CS", "WR", true, v); }
    unsigned read(bool a0) {
        set("A0", a0), set("CS", 0), wait(20), put("RD", 0, 150);
        const unsigned v = see("DB0", 8);
        put("RD", 1, 20), set("CS", 1), wait(100);
        return v;
    }
    unsigned status() { return read(false); }
    void command(std::initializer_list<unsigned> bytes) {
        for (const unsigned b : bytes) {
            for (int i = 0; i < 1000 && (status() & 0xc0) != 0x80; i++)
                ;
            write(b);
        }
    }
    std::vector<unsigned> results() {
        std::vector<unsigned> r;
        for (int i = 0; i < 100000 && r.size() < 8; i++) {
            const unsigned m = status();
            if ((m & 0xd0) == 0xd0)
                r.push_back(read(true));
            else if (!r.empty() && (m & 0xd0) == 0x80)
                break;
        }
        return r;
    }
};

// Reads a sector from a disk that the drive made from an image of our own, writes another and reads it back,
// and finds it in the image.
void floppy() {
    const std::string file = "floppy.img";
    std::vector<char> image(1474560);
    for (std::size_t i = 0; i < image.size(); i++)
        image[i] = static_cast<char>(i / 512 * 7 + i);
    std::FILE *out = std::fopen(file.c_str(), "wb");
    std::fwrite(image.data(), 1, image.size(), out);
    std::fclose(out);
    {
        FloppyRig r(file);
        CHECK(r.status() == 0x80);                   // the first access starts the base mode
        r.strobe("LDOR", "WR", false, 0x1c);         // AT mode, drive A and its motor
        r.strobe("LDCR", "WR", false, 0x00);         // 500 kb/s
        for (unsigned u = 0; u < 4; u++) {           // each drive became ready after the reset
            r.command({0x08});
            CHECK(r.results() == std::vector<unsigned>({0xc0 | u, 0}));
        }
        r.command({0x03, 0xdf, 0x03});              // 3 ms steps, no DMA
        r.command({0x0f, 0x00, 2});                  // seek to cylinder 2
        r.milli(12);
        r.command({0x08});
        CHECK(r.results() == std::vector<unsigned>({0x20, 2}));
        // Sector 5 of cylinder 2, head 1: image block (2 * 2 + 1) * 18 + 4
        r.command({0x46, 0x04, 2, 1, 5, 2, 5, 0x1b, 0xff});
        std::vector<unsigned> got;
        for (int i = 0; i < 2000000 && got.size() < 512; i++)
            if (r.status() == 0xf0)
                got.push_back(r.read(true));
        const std::size_t first = std::size_t((2 * 2 + 1) * 18 + 4) * 512;
        bool same = got.size() == 512;
        for (std::size_t i = 0; same && i < 512; i++)
            same = got[i] == static_cast<unsigned char>(image[first + i]);
        CHECK(same);
        CHECK(r.results() == std::vector<unsigned>({0x44, 0x80, 0, 3, 1, 1, 2})); // the end of the cylinder
        // Write sector 9 of the same track, then read it back.
        r.command({0x45, 0x04, 2, 1, 9, 2, 9, 0x1b, 0xff});
        int sent = 0;
        for (int i = 0; i < 2000000 && sent < 512; i++)
            if (r.status() == 0xb0)
                r.write(static_cast<unsigned>(sent++ ^ 0x5a));
        CHECK(r.results() == std::vector<unsigned>({0x44, 0x80, 0, 3, 1, 1, 2}));
        r.command({0x46, 0x04, 2, 1, 9, 2, 9, 0x1b, 0xff});
        got.clear();
        for (int i = 0; i < 2000000 && got.size() < 512; i++)
            if (r.status() == 0xf0)
                got.push_back(r.read(true));
        same = got.size() == 512;
        for (std::size_t i = 0; same && i < 512; i++)
            same = got[i] == ((i ^ 0x5a) & 0xff);
        CHECK(same);
        r.results();
        const auto disk = r.sim.module(r.sim.find_module("FD")).memories()[0].bytes;
        const std::size_t ninth = std::size_t((2 * 2 + 1) * 18 + 8) * 512;
        CHECK(disk[ninth] == 0x5a && disk[ninth + 511] == (511 ^ 0x5a) % 256);
        r.quiet();
    }
    std::remove(file.c_str());
}

int main(int argc, char **argv) {
    Library library;
    library.scan(argc > 1 ? argv[1] : "modules");
    lib = &library;
    const std::pair<const char *, void (*)()> tests[] = {{"rams", rams},   {"flashes", flashes}, {"timer", timer},
                                                         {"ports", ports}, {"ctc", ctc},         {"dart", dart},
                                                         {"clocks", clocks}, {"latches", latches},
                                                         {"drams", drams}, {"serial_memories", serial_memories},
                                                         {"pulse_width", pulse_width}, {"acia", acia}, {"gals", gals},
                                                         {"eproms", eproms}, {"bcd_decoder", bcd_decoder},
                                                         {"timer_8253", timer_8253}, {"dma", dma}, {"crt", crt},
                                                         {"rtc_1302", rtc_1302}, {"floppy", floppy}};
    for (const auto &[name, test] : tests) {
        if (argc > 2 && std::string(argv[2]) != name)
            continue;
        std::printf("%s\n", name);
        try {
            test();
        } catch (const std::exception &e) {
            failures++;
            std::printf("%s: %s\n", name, e.what());
        }
    }
    std::printf("%s\n", failures ? "FAILED" : "chips ok");
    return failures != 0;
}
