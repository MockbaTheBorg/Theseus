// Schematic symbols in KiCad's format. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <vector>

#include "circuit.h"

namespace theseus {

// Sheet positions are whole hundredths of a millimetre, y downwards. KiCad's 50 mil grid is 127.
constexpr int kGrid = 127;

struct Point {
    int x = 0, y = 0;
    friend auto operator<=>(const Point &, const Point &) = default;
    Point operator+(Point o) const { return {x + o.x, y + o.y}; }
    Point operator-(Point o) const { return {x - o.x, y - o.y}; }
};

struct Box {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool contains(Point p) const { return p.x >= left && p.x <= right && p.y >= top && p.y <= bottom; }
    void include(Point p);
    static Box around(Point p) { return {p.x, p.y, p.x, p.y}; }
    bool operator==(const Box &) const = default;
};

// Rotation in quarter turns counterclockwise, after an optional left-right mirror.
struct Placement {
    Point at;
    int rotation = 0;
    bool mirror = false;

    Point apply(Point p) const;
    int apply_angle(int degrees) const;
};

struct Graphic {
    enum Kind { Line, Rectangle, Circle, Arc, Text };
    enum Fill { None, Outline, Background };
    Kind kind;
    int unit; // 0: every unit
    std::vector<Point> points; // Circle: centre. Arc: start, middle, end. Text: position
    int radius = 0, width = 0; // width 0: the default, -1: no outline
    Fill fill = None;
    std::string text;
    int size = 0;
};

struct SymbolPin {
    int unit;      // 0: every unit
    Point at;      // where wires connect
    int angle;     // direction from there to the body: 0 right, 90 up, 180 left, 270 down
    int length;
    std::string name, number, shape; // KiCad's pin shape: line, inverted, clock...
    bool hidden = false;
    int name_size = 127; // height of the name
};

struct Symbol {
    std::vector<Graphic> graphics;
    std::vector<SymbolPin> pins;
    int units = 1;
    bool show_names = true, show_numbers = true;
    int name_offset = 51;            // 0: names are written outside, along the pin
    // Where the file places the reference and the value of a part, as KiCad does; unused when not given.
    struct Field {
        bool given = false, hidden = false;
        Point at;
        int angle = 0;   // 0: reads to the right, 90: reads up
        int justify = 0; // -1 left, 0 centre, 1 right
        int size = 127;
    } reference, value;

    Box bounds(int unit) const;
    // Units with logic come first in KiCad; a unit that holds only supply pins is the power unit.
    bool is_power_unit(int unit, const ModuleInfo &) const;
};

Symbol parse_symbol(const std::string &text); // the first symbol of a .kicad_sym file
Symbol generate_symbol(const ModuleInfo &);   // a box, for modules that bring no symbol
// A chip drawn from a primitive, such as one NAND gate: a copy of it for each unit with the pins of the module, and
// a unit with its supply pins drawn by `power`, named as the module names them. Throws when roles do not match.
Symbol compose_symbol(const Symbol &primitive, const Symbol *power, const ModuleInfo &);

// Symbols of the modules in a library, loaded when first needed.
class SymbolStore {
  public:
    explicit SymbolStore(const Library &lib) : lib_(lib) {}
    const Library &library() const { return lib_; }
    const ModuleInfo *module(const std::string &name) const; // null if unknown
    const Symbol &symbol(const std::string &module) const;   // a question mark if unknown
    // Parts that only this project has. Replaces those of the last call.
    void define(std::map<std::string, ModuleInfo> modules, std::map<std::string, Symbol> symbols);
    // Forgets the symbols read from the modules, so that edited files are read again.
    void reload() {
        const std::lock_guard hold(lock_);
        symbols_.clear();
    }

  private:
    const Library &lib_;
    std::map<std::string, ModuleInfo> own_;
    std::map<std::string, Symbol> own_symbols_;
    mutable std::map<std::string, std::unique_ptr<Symbol>> symbols_;
    mutable std::recursive_mutex lock_; // the router reads symbols from its own thread
};

} // namespace theseus
