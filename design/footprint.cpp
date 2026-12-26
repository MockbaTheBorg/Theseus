// SPDX-License-Identifier: AGPL-3.0-or-later
#include "footprint.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <regex>

#include "board.h"

namespace theseus {

namespace {

int mm(double v) { return static_cast<int>(std::lround(v * 100)); }

// Pads with holes: their size and drill in millimetres. Pin 1 is square where KiCad makes it so.
Pad hole(const std::string &number, double x, double y, double size, double drill, bool square = false) {
    return {number, {mm(x), mm(y)}, mm(size), mm(size), square ? Pad::Rect : Pad::Round, mm(drill)};
}

void rectangle(Footprint &f, Box b) {
    const Point a{b.left, b.top}, c{b.right, b.top}, d{b.right, b.bottom}, e{b.left, b.bottom};
    f.silk.insert(f.silk.end(), {{a, c}, {c, d}, {d, e}, {e, a}});
}

void circle(Footprint &f, Point centre, int radius) {
    constexpr int kSides = 24;
    for (int i = 0; i < kSides; i++) {
        auto at = [&](int k) {
            const double a = 2 * M_PI * k / kSides;
            return Point{centre.x + static_cast<int>(std::lround(radius * std::cos(a))),
                         centre.y + static_cast<int>(std::lround(radius * std::sin(a)))};
        };
        f.silk.push_back({at(i), at(i + 1)});
    }
}

Box around_pads(const Footprint &f, int margin) {
    Box b = Box::around(f.pads.front().at);
    for (const Pad &p : f.pads) {
        b.include({p.at.x - p.width / 2, p.at.y - p.height / 2});
        b.include({p.at.x + p.width / 2, p.at.y + p.height / 2});
    }
    return {b.left - margin, b.top - margin, b.right + margin, b.bottom + margin};
}

// Two rows, pin 1 at the top left, counted down the left row and up the right one.
void dip(Footprint &f, int pins, double width, const std::vector<std::string> &only = {}, double pitch = 2.54) {
    const int side = pins / 2;
    for (int i = 1; i <= pins; i++) {
        const std::string n = std::to_string(i);
        if (!only.empty() && std::find(only.begin(), only.end(), n) == only.end())
            continue;
        const bool left = i <= side;
        f.pads.push_back(hole(n, left ? 0 : width, (left ? i - 1 : pins - i) * pitch, 1.6, 0.8, i == 1));
    }
    const int bottom = mm((side - 1) * pitch + 1.33), w = mm(width);
    f.silk = {{{mm(1.0), mm(-1.33)}, {w / 2 - mm(1.0), mm(-1.33)}}, // with a notch at the top
              {{w / 2 + mm(1.0), mm(-1.33)}, {w - mm(1.0), mm(-1.33)}},
              {{w - mm(1.0), mm(-1.33)}, {w - mm(1.0), bottom}},
              {{w - mm(1.0), bottom}, {mm(1.0), bottom}},
              {{mm(1.0), bottom}, {mm(1.0), mm(-1.33)}}};
    for (int i = 0; i < 6; i++) { // the notch, a half circle
        auto at = [&](int k) {
            const double a = M_PI * k / 6;
            return Point{w / 2 - static_cast<int>(std::lround(mm(1.0) * std::cos(a))),
                         mm(-1.33) + static_cast<int>(std::lround(mm(1.0) * std::sin(a)))};
        };
        f.silk.push_back({at(i), at(i + 1)});
    }
    f.body = {mm(-1.1), mm(-1.6), w + mm(1.1), bottom + mm(0.3)};
}

// Pads on the surface on four sides, 1.27 mm apart, pin 1 in the middle of the top, counted anticlockwise.
void plcc(Footprint &f, int pins) {
    const int per = pins / 4, centre = (per - 1) / 2;
    const double half = (per - 1) * 1.27 / 2, row = half + 1.6;
    std::vector<std::pair<Point, bool>> places; // position, lying across
    auto pos = [&](int k) { return (k - (per - 1) / 2.0) * 1.27; };
    for (int k = centre; k >= 0; k--)
        places.push_back({{mm(pos(k)), mm(-row)}, false});
    for (int k = 0; k < per; k++)
        places.push_back({{mm(-row), mm(pos(k))}, true});
    for (int k = 0; k < per; k++)
        places.push_back({{mm(pos(k)), mm(row)}, false});
    for (int k = per - 1; k >= 0; k--)
        places.push_back({{mm(row), mm(pos(k))}, true});
    for (int k = per - 1; k > centre; k--)
        places.push_back({{mm(pos(k)), mm(-row)}, false});
    for (int i = 0; i < pins; i++) {
        const auto [at, across] = places[static_cast<std::size_t>(i)];
        f.pads.push_back({std::to_string(i + 1), at, across ? mm(2.0) : mm(0.6), across ? mm(0.6) : mm(2.0), Pad::Rect, 0});
    }
    const int b = mm(half + 0.9);
    rectangle(f, {-b, -b, b, b});
    f.silk.push_back({{-b + mm(1.0), -b}, {-b, -b + mm(1.0)}}); // the cut corner
    const int c = mm(row + 1.3);
    f.body = {-c, -c, c, c};
}

// Surface mount pads in two rows, pin 1 at the top left, as on a DIP: SOIC, SSOP and TSSOP.
void soic(Footprint &f, int pins, double body, double pitch) {
    const int side = pins / 2;
    const bool wide = body > 5;
    const double row = body + (wide ? 1.8 : 1.5), length = wide ? 2.0 : 1.5, width = pitch >= 1.27 ? 0.6 : pitch * 0.65;
    for (int i = 1; i <= pins; i++) {
        const bool left = i <= side;
        f.pads.push_back({std::to_string(i), {left ? 0 : mm(row), mm((left ? i - 1 : pins - i) * pitch)}, mm(length),
                          mm(width), Pad::Rect, 0});
    }
    const int top = mm(-0.8), bottom = mm((side - 1) * pitch + 0.8), l = mm((row - body) / 2), r = mm(row - (row - body) / 2);
    f.silk = {{{l, top}, {r, top}}, {{l, bottom}, {r, bottom}}}; // the sides are under the pads
    f.silk.push_back({{mm(-length / 2), top}, {l, top}}); // pin 1: the top line reaches beyond it
    f.body = {mm(-length / 2 - 0.25), top - mm(0.25), mm(row + length / 2 + 0.25), bottom + mm(0.25)};
}

// Pads on four sides of a square body, centred on the origin; pin 1 at the top of the left side, counted
// anticlockwise: down the left, along the bottom, up the right, back along the top.
void qfp(Footprint &f, int pins, double body, double pitch) {
    const int per = pins / 4;
    const double row = body / 2 + 0.75, length = 1.5, width = pitch * 0.68;
    auto pos = [&](int k) { return (k - (per - 1) / 2.0) * pitch; };
    for (int i = 0; i < pins; i++) {
        const int side = i / per, k = i % per;
        Point at;
        if (side == 0)
            at = {mm(-row), mm(pos(k))};
        else if (side == 1)
            at = {mm(pos(k)), mm(row)};
        else if (side == 2)
            at = {mm(row), mm(-pos(k))};
        else
            at = {mm(-pos(k)), mm(-row)};
        const bool across = side % 2 == 0;
        f.pads.push_back({std::to_string(i + 1), at, mm(across ? length : width), mm(across ? width : length), Pad::Rect, 0});
    }
    const int b = mm(body / 2);
    rectangle(f, {-b, -b, b, b});
    f.silk.push_back({{-b, -b + mm(1.0)}, {-b + mm(1.0), -b}}); // the cut corner at pin 1
    const int c = mm(row + length / 2 + 0.25);
    f.body = {-c, -c, c, c};
}

// Two columns 2.54 mm apart, pin 1 at the origin, odd pins on the left and even ones on the right, as KiCad counts
// pin headers. A box header has a shroud with a key in the middle of the left side.
void header2(Footprint &f, int rows, bool box) {
    for (int i = 0; i < rows * 2; i++)
        f.pads.push_back(hole(std::to_string(i + 1), (i % 2) * 2.54, (i / 2) * 2.54, 1.7, 1.0, i == 0));
    const double bottom = (rows - 1) * 2.54;
    if (box) {
        const int key = mm(bottom / 2);
        rectangle(f, f.body = {mm(-3.18), mm(-5.1), mm(5.72), mm(bottom + 5.1)});
        f.silk.push_back({{mm(-3.18), key - mm(2.25)}, {mm(-2.1), key - mm(2.25)}});
        f.silk.push_back({{mm(-2.1), key - mm(2.25)}, {mm(-2.1), key + mm(2.25)}});
        f.silk.push_back({{mm(-2.1), key + mm(2.25)}, {mm(-3.18), key + mm(2.25)}});
    } else {
        rectangle(f, f.body = {mm(-1.27), mm(-1.27), mm(3.81), mm(bottom + 1.27)});
    }
}

// Two pads of a part with ends to solder, such as a resistor of size 0805, centred on the origin.
void chip(Footprint &f, double gap, double length, double width, bool cathode) {
    f.pads = {{"1", {mm(-gap / 2), 0}, mm(length), mm(width), Pad::Rect, 0}, {"2", {mm(gap / 2), 0}, mm(length), mm(width), Pad::Rect, 0}};
    const int x = mm(gap / 2 + length / 2 + 0.2), y = mm(width / 2 + 0.25);
    f.silk = {{{-x, -y}, {x, -y}}, {{-x, y}, {x, y}}};
    if (cathode) // a bar beside pad 1
        f.silk.push_back({{-x, -y}, {-x, y}});
    f.body = {-x - mm(0.1), -y - mm(0.1), x + mm(0.1), y + mm(0.1)};
}

Footprint generated(const ModuleInfo &m) {
    static const std::regex kTestPad(R"(TestPoint_Pad_D([\d.]+)mm)");
    static const std::regex kDip(R"(DIP-(\d+)_W([\d.]+)mm)"), kPitch(R"(_P([\d.]+)mm)"), kHeader(R"(PinHeader_1x(\d+))"),
        kLength(R"(_L([\d.]+)mm_D([\d.]+)mm)"), kPlcc(R"(PLCC-(\d+))"), kRound(R"(_D([\d.]+)mm)"),
        kSoic(R"((?:SOIC|SSOP|TSSOP)-(\d+)W?_([\d.]+)x[\d.]+mm)"), kQfp(R"([LT]QFP-(\d+)_([\d.]+)x[\d.]+mm)"),
        kHeader2(R"((PinHeader|IDC-Header)_2x(\d+)_P2\.54mm)"), kChip(R"((?:^|:)(R|C|L|LED|D|Fuse)_(0603|0805|1206)_)");
    const std::string &name = m.footprint;
    Footprint f;
    f.name = name.substr(name.find(':') + 1);
    std::smatch found;
    std::vector<std::string> numbers;
    for (const PinInfo &p : m.pins)
        numbers.push_back(p.number);
    const Package &package = package_of(m);
    if (is_supply_symbol(m.name)) {
        f.name = "supply pad";
        f.pads.push_back(hole("1", 0, 0, 2.5, 1.2));
        circle(f, {0, 0}, mm(1.8));
        f.body = {mm(-1.9), mm(-1.9), mm(1.9), mm(1.9)};
        return f;
    }
    if (name.find("TestPoint_THTPad") != std::string::npos) { // a pad alone, to solder a wire to
        f.pads.push_back(hole(numbers.empty() ? "1" : numbers.front(), 0, 0, 2.5, 1.2));
        circle(f, {0, 0}, mm(1.8));
        f.body = {mm(-1.9), mm(-1.9), mm(1.9), mm(1.9)};
    } else if (std::regex_search(name, found, kTestPad)) { // copper on one side, to touch with a probe
        const double size = std::stod(found[1]);
        f.pads.push_back({numbers.empty() ? "1" : numbers.front(), {}, mm(size), mm(size), Pad::Round, 0, true});
        circle(f, {0, 0}, mm(size / 2 + 0.2));
    } else if (name.starts_with("Oscillator:Oscillator_DIP-")) {
        dip(f, name.ends_with("14") ? 14 : 8, 7.62, numbers);
    } else if (package.kind == Package::Header) { // a module on a row of pins: its board is the body
        for (const Package::Lead &l : package.leads)
            f.pads.push_back(hole(l.number, l.at.x / 100.0, l.at.y / 100.0, 1.7, 1.0, f.pads.empty()));
        f.body = package.body;
        rectangle(f, f.body);
    } else if (std::regex_search(name, found, kDip)) { // also the bridge rectifiers, DIP-4 at 5.08 mm
        std::smatch pitch;
        dip(f, std::stoi(found[1]), std::stod(found[2]), {},
            std::regex_search(name, pitch, kPitch) ? std::stod(pitch[1]) : 2.54);
    } else if (name.find("SA32-11") != std::string::npos) {
        dip(f, 10, 15.24);
    } else if (std::regex_search(name, found, kPlcc)) {
        plcc(f, std::stoi(found[1]));
    } else if (std::regex_search(name, found, kSoic)) {
        std::smatch pitch;
        soic(f, std::stoi(found[1]), std::stod(found[2]), std::regex_search(name, pitch, kPitch) ? std::stod(pitch[1]) : 1.27);
    } else if (std::regex_search(name, found, kQfp)) {
        std::smatch pitch;
        qfp(f, std::stoi(found[1]), std::stod(found[2]), std::regex_search(name, pitch, kPitch) ? std::stod(pitch[1]) : 0.8);
    } else if (std::regex_search(name, found, kHeader2)) {
        header2(f, std::stoi(found[2]), found[1] == "IDC-Header");
    } else if (std::regex_search(name, found, kChip)) {
        const std::string size = found[2];
        const bool polar = found[1] == "LED" || found[1] == "D";
        if (size == "0603")
            chip(f, 1.65, 0.8, 0.95, polar);
        else if (size == "0805")
            chip(f, 1.825, 1.025, 1.4, polar);
        else
            chip(f, 2.925, 1.125, 1.75, polar);
    } else if (name.find("D_SOD-123") != std::string::npos) {
        chip(f, 3.3, 0.9, 1.2, true);
    } else if (name.find("D_SMA") != std::string::npos) {
        chip(f, 4.0, 2.5, 1.7, true);
    } else if (name.find("SOT-23") != std::string::npos && name.find("SOT-23-") == std::string::npos) {
        f.pads = {{"1", {mm(-1.1375), mm(-0.95)}, mm(1.325), mm(0.6), Pad::Rect, 0},
                  {"2", {mm(-1.1375), mm(0.95)}, mm(1.325), mm(0.6), Pad::Rect, 0},
                  {"3", {mm(1.1375), 0}, mm(1.325), mm(0.6), Pad::Rect, 0}};
        f.silk = {{{mm(-0.7), mm(-1.52)}, {mm(0.7), mm(-1.52)}}, {{mm(-0.7), mm(1.52)}, {mm(0.7), mm(1.52)}},
                  {{mm(0.7), mm(-1.52)}, {mm(0.7), mm(-0.6)}}, {{mm(0.7), mm(0.6)}, {mm(0.7), mm(1.52)}}};
    } else if (name.find("SOT-223") != std::string::npos) {
        f.pads = {{"1", {mm(-3.15), mm(-2.3)}, mm(2.0), mm(1.5), Pad::Rect, 0},
                  {"2", {mm(-3.15), 0}, mm(2.0), mm(1.5), Pad::Rect, 0},
                  {"3", {mm(-3.15), mm(2.3)}, mm(2.0), mm(1.5), Pad::Rect, 0},
                  {"2", {mm(3.15), 0}, mm(2.0), mm(3.8), Pad::Rect, 0}}; // the tab
        rectangle(f, {mm(-1.85), mm(-3.35), mm(1.85), mm(3.35)});
    } else if (std::regex_search(name, found, kHeader)) {
        const int n = std::stoi(found[1]);
        for (int i = 0; i < n; i++)
            f.pads.push_back(hole(std::to_string(i + 1), 0, i * 2.54, 1.7, 1.0, i == 0));
        rectangle(f, f.body = {mm(-1.27), mm(-1.27), mm(1.27), mm((n - 1) * 2.54 + 1.27)});
    } else if (name.find("TO-92") != std::string::npos) {
        for (int i = 0; i < 3; i++)
            f.pads.push_back({std::to_string(i + 1), {mm(i * 1.27), 0}, mm(1.05), mm(1.5), i ? Pad::Oval : Pad::Rect, mm(0.75)});
        f.silk = {{{mm(-0.5), mm(1.85)}, {mm(3.04), mm(1.85)}}};
        for (int i = 0; i < 8; i++) { // the round back
            auto at = [&](int k) {
                const double a = M_PI + M_PI * k / 8;
                return Point{mm(1.27 + 2.48 * std::cos(a)), mm(1.85 + 2.48 * std::sin(a)) - mm(1.85)};
            };
            f.silk.push_back({at(i), at(i + 1)});
        }
        f.body = {mm(-1.4), mm(-2.7), mm(3.9), mm(2.1)};
    } else if (name.find("TO-220") != std::string::npos) {
        for (int i = 0; i < 3; i++)
            f.pads.push_back({std::to_string(i + 1), {mm(i * 2.54), 0}, mm(1.905), mm(2.0), i ? Pad::Oval : Pad::Rect, mm(1.1)});
        rectangle(f, f.body = {mm(-2.46), mm(-3.27), mm(7.54), mm(1.6)});
        f.silk.push_back({{mm(-2.46), mm(-1.76)}, {mm(7.54), mm(-1.76)}}); // the tab
    } else if (name.find("TO-18") != std::string::npos) {
        f.pads = {hole("1", 0, 0, 1.2, 0.7, true), hole("2", 1.27, -1.27, 1.2, 0.7), hole("3", 2.54, 0, 1.2, 0.7)};
        circle(f, {mm(1.27), 0}, mm(2.9));
        f.body = {mm(-1.9), mm(-3.2), mm(4.4), mm(3.2)};
    } else if (name.ends_with(":TO-3")) { // two pins, and the case as pin 3 at the screws
        f.pads = {hole("1", 0, 0, 2.5, 1.3), hole("2", 10.92, 0, 2.5, 1.3), hole("3", -9.63, 5.46, 6.0, 4.1),
                  hole("3", 20.55, 5.46, 6.0, 4.1)};
        circle(f, {mm(5.46), mm(5.46)}, mm(12.5));
        f.body = {mm(-13.5), mm(-7.5), mm(24.5), mm(18.5)};
    } else if (name.find("Potentiometer_Bourns_3386P") != std::string::npos) {
        f.pads = {hole("1", 0, 0, 1.44, 0.8, true), hole("2", 2.54, -2.54, 1.44, 0.8), hole("3", 5.08, 0, 1.44, 0.8)};
        rectangle(f, f.body = {mm(-2.21), mm(-7.24), mm(7.29), mm(2.29)});
    } else if (name.find("SW_PUSH_6mm") != std::string::npos) {
        f.pads = {hole("1", 0, 0, 2.0, 1.1), hole("1", 6.5, 0, 2.0, 1.1), hole("2", 0, 4.5, 2.0, 1.1),
                  hole("2", 6.5, 4.5, 2.0, 1.1)};
        rectangle(f, f.body = {mm(0.25), mm(-0.75), mm(6.25), mm(5.25)});
        circle(f, {mm(3.25), mm(2.25)}, mm(1.75));
        f.body = {mm(-1.1), mm(-1.1), mm(7.6), mm(5.6)};
    } else if (name.find("RotaryEncoder_Alps_EC11E") != std::string::npos) { // the lugs of its case are not connected
        f.pads = {hole("A", 0, 0, 2.0, 1.0, true), hole("B", 0, 5, 2.0, 1.0), hole("C", 0, 2.5, 2.0, 1.0),
                  hole("MP", 7.5, -3.1, 2.8, 2.0), hole("MP", 7.5, 8.1, 2.8, 2.0)};
        if (name.find("-Switch") != std::string::npos) {
            f.pads.push_back(hole("S1", 14.5, 5, 2.0, 1.0));
            f.pads.push_back(hole("S2", 14.5, 0, 2.0, 1.0));
        }
        rectangle(f, f.body = {mm(1.5), mm(-3.4), mm(13.5), mm(8.4)});
        circle(f, {mm(7.5), mm(2.5)}, mm(3));
    } else if (name.starts_with("Connector_Dsub:DSUB-9_") && name.find("Horizontal") != std::string::npos) {
        // Lying at the edge of the board: pins 1 to 5 in the back row, 6 to 9 in front, and the shell held by two
        // posts in holes 25 mm apart, as pad 0.
        for (int i = 0; i < 5; i++)
            f.pads.push_back(hole(std::to_string(i + 1), -2.77 * i, 0, 1.6, 1.0, i == 0));
        for (int i = 0; i < 4; i++)
            f.pads.push_back(hole(std::to_string(i + 6), -1.385 - 2.77 * i, 2.84, 1.6, 1.0));
        for (const double x : {-5.54 - 12.5, -5.54 + 12.5})
            f.pads.push_back(hole("0", x, 1.42, 4.0, 3.2));
        rectangle(f, f.body = {mm(-5.54 - 15.4), mm(-1.5), mm(-5.54 + 15.4), mm(1.42 + 7.48 + 3)});
    } else if (name.starts_with("Connector_BarrelJack:BarrelJack_Horizontal")) {
        // The flat pins go into holes wide enough for them; the body reaches past the edge of the board.
        f.pads = {hole("1", 0, 0, 4.0, 3.0, true), hole("2", -6, 0, 4.0, 3.0), hole("3", -3, 4.7, 4.0, 3.0)};
        rectangle(f, f.body = {mm(-14.2), mm(-4.5), mm(0.8), mm(4.5)});
    } else if (name.starts_with("Crystal:Crystal_HC49")) {
        f.pads = {hole("1", 0, 0, 1.5, 0.8), hole("2", 4.88, 0, 1.5, 0.8)};
        rectangle(f, f.body = {mm(-3.09), mm(-2.33), mm(7.97), mm(2.33)});
    } else if (m.pins.size() == 2 && std::regex_search(name, found, kPitch)) { // leads at both ends, or radial
        const double pitch = std::stod(found[1]);
        const bool diode = name.starts_with("Diode"), big = name.find("DO-41") != std::string::npos;
        f.pads = {hole("1", 0, 0, big ? 2.2 : 1.6, big ? 1.1 : 0.8, diode || name.find("CP_") != std::string::npos),
                  hole("2", pitch, 0, big ? 2.2 : 1.6, big ? 1.1 : 0.8)};
        std::smatch size;
        if (std::regex_search(name, size, kLength)) { // a body lying between the pads
            const double l = std::stod(size[1]), d = std::stod(size[2]);
            rectangle(f, f.body = {mm((pitch - l) / 2), mm(-d / 2), mm((pitch + l) / 2), mm(d / 2)});
            if (diode)
                f.silk.push_back({{mm((pitch - l) / 2 + l * 0.15), mm(-d / 2)}, {mm((pitch - l) / 2 + l * 0.15), mm(d / 2)}});
        } else if (name.find("_W") != std::string::npos && std::regex_search(name, size, kRound)) { // a disc
            const double d = std::stod(size[1]);
            rectangle(f, f.body = {mm((pitch - d) / 2), mm(-1.25), mm((pitch + d) / 2), mm(1.25)});
        } else if (std::regex_search(name, size, kRound)) { // standing, round
            const double d = std::stod(size[1]);
            circle(f, {mm(pitch / 2), 0}, mm(d / 2 + 0.12));
            f.body = {mm(pitch / 2 - d / 2 - 0.3), mm(-d / 2 - 0.3), mm(pitch / 2 + d / 2 + 0.3), mm(d / 2 + 0.3)};
        }
        if (m.name == "led") // pad 1 is the cathode, square
            f.pads[0].shape = Pad::Rect;
    } else if (package.kind != Package::Beside) {
        for (const Package::Lead &l : package.leads)
            f.pads.push_back(hole(l.number, l.at.x / 100.0, l.at.y / 100.0, 1.7, 1.0, f.pads.empty()));
    } else { // a pin header that stands for the wires to it
        f.guessed = !m.footprint.empty();
        f.name = m.footprint.empty() ? "pin header for its wires" : f.name;
        for (std::size_t i = 0; i < numbers.size(); i++)
            f.pads.push_back(hole(numbers[i], 0, static_cast<double>(i) * 2.54, 1.7, 1.0, i == 0));
    }
    if (f.body.right <= f.body.left) {
        f.body = around_pads(f, mm(0.5));
        if (f.silk.empty())
            rectangle(f, f.body);
    }
    const Box pads = around_pads(f, mm(0.25)); // the body covers the pads too
    f.body = {std::min(f.body.left, pads.left), std::min(f.body.top, pads.top), std::max(f.body.right, pads.right),
              std::max(f.body.bottom, pads.bottom)};
    return f;
}

} // namespace

const Footprint &footprint_of(const ModuleInfo &m, const std::string &footprint) {
    static std::mutex lock;
    static std::map<std::pair<const ModuleInfo *, std::string>, Footprint> made;
    const std::lock_guard hold(lock);
    const FootprintOption *option = m.footprint_option(footprint);
    const std::string name = option ? option->footprint : m.footprint;
    const auto key = std::pair(&m, name);
    if (const auto it = made.find(key); it != made.end())
        return it->second;
    if (!option || (name == m.footprint && option->numbers.empty()))
        return made.emplace(key, generated(m)).first->second;
    ModuleInfo other = m; // the same pins, with the pads of this package
    other.footprint = name;
    if (option->numbers.empty())
        return made.emplace(key, generated(other)).first->second;
    other.pins.clear();
    for (std::size_t i = 0; i < m.pins.size(); i++)
        if (const std::string pad = m.pad_of(option, static_cast<int>(i)); !pad.empty()) {
            other.pins.push_back(m.pins[i]);
            other.pins.back().number = pad;
        }
    return made.emplace(key, generated(other)).first->second;
}

bool is_smd(const Footprint &f) {
    return !f.pads.empty() && std::none_of(f.pads.begin(), f.pads.end(), [](const Pad &p) { return p.drill > 0; });
}

bool is_bare(const Footprint &f) {
    return !f.pads.empty() && std::all_of(f.pads.begin(), f.pads.end(), [](const Pad &p) { return p.bare; });
}

std::string preferred_footprint(const ModuleInfo &m, bool smd) {
    for (const FootprintOption &f : m.footprints)
        if (const Footprint &made = footprint_of(m, f.footprint); is_smd(made) == smd && !is_bare(made))
            return f.footprint == m.footprint ? std::string() : f.footprint;
    return {};
}

} // namespace theseus
