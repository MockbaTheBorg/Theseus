// SPDX-License-Identifier: AGPL-3.0-or-later
#include "kicad.h"
#include "smooth.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <stdexcept>

#include "footprint.h"

namespace theseus {

namespace {

std::string text(const std::string &s) { // in quotes
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out + '"';
}

std::string mm(int v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.4f", v / 100.0);
    std::string t = s;
    while (t.back() == '0')
        t.pop_back();
    if (t.back() == '.')
        t.pop_back();
    return t == "-0" ? "0" : t;
}

std::string xy(Point p) { return mm(p.x) + " " + mm(p.y); }

class Writer {
  public:
    // KiCad wants a unique stamp on every item; these are the same for the same board.
    std::string stamp() {
        char s[48];
        std::snprintf(s, sizeof s, "(tstamp 7e5e0000-0000-4000-8000-%012x)", ++count_);
        return s;
    }

  private:
    unsigned count_ = 0;
};

const char *side(Layer l) { return l == Front ? "F" : "B"; }

} // namespace

void write_kicad_pcb(const Pcb &b, const SymbolStore &store, const Netlist *sheet, const std::filesystem::path &file) {
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const CopperNets nets = sheet ? intended_nets(b, store, *sheet) : CopperNets{};
    std::map<std::string, int> number{{"", 0}};
    auto net_of = [&](const std::vector<std::string> &list, std::size_t i) -> int {
        if (i >= list.size())
            return 0;
        return number.try_emplace(list[i], static_cast<int>(number.size())).first->second;
    };
    for (std::size_t i = 0; i < pads.size(); i++)
        net_of(nets.pads, i);
    for (const Zone &z : b.zones)
        number.try_emplace(z.net, static_cast<int>(number.size()));
    std::vector<std::string> names(number.size());
    for (const auto &[name, n] : number)
        names[static_cast<std::size_t>(n)] = name;
    auto net = [&](int n) { return "(net " + std::to_string(n) + " " + text(names[static_cast<std::size_t>(n)]) + ")"; };

    Writer w;
    std::string o = "(kicad_pcb (version 20221018) (generator theseus)\n"
                    "  (general (thickness 1.6))\n  (paper \"A4\")\n  (layers\n"
                    "    (0 \"F.Cu\" signal)\n    (31 \"B.Cu\" signal)\n"
                    "    (34 \"B.Paste\" user)\n    (35 \"F.Paste\" user)\n"
                    "    (36 \"B.SilkS\" user \"B.Silkscreen\")\n    (37 \"F.SilkS\" user \"F.Silkscreen\")\n"
                    "    (38 \"B.Mask\" user)\n    (39 \"F.Mask\" user)\n    (44 \"Edge.Cuts\" user)\n"
                    "    (46 \"B.CrtYd\" user \"B.Courtyard\")\n    (47 \"F.CrtYd\" user \"F.Courtyard\")\n"
                    "    (48 \"B.Fab\" user)\n    (49 \"F.Fab\" user)\n  )\n"
                    "  (setup (pad_to_mask_clearance 0.05))\n";
    for (std::size_t n = 0; n < names.size(); n++)
        o += "  (net " + std::to_string(n) + " " + text(names[n]) + ")\n";

    std::map<std::size_t, PcbText> refs, part_names; // by part
    for (const SilkText &t : silk_texts(b, store))
        if (t.kind != SilkText::Own)
            (t.kind == SilkText::Reference ? refs : part_names)[t.index] = t;
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const PcbPart &x = b.parts[i];
        const ModuleInfo *m = store.module(x.module);
        if (!m)
            continue;
        const Layer l = x.place.mirror ? Back : Front;
        const char *s = side(l);
        const std::string mirror = l == Back ? " (justify mirror)" : "";
        const Point at = x.place.at;
        const FootprintOption *option = m->footprint_option(x.footprint);
        const std::string name = option ? option->footprint : "Theseus:" + footprint_of(*m).name;
        o += "  (footprint " + text(name) + " (layer \"" + s + ".Cu\") " + w.stamp() + " (at " + xy(at) + ")\n";
        const PcbText &ref = refs[i];
        o += "    (fp_text reference " + text(x.ref) + " (at " + xy(ref.at - at) + ") (layer \"" + s + ".SilkS\") " +
             w.stamp() + "\n      (effects (font (size " + mm(ref.size) + " " + mm(ref.size) + ") (thickness " +
             mm(pen_of(ref)) + "))" + mirror + "))\n";
        o += "    (fp_text value " + text(value_of(x)) + " (at 0 0) (layer \"" + s + ".Fab\") " + w.stamp() +
             "\n      (effects (font (size 1 1) (thickness 0.15))" + mirror + "))\n";
        if (const auto it = part_names.find(i); it != part_names.end()) {
            const PcbText &name = it->second;
            o += "    (fp_text user " + text(name.text) + " (at " + xy(name.at - at) + " " + std::to_string(90 * name.rotation) +
                 ") (layer \"" + s + ".SilkS\") " + w.stamp() + "\n      (effects (font (size " + mm(name.size) + " " +
                 mm(name.size) + ") (thickness " + mm(pen_of(name)) + "))" + mirror + "))\n";
        }
        if (is_bare(footprint_of(*m, x.footprint)))
            o += "    (attr exclude_from_pos_files exclude_from_bom)\n";
        for (const auto &[a, c] : silk_of(x, store))
            o += "    (fp_line (start " + xy(a - at) + ") (end " + xy(c - at) + ") (stroke (width 0.15) (type solid)) (layer \"" +
                 s + ".SilkS\") " + w.stamp() + ")\n";
        for (std::size_t k = 0; k < pads.size(); k++) {
            const PlacedPad &p = pads[k];
            if (p.part != static_cast<int>(i))
                continue;
            const char *shape = p.pad->shape == Pad::Round ? "circle" : p.pad->shape == Pad::Rect ? "rect" : "oval";
            o += "    (pad " + text(p.pad->number) + (p.pad->drill ? " thru_hole " : " smd ") + shape + " (at " +
                 xy(p.at - at) + ") (size " + mm(p.width) + " " + mm(p.height) + ")";
            if (p.pad->drill)
                o += " (drill " + mm(p.pad->drill) + ") (layers " + (b.single() ? "\"B.Cu\" \"B.Mask\")" : "\"*.Cu\" \"*.Mask\")");
            else
                o += std::string(" (layers \"") + s + ".Cu\" " + (p.pad->bare ? "" : std::string("\"") + s + ".Paste\" ") + "\"" + s + ".Mask\")";
            if (const int n = net_of(nets.pads, k))
                o += " " + net(n);
            o += " " + w.stamp() + ")\n";
        }
        o += "  )\n";
    }
    for (std::size_t i = 0; i < b.holes.size(); i++) { // as KiCad's own mounting holes, H1 and on
        const Hole &h = b.holes[i];
        std::string name = "MountingHole:MountingHole_" + mm(h.drill) + "mm";
        for (const Screw &s : kScrews)
            if (s.drill == h.drill)
                name += std::string("_") + s.name;
        o += "  (footprint " + text(name) + " (layer \"F.Cu\") " + w.stamp() + " (at " + xy(h.at) + ")\n";
        o += "    (fp_text reference " + text("H" + std::to_string(i + 1)) + " (at 0 " + mm(-h.clear / 2 - 100) +
             ") (layer \"F.Fab\") " + w.stamp() + "\n      (effects (font (size 1 1) (thickness 0.15))))\n";
        o += "    (fp_text value \"MountingHole\" (at 0 " + mm(h.clear / 2 + 100) + ") (layer \"F.Fab\") " + w.stamp() +
             "\n      (effects (font (size 1 1) (thickness 0.15))))\n";
        o += "    (attr exclude_from_pos_files exclude_from_bom)\n";
        for (const char *s : {"F.CrtYd", "B.CrtYd"})
            o += "    (fp_circle (center 0 0) (end " + mm(h.clear / 2) + " 0) (stroke (width 0.05) (type solid)) (fill none) (layer \"" +
                 s + "\") " + w.stamp() + ")\n";
        o += "    (pad \"\" np_thru_hole circle (at 0 0) (size " + mm(h.drill) + " " + mm(h.drill) + ") (drill " + mm(h.drill) +
             ") (layers \"*.Cu\" \"*.Mask\") " + w.stamp() + ")\n  )\n";
    }
    const Smooth smooth = smoothed(b, pads, nets);
    for (const Bend &x : smooth.bends) {
        const Track &t = b.tracks[x.track];
        char middle[64];
        std::snprintf(middle, sizeof middle, "%.6f %.6f", x.middle.first / 100, x.middle.second / 100);
        o += "  (arc (start " + xy(x.from) + ") (mid " + middle + ") (end " + xy(x.to) + ") (width " + mm(t.width) + ") (layer \"" +
             side(t.layer) + ".Cu\") (net " + std::to_string(net_of(nets.tracks, x.track)) + ") " + w.stamp() + ")\n";
    }
    int priority = 30000; // of its own for each, as they may overlap
    for (const Drop &x : smooth.drops) { // as KiCad keeps its own teardrops: small planes of the net
        std::string points;
        for (const Point p : x.outline)
            points += " (xy " + xy(p) + ")";
        const auto n = number.try_emplace(x.net, 0).first->second;
        o += "  (zone (net " + std::to_string(n) + ") (net_name " + text(x.net) + ") (layer \"" + side(x.layer) + ".Cu\") " +
             w.stamp() + " (hatch edge 0.5) (priority " + std::to_string(priority++) + ")\n    (attr (teardrop (type padvia)))\n" +
             "    (connect_pads yes (clearance 0))\n    (min_thickness 0.0254) (filled_areas_thickness no)\n" +
             "    (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5) (island_removal_mode 1) (island_area_min 10))\n" +
             "    (polygon (pts" + points + "))\n    (filled_polygon (layer \"" + side(x.layer) + ".Cu\") (pts" + points + ")))\n";
    }
    for (std::size_t i = 0; i < smooth.tracks.size(); i++) {
        const Track &t = smooth.tracks[i];
        if (t.a == t.b)
            continue;
        o += "  (segment (start " + xy(t.a) + ") (end " + xy(t.b) + ") (width " + mm(t.width) + ") (layer \"" +
             side(t.layer) + ".Cu\") (net " + std::to_string(net_of(nets.tracks, i)) + ") " + w.stamp() + ")\n";
    }
    for (std::size_t i = 0; i < b.vias.size(); i++) {
        const Via &v = b.vias[i];
        o += "  (via (at " + xy(v.at) + ") (size " + mm(v.size) + ") (drill " + mm(v.drill) +
             ") (layers \"F.Cu\" \"B.Cu\") (net " + std::to_string(net_of(nets.vias, i)) + ") " + w.stamp() + ")\n";
    }
    if (b.single())
        for (const Track &t : b.tracks)
            if (t.layer == Front)
                for (const auto &[a, c] : jumper_dashes(b, t))
                    o += "  (gr_line (start " + xy(a) + ") (end " + xy(c) + ") (stroke (width 0.15) (type solid)) (layer \"F.SilkS\") " +
                         w.stamp() + ")\n";
    const Box &e = b.outline;
    o += "  (gr_rect (start " + xy({e.left, e.top}) + ") (end " + xy({e.right, e.bottom}) +
         ") (stroke (width 0.1) (type default)) (fill none) (layer \"Edge.Cuts\") " + w.stamp() + ")\n";
    for (const PcbText &t : b.texts)
        o += "  (gr_text " + text(t.text) + " (at " + xy(t.at) + " " + std::to_string(90 * (t.rotation & 3)) +
             ") (layer \"" + side(t.layer) + ".SilkS\") " + w.stamp() + "\n    (effects (font (size " + mm(t.size) + " " +
             mm(t.size) + ") (thickness " + mm(pen_of(t)) + "))" + (t.layer == Back ? " (justify mirror)" : "") + "))\n";
    const Rules &r = b.rules;
    const Box in{e.left + r.edge, e.top + r.edge, e.right - r.edge, e.bottom - r.edge};
    for (const Zone &z : b.zones)
        o += "  (zone (net " + std::to_string(number.at(z.net)) + ") (net_name " + text(z.net) + ") (layer \"" +
             side(z.layer) + ".Cu\") " + w.stamp() + " (hatch edge 0.5)\n    (connect_pads (clearance " + mm(r.clearance) +
             "))\n    (min_thickness 0.25) (filled_areas_thickness no)\n    (fill yes (thermal_gap " + mm(r.clearance) +
             ") (thermal_bridge_width " + mm(std::max(r.track, 30)) + "))\n    (polygon (pts (xy " + xy({in.left, in.top}) +
             ") (xy " + xy({in.right, in.top}) + ") (xy " + xy({in.right, in.bottom}) + ") (xy " + xy({in.left, in.bottom}) +
             "))))\n";
    o += ")\n";
    std::ofstream f(file, std::ios::binary);
    f << o;
    if (!f)
        throw std::runtime_error("cannot write '" + file.string() + "'");
}

} // namespace theseus
