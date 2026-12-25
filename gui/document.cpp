// SPDX-License-Identifier: AGPL-3.0-or-later
#include "document.h"

#include <QSettings>
#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

using namespace theseus;

Schematic Document::clipboard_;
Protoboard Document::board_clipboard_;
Document::Source Document::clipboard_source_, Document::board_clipboard_source_;

Point snap(double x, double y) {
    auto one = [](double v) { return static_cast<int>(std::lround(v / kGrid)) * kGrid; };
    return {one(x), one(y)};
}

bool vertical_boards() { return QSettings().value("board/vertical", true).toBool(); }
void set_vertical_boards(bool on) { QSettings().setValue("board/vertical", on); }

namespace {

// Applies `point` to the selected items, and takes along the ends of wires that hang on them.
Schematic change(const Schematic &from, const Selection &sel, const SymbolStore &store,
                 const std::function<Point(Point)> &point, const std::function<void(Placement &)> &place,
                 const std::function<int(int)> &turn) {
    Schematic s = from;
    std::set<Point> attached;
    for (const PlacedPin &p : placed_pins(from, store))
        if (sel.contains({ItemId::Part, p.part}))
            attached.insert(p.at);
    // A wire between two parts that stay, or the label of one, does not move.
    std::set<Point> fixed; // pins that stay, and points inside wires that stay
    for (const PlacedPin &p : placed_pins(from, store))
        if (!sel.contains({ItemId::Part, p.part})) {
            attached.erase(p.at);
            fixed.insert(p.at);
        }
    // The ends of moved wires take along what hangs on them, unless they are held where they are: then a
    // new wire keeps them connected.
    auto inside = [&](Point q) {
        for (std::size_t i = 0; i < from.wires.size(); i++) {
            const Wire &w = from.wires[i];
            if (sel.contains({ItemId::Wire, static_cast<int>(i)}) || q == w.a || q == w.b)
                continue;
            const bool between = q.x >= std::min(w.a.x, w.b.x) && q.x <= std::max(w.a.x, w.b.x) &&
                                 q.y >= std::min(w.a.y, w.b.y) && q.y <= std::max(w.a.y, w.b.y);
            if (between && static_cast<long long>(w.b.x - w.a.x) * (q.y - w.a.y) ==
                               static_cast<long long>(w.b.y - w.a.y) * (q.x - w.a.x))
                return true;
        }
        return false;
    };
    std::vector<std::pair<Point, bool>> held; // ends of moved wires that must stay connected, and their direction
    for (const ItemId &id : sel)
        if (id.kind == ItemId::Wire) {
            const Wire &w = from.wires[static_cast<std::size_t>(id.index)];
            for (Point q : {w.a, w.b}) {
                if (attached.contains(q))
                    continue;
                if (fixed.contains(q) || inside(q))
                    held.push_back({q, w.a.y == w.b.y});
                else
                    attached.insert(q);
            }
        }

    // Wires and labels that end in the middle of a moved wire follow it too.
    for (const ItemId &id : sel)
        if (id.kind == ItemId::Wire) {
            const Wire &w = from.wires[static_cast<std::size_t>(id.index)];
            for (std::size_t i = 0; i < from.wires.size(); i++)
                if (!sel.contains({ItemId::Wire, static_cast<int>(i)}))
                    for (Point q : {from.wires[i].a, from.wires[i].b})
                        if (on_wire(w, q) && !fixed.contains(q))
                            attached.insert(q);
            for (const Label &l : from.labels)
                if (on_wire(w, l.at) && !fixed.contains(l.at))
                    attached.insert(l.at);
        }
    for (const ItemId &id : sel) {
        const auto i = static_cast<std::size_t>(id.index);
        switch (id.kind) {
        case ItemId::Part:
            place(s.parts[i].place);
            break;
        case ItemId::Wire:
            s.wires[i] = {point(s.wires[i].a), point(s.wires[i].b)};
            break;
        case ItemId::Label:
            s.labels[i].at = point(s.labels[i].at);
            s.labels[i].rotation = turn(s.labels[i].rotation);
            break;
        case ItemId::Note:
            s.notes[i].at = point(s.notes[i].at);
            break;
        case ItemId::NoConnect:
            s.no_connects[i] = point(s.no_connects[i]);
            break;
        case ItemId::Plot: { // its middle follows, and it stays upright
            Plot &p = s.plots[i];
            const Point middle = point({p.at.x + p.width / 2, p.at.y + p.height / 2});
            p.at = snap(middle.x - p.width / 2, middle.y - p.height / 2);
            break;
        }
        case ItemId::Board:
        case ItemId::Via:
        case ItemId::Hole:
            break;
        }
    }
    const std::size_t wires = s.wires.size();
    for (std::size_t i = 0; i < wires; i++) {
        if (sel.contains({ItemId::Wire, static_cast<int>(i)}))
            continue;
        const Wire old = from.wires[i];
        const bool a = attached.contains(old.a), b = attached.contains(old.b);
        if (!a && !b)
            continue;
        Wire w{a ? point(old.a) : old.a, b ? point(old.b) : old.b};
        if (w.a.x != w.b.x && w.a.y != w.b.y && (old.a.x == old.b.x || old.a.y == old.b.y)) {
            // Keep the direction of the wire where it is fixed, and turn at the moving end.
            const bool horizontal = old.a.y == old.b.y;
            const Point fixed = a && !b ? w.b : w.a, moving = a && !b ? w.a : w.b;
            const Point corner = horizontal ? Point{moving.x, fixed.y} : Point{fixed.x, moving.y};
            s.wires[i] = {fixed, corner};
            s.wires.push_back({corner, moving});
        } else {
            s.wires[i] = w;
        }
    }
    for (const auto &[q, horizontal] : held) {
        const Point to = point(q);
        if (to == q)
            continue;
        if (to.x == q.x || to.y == q.y) {
            s.wires.push_back({q, to});
        } else { // leave the pin across the wire, then run along it
            const Point corner = horizontal ? Point{q.x, to.y} : Point{to.x, q.y};
            s.wires.push_back({q, corner});
            s.wires.push_back({corner, to});
        }
    }
    for (std::size_t i = 0; i < s.labels.size(); i++)
        if (!sel.contains({ItemId::Label, static_cast<int>(i)}) && attached.contains(from.labels[i].at))
            s.labels[i].at = point(from.labels[i].at);
    for (std::size_t i = 0; i < s.no_connects.size(); i++)
        if (!sel.contains({ItemId::NoConnect, static_cast<int>(i)}) && attached.contains(from.no_connects[i]))
            s.no_connects[i] = point(from.no_connects[i]);
    return s;
}

template <class T> void erase(std::vector<T> &v, const Selection &sel, ItemId::Kind kind) {
    std::vector<T> keep;
    for (std::size_t i = 0; i < v.size(); i++)
        if (!sel.contains({kind, static_cast<int>(i)}))
            keep.push_back(std::move(v[i]));
    v = std::move(keep);
}

} // namespace

Schematic moved(const Schematic &s, const Selection &sel, Point by, const SymbolStore &store) {
    if (by == Point{})
        return s;
    return change(
        s, sel, store, [by](Point p) { return p + by; }, [by](Placement &p) { p.at = p.at + by; },
        [](int r) { return r; });
}

Schematic transformed(const Schematic &s, const Selection &sel, Point c, bool mirror, const SymbolStore &store) {
    auto point = [c, mirror](Point p) {
        const Point d = p - c;
        return mirror ? Point{c.x - d.x, p.y} : Point{c.x + d.y, c.y - d.x};
    };
    auto place = [&](Placement &p) {
        p.at = point(p.at);
        if (mirror) {
            p.rotation = (4 - p.rotation) & 3;
            p.mirror = !p.mirror;
        } else {
            p.rotation = (p.rotation + 1) & 3;
        }
    };
    auto turn = [mirror](int r) { return mirror ? (r & 1 ? r : 2 - r) : (r + 1) & 3; };
    return change(s, sel, store, point, place, turn);
}

void Document::reset(Project p) {
    project_ = std::move(p);
    undo_.clear();
    redo_.clear();
    selection_.clear();
    modified_ = false;
    root_ = project_.has_sheet ? View::Sheet : View::Board;
    path_.clear();
    key_.clear();
    tabs_.clear();
    project_number_++;
    define(store, project_.insides);
    Q_EMIT view_changed();
    announce();
}

void Document::reload_symbols() {
    store.reload();
    announce();
}

void Document::announce() {
    Q_EMIT changed();
    Q_EMIT selection_changed();
    Q_EMIT state_changed();
}

void Document::set_view(View v) {
    const bool has = v == View::Sheet ? project_.has_sheet : v == View::Pcb ? project_.has_pcb : project_.has_board;
    if ((v == root_ && path_.empty()) || !has)
        return;
    root_ = v;
    path_.clear();
    key_.clear();
    selection_.clear();
    Q_EMIT view_changed();
    Q_EMIT selection_changed();
    Q_EMIT state_changed();
}

void Document::add_board() {
    if (project_.has_board)
        return;
    project_.has_board = true;
    project_.board.boards.push_back({.at = {}, .vertical = vertical_boards()});
    modified_ = true;
    Q_EMIT changed();
    set_view(View::Board);
}

void Document::add_pcb() {
    if (project_.has_pcb || !project_.has_sheet)
        return;
    project_.has_pcb = true;
    project_.pcb = pcb_from_sheet(project_.schematic, store);
    modified_ = true;
    Q_EMIT changed();
    set_view(View::Pcb);
}

// ---------------------------------------------------------------- subcircuits

namespace {

const Part *named(const std::vector<Part> &parts, const std::string &ref) {
    for (const Part &p : parts)
        if (p.ref == ref)
            return &p;
    return nullptr;
}

std::vector<std::string> split(const std::string &path) {
    std::vector<std::string> out{""};
    for (char c : path)
        if (c == '/')
            out.emplace_back();
        else
            out.back() += c;
    return out;
}

} // namespace

const Part *Document::find(const std::string &full) const {
    const auto slash = full.rfind('/');
    if (slash != std::string::npos) {
        const std::string key = key_of(full.substr(0, slash));
        return key.empty() ? nullptr : named(project_.insides.at(key).sheet.parts, full.substr(slash + 1));
    }
    auto on_board = [&]() -> const Part * {
        for (const BoardPart &p : project_.board.parts)
            if (p.ref == full)
                return &p;
        return nullptr;
    };
    const Part *sheet = named(project_.schematic.parts, full), *board = on_board();
    if (root_ == View::Pcb)
        if (const Part *p = named(project_.pcb.parts, full))
            return p;
    return root_ == View::Sheet ? (sheet ? sheet : board) : (board ? board : sheet);
}

std::string Document::key_of(const std::string &path) const {
    const Part *p = find(path);
    if (!p || !is_subcircuit(p->module) || !project_.insides.contains(inside_key(p->module)))
        return {};
    return inside_key(p->module);
}

bool Document::open(const std::string &path) {
    const std::string key = key_of(path);
    if (key.empty())
        return false;
    if (std::find(tabs_.begin(), tabs_.end(), path) == tabs_.end())
        tabs_.push_back(path);
    if (path == path_)
        return true;
    path_ = path;
    key_ = key;
    selection_.clear();
    Q_EMIT view_changed();
    Q_EMIT selection_changed();
    Q_EMIT state_changed();
    return true;
}

void Document::close(const std::string &path) {
    std::erase(tabs_, path);
    if (path == path_) { // back to where it was opened from, or to the main sheet
        const auto slash = path.rfind('/');
        const std::string up = slash == std::string::npos ? "" : path.substr(0, slash);
        if (std::find(tabs_.begin(), tabs_.end(), up) != tabs_.end() && open(up))
            return;
        path_.clear();
        key_.clear();
        selection_.clear();
        Q_EMIT selection_changed();
    }
    Q_EMIT view_changed();
    Q_EMIT state_changed();
}

void Document::settle() {
    define(store, project_.insides);
    std::erase_if(tabs_, [&](const std::string &t) { return key_of(t).empty(); });
    const std::string before = path_;
    if (!path_.empty())
        key_ = key_of(path_);
    if (key_.empty())
        path_.clear();
    if (path_ != before)
        Q_EMIT view_changed();
}

std::string Document::add_inside(Inside x) {
    std::string wish; // a key is a part of the file, so it is kept simple
    for (unsigned char c : x.base.empty() ? x.title : x.base)
        wish += std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '-';
    const std::string key = free_key(project_.insides, wish.empty() ? "part" : wish);
    place_pins(x, key);
    project_.insides[key] = std::move(x);
    define(store, project_.insides);
    return key;
}

bool Document::would_contain_itself(const std::vector<Part> &parts) const {
    return !key_.empty() && std::any_of(parts.begin(), parts.end(), [&](const Part &p) {
        return is_subcircuit(p.module) && contains(project_.insides, inside_key(p.module), key_);
    });
}

int Document::uses(const std::string &key) const {
    const std::string module = "sub:" + key;
    // Not how often it occurs in copies of something else, but how many parts there are to look at.
    std::set<std::string> refs;
    for (const Part &p : project_.schematic.parts)
        if (p.module == module)
            refs.insert(p.ref);
    for (const Part &p : project_.board.parts)
        if (p.module == module)
            refs.insert(p.ref);
    for (const Part &p : project_.pcb.parts)
        if (p.module == module)
            refs.insert(p.ref);
    std::vector<Part> all = project_.schematic.parts;
    all.insert(all.end(), project_.board.parts.begin(), project_.board.parts.end());
    all.insert(all.end(), project_.pcb.parts.begin(), project_.pcb.parts.end());
    int n = static_cast<int>(refs.size());
    for (const auto &[k, x] : used_insides(all, project_.insides))
        n += static_cast<int>(std::count_if(x.sheet.parts.begin(), x.sheet.parts.end(),
                                            [&](const Part &p) { return p.module == module; }));
    return n;
}

void Document::make_independent(const std::string &ref) {
    const Part *p = part(ref);
    if (!p || !is_subcircuit(p->module) || !project_.insides.contains(inside_key(p->module)))
        return;
    const std::string module = p->module, old = inside_key(module);
    remember();
    const std::string stem = old.substr(0, old.rfind('-')), key = free_key(project_.insides, stem);
    project_.insides[key] = copied(project_.insides.at(old), old, key);
    for (Part &q : current().parts)
        if (q.ref == ref && q.module == module)
            q.module = "sub:" + key;
    if (path_.empty()) {
        for (Part &q : project_.schematic.parts)
            if (q.ref == ref && q.module == module)
                q.module = "sub:" + key;
        for (Part &q : project_.board.parts)
            if (q.ref == ref && q.module == module)
                q.module = "sub:" + key;
        for (Part &q : project_.pcb.parts)
            if (q.ref == ref && q.module == module)
                q.module = "sub:" + key;
    }
    const Selection keep = selection_;
    settle();
    selection_ = keep;
    announce();
}

void Document::set_pins(const std::string &key, const Inside &wanted) {
    Schematic sheet = project_.schematic;
    Insides insides = project_.insides;
    const bool plugged = std::any_of(project_.board.parts.begin(), project_.board.parts.end(),
                                     [&](const Part &p) { return p.module == "sub:" + key; });
    if (plugged && wanted.footprint != insides.at(key).footprint)
        throw std::runtime_error("the package cannot change while the part is on the protoboard");
    const bool soldered = std::any_of(project_.pcb.parts.begin(), project_.pcb.parts.end(),
                                      [&](const Part &p) { return p.module == "sub:" + key; });
    if (soldered && wanted.footprint != insides.at(key).footprint)
        throw std::runtime_error("the package cannot change while the part is on the printed circuit board");
    try {
        change_pins(sheet, insides, store, key, wanted);
    } catch (...) {
        define(store, project_.insides);
        throw;
    }
    remember();
    project_.schematic = std::move(sheet);
    project_.insides = std::move(insides);
    const Selection keep = key == key_ ? Selection() : selection_; // the order of the parts inside has changed
    settle();
    selection_ = keep;
    announce();
}

// Contents of another project get keys that are free here. Returns the new modules for the old ones.
std::map<std::string, std::string> Document::bring(const Source &from) {
    std::map<std::string, std::string> modules;
    if (from.document == this && from.project == project_number_)
        return modules;
    for (const auto &[key, x] : from.insides) {
        const std::string fresh = free_key(project_.insides, key.substr(0, key.rfind('-')));
        project_.insides[fresh] = copied(x, key, fresh);
        modules["sub:" + key] = "sub:" + fresh;
    }
    for (const auto &[old, fresh] : modules)
        for (Part &p : project_.insides.at(inside_key(fresh)).sheet.parts)
            if (const auto it = modules.find(p.module); it != modules.end())
                p.module = it->second;
    define(store, project_.insides);
    return modules;
}

Document::Source Document::source(const std::vector<Part> &parts) const {
    return {used_insides(parts, project_.insides), this, project_number_};
}

Schematic Document::sheet_to_paste() {
    const auto modules = bring(clipboard_source_);
    Schematic s = clipboard_;
    for (Part &p : s.parts)
        if (const auto it = modules.find(p.module); it != modules.end())
            p.module = it->second;
    if (!modules.empty()) { // so that pasting again shares the contents
        clipboard_ = s;
        clipboard_source_ = source(s.parts);
    }
    return s;
}

Protoboard Document::board_to_paste() {
    const auto modules = bring(board_clipboard_source_);
    Protoboard b = board_clipboard_;
    for (Part &p : b.parts)
        if (const auto it = modules.find(p.module); it != modules.end())
            p.module = it->second;
    if (!modules.empty()) {
        board_clipboard_ = b;
        board_clipboard_source_ = source({b.parts.begin(), b.parts.end()});
    }
    return b;
}

// ---------------------------------------------------------------- parts

std::vector<const Part *> Document::parts() const {
    std::vector<const Part *> out;
    if (view() == View::Sheet)
        for (const Part &p : sheet().parts)
            out.push_back(&p);
    else if (view() == View::Pcb)
        for (const PcbPart &p : pcb().parts)
            out.push_back(&p);
    else
        for (const BoardPart &p : board().parts)
            out.push_back(&p);
    return out;
}

const Part *Document::part(const std::string &ref) const {
    for (const Part *p : parts())
        if (p->ref == ref)
            return p;
    return nullptr;
}

Items Document::selected_items() const {
    Items out;
    for (const ItemId &id : selection_)
        (id.kind == ItemId::Board  ? out.boards
         : id.kind == ItemId::Part ? out.parts
         : id.kind == ItemId::Wire ? out.wires
                                   : out.notes)
            .insert(id.index);
    return out;
}

void Document::saved(const std::filesystem::path &file, const std::string &name) {
    project_.file = file;
    project_.name = name;
    project_.save();
    modified_ = false;
    Q_EMIT state_changed();
}

void Document::set_speed(double limit) {
    if (limit == project_.speed)
        return;
    project_.speed = limit;
    modified_ = true;
    Q_EMIT state_changed();
}

void Document::set_builds(std::vector<Build> builds) {
    if (builds == project_.builds)
        return;
    project_.builds = std::move(builds);
    modified_ = true;
    Q_EMIT state_changed();
}

void Document::set_options(const std::string &corner, bool strict) {
    if (corner == project_.corner && strict == project_.strict)
        return;
    project_.corner = corner;
    project_.strict = strict;
    modified_ = true;
    Q_EMIT state_changed();
}

void Document::remember() {
    undo_.push_back({project_.schematic, project_.board, project_.pcb, project_.insides, path_});
    if (undo_.size() > 200)
        undo_.erase(undo_.begin());
    redo_.clear();
    modified_ = true;
}

void Document::commit(Schematic s, Selection sel) {
    remember();
    current() = std::move(s);
    if (path_.empty()) {
        follow_sheet(project_.schematic, project_.board, store);
        follow_sheet(project_.schematic, project_.pcb, store);
    }
    settle();
    selection_ = std::move(sel);
    announce();
}

void Document::commit(Protoboard b, Selection sel) {
    remember();
    project_.board = std::move(b);
    settle();
    selection_ = std::move(sel);
    announce();
}

void Document::commit(Pcb b, Selection sel) {
    remember();
    project_.pcb = std::move(b);
    settle();
    selection_ = std::move(sel);
    announce();
}

void Document::step(std::vector<Design> &from, std::vector<Design> &to) {
    if (from.empty())
        return;
    Design d = std::move(from.back());
    // Contents that no part has any more stay, because the clipboard may still mean them.
    Insides insides = d.insides;
    insides.insert(project_.insides.begin(), project_.insides.end());
    to.push_back({std::move(project_.schematic), std::move(project_.board), std::move(project_.pcb),
                  std::move(project_.insides), d.path});
    project_.schematic = std::move(d.sheet);
    project_.board = std::move(d.board);
    project_.pcb = std::move(d.pcb);
    project_.insides = std::move(insides);
    from.pop_back();
    selection_.clear();
    modified_ = true;
    settle();
    if (d.path != path_) { // show what is undone
        if (!d.path.empty())
            open(d.path);
        else
            set_view(root_);
    }
    announce();
}

void Document::undo() { step(undo_, redo_); }
void Document::redo() { step(redo_, undo_); }

void Document::select(Selection s) {
    if (s == selection_)
        return;
    selection_ = std::move(s);
    Q_EMIT selection_changed();
}

void Document::remove_selected() {
    if (selection_.empty())
        return;
    if (view() == View::Pcb) {
        Pcb b = pcb();
        erase(b.parts, selection_, ItemId::Part);
        erase(b.tracks, selection_, ItemId::Wire);
        erase(b.vias, selection_, ItemId::Via);
        erase(b.holes, selection_, ItemId::Hole);
        erase(b.texts, selection_, ItemId::Note);
        commit(std::move(b));
        return;
    }
    if (view() == View::Board) {
        Protoboard b = board();
        const Items gone = selected_items();
        // What is plugged into a board goes with it.
        Selection all = selection_;
        auto lost = [&](Point p) {
            return std::any_of(gone.boards.begin(), gone.boards.end(), [&](int i) { return b.boards[i].has_hole(p); });
        };
        for (std::size_t i = 0; i < b.parts.size(); i++)
            if (const ModuleInfo *m = store.module(b.parts[i].module);
                m && package_of(*m).kind != Package::Beside && (lost(b.parts[i].place.at) || lost(b.parts[i].second)))
                all.insert({ItemId::Part, static_cast<int>(i)});
        for (std::size_t i = 0; i < b.wires.size(); i++)
            if (lost(b.wires[i].points.front()) || lost(b.wires[i].points.back()))
                all.insert({ItemId::Wire, static_cast<int>(i)});
        erase(b.boards, all, ItemId::Board);
        erase(b.parts, all, ItemId::Part);
        erase(b.wires, all, ItemId::Wire);
        erase(b.notes, all, ItemId::Note);
        commit(std::move(b));
        return;
    }
    Schematic s = sheet();
    std::erase_if(selection_, [&](const ItemId &i) { // the pins of a chip cannot be taken off it
        return i.kind == ItemId::Part && is_pins(s.parts[static_cast<std::size_t>(i.index)].module);
    });
    if (selection_.empty()) {
        Q_EMIT selection_changed();
        return;
    }
    erase(s.parts, selection_, ItemId::Part);
    erase(s.wires, selection_, ItemId::Wire);
    erase(s.labels, selection_, ItemId::Label);
    erase(s.notes, selection_, ItemId::Note);
    erase(s.no_connects, selection_, ItemId::NoConnect);
    erase(s.plots, selection_, ItemId::Plot);
    s.tidy(store);
    commit(std::move(s));
}

int Document::compute_plots(bool selected_only) {
    Schematic s = sheet();
    Netlist net;
    std::string broken;
    try {
        net = plot_netlist(s, project_.insides, store);
    } catch (const std::exception &e) {
        broken = e.what();
    }
    int failed = 0;
    for (std::size_t i = 0; i < s.plots.size(); i++) {
        if (selected_only && !selection_.contains({ItemId::Plot, static_cast<int>(i)}))
            continue;
        PlotResult &r = s.plots[i].result;
        if (broken.empty()) {
            r = compute_plot(s.plots[i], net, project_.folder(), store.library());
        } else {
            r = {};
            r.error = broken;
        }
        failed += !r.error.empty();
    }
    const Selection keep = selection_;
    commit(std::move(s), keep);
    return failed;
}

void Document::transform_selected(bool mirror) {
    if (selection_.empty() || view() != View::Sheet)
        return;
    Point centre;
    if (selection_.size() == 1 && selection_.begin()->kind == ItemId::Part) {
        centre = sheet().parts[selection_.begin()->index].place.at;
    } else {
        Schematic only;
        for (const ItemId &id : selection_) {
            if (id.kind == ItemId::Part)
                only.parts.push_back(sheet().parts[id.index]);
            if (id.kind == ItemId::Wire)
                only.wires.push_back(sheet().wires[id.index]);
            if (id.kind == ItemId::Label)
                only.labels.push_back(sheet().labels[id.index]);
            if (id.kind == ItemId::Note)
                only.notes.push_back(sheet().notes[id.index]);
            if (id.kind == ItemId::Plot)
                only.plots.push_back(sheet().plots[id.index]);
        }
        const Box b = only.bounds(store);
        centre = snap((b.left + b.right) / 2.0, (b.top + b.bottom) / 2.0);
    }
    const Selection keep = selection_;
    commit(transformed(sheet(), selection_, centre, mirror, store), keep);
}

void Document::copy_selected() const {
    if (selection_.empty() || view() == View::Pcb) // parts come from the sheet
        return;
    if (view() == View::Board) {
        const Items items = selected_items();
        board_clipboard_ = {};
        for (int i : items.parts)
            board_clipboard_.parts.push_back(board().parts[i]);
        for (int i : items.wires)
            board_clipboard_.wires.push_back(board().wires[i]);
        for (int i : items.notes)
            board_clipboard_.notes.push_back(board().notes[i]);
        board_clipboard_source_ = source({board_clipboard_.parts.begin(), board_clipboard_.parts.end()});
        return;
    }
    clipboard_ = {};
    for (const ItemId &id : selection_)
        switch (id.kind) {
        case ItemId::Part:
            if (!is_pins(sheet().parts[id.index].module))
                clipboard_.parts.push_back(sheet().parts[id.index]);
            break;
        case ItemId::Wire:
            clipboard_.wires.push_back(sheet().wires[id.index]);
            break;
        case ItemId::Label:
            clipboard_.labels.push_back(sheet().labels[id.index]);
            break;
        case ItemId::Note:
            clipboard_.notes.push_back(sheet().notes[id.index]);
            break;
        case ItemId::NoConnect:
            clipboard_.no_connects.push_back(sheet().no_connects[id.index]);
            break;
        case ItemId::Plot:
            clipboard_.plots.push_back(sheet().plots[id.index]);
            break;
        case ItemId::Board:
        case ItemId::Via:
        case ItemId::Hole:
            break;
        }
    clipboard_source_ = source(clipboard_.parts);
}

void Document::set_panel(std::vector<PanelItem> items) {
    project_.panel = std::move(items);
    modified_ = true;
    Q_EMIT state_changed();
}

void Document::set_presets(std::vector<Preset> presets) {
    if (project_.presets == presets)
        return;
    project_.presets = std::move(presets);
    modified_ = true;
    Q_EMIT state_changed();
}

void Document::set_debugging(const std::string &chip, Debugging d) {
    Debugging &now = project_.debugging[chip];
    if (now == d)
        return;
    now = std::move(d);
    modified_ = true;
    Q_EMIT state_changed();
}

void Document::set_reference(const std::string &from, const std::string &to) {
    if (from == to)
        return;
    const bool valid = !to.empty() && std::all_of(to.begin(), to.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
    if (!valid)
        throw std::runtime_error("a reference may contain only letters, digits, '-' and '_'");
    auto taken = [&](const Part &p) { return p.ref == to; };
    if (std::any_of(sheet().parts.begin(), sheet().parts.end(), taken) ||
        (path_.empty() && std::any_of(board().parts.begin(), board().parts.end(), taken)) ||
        (path_.empty() && std::any_of(pcb().parts.begin(), pcb().parts.end(), taken)))
        throw std::runtime_error(to + " is in use already");
    remember();
    // Open tabs keep showing the same subcircuits.
    auto follow = [&](const std::string &path) {
        std::string before, after;
        for (const std::string &name : split(path)) {
            const bool here = (before.empty() ? std::string() : key_of(before.substr(0, before.size() - 1))) == key_;
            before += name + "/";
            after += (here && name == from ? to : name) + "/";
        }
        return after.substr(0, after.size() - 1);
    };
    std::vector<std::string> tabs;
    for (const std::string &t : tabs_)
        tabs.push_back(follow(t));
    const std::string path = path_.empty() ? path_ : follow(path_);
    for (Part &p : current().parts)
        if (p.ref == from)
            p.ref = to;
    if (path_.empty()) {
        for (Part &p : project_.board.parts)
            if (p.ref == from)
                p.ref = to;
        for (Part &p : project_.pcb.parts)
            if (p.ref == from)
                p.ref = to;
    }
    for (PanelItem &i : project_.panel) { // the element keeps its place and name
        const std::string old = prefix() + from;
        if (i.ref == old || i.ref.starts_with(old + "/"))
            i.ref = prefix() + to + i.ref.substr(old.size());
    }
    for (Preset &x : project_.presets) {
        std::map<std::string, std::string> positions;
        for (auto &[ref, position] : x.positions) {
            const std::string old = prefix() + from;
            const bool moved = ref == old || ref.starts_with(old + "/");
            positions[moved ? prefix() + to + ref.substr(old.size()) : ref] = std::move(position);
        }
        x.positions = std::move(positions);
    }
    std::map<std::string, Debugging> debugging; // and the debugger its breakpoints
    for (auto &[chip, d] : project_.debugging) {
        const std::string old = prefix() + from;
        const bool moved = chip == old || chip.starts_with(old + "/");
        debugging[moved ? prefix() + to + chip.substr(old.size()) : chip] = std::move(d);
    }
    project_.debugging = std::move(debugging);
    tabs_ = std::move(tabs);
    path_ = path;
    Q_EMIT view_changed();
    announce();
}

bool Document::is_set(const Part &p, const std::string &name, const std::string &value) const {
    const ModuleInfo *m = store.module(p.module);
    const ParamInfo *d = m ? m->find_param(name) : nullptr;
    const auto it = p.params.find(name);
    return !d || value == (it == p.params.end() ? d->value : it->second);
}

void Document::set(Part &p, const std::string &name, const std::string &value) const {
    const ModuleInfo *m = store.module(p.module);
    const ParamInfo *d = m ? m->find_param(name) : nullptr;
    if (!d)
        return;
    if (value == d->value)
        p.params.erase(name);
    else
        p.params[name] = value;
}

// A part that is on the sheet and on the board has one set of values. Takes the full reference.
void Document::set_everywhere(const std::string &ref, const std::string &name, const std::string &value) {
    const auto slash = ref.rfind('/');
    const std::string key = slash == std::string::npos ? "" : key_of(ref.substr(0, slash)), own = ref.substr(slash + 1);
    for (Part &p : key.empty() ? project_.schematic.parts : project_.insides.at(key).sheet.parts)
        if (p.ref == own)
            set(p, name, value);
    if (key.empty()) {
        for (Part &p : project_.board.parts)
            if (p.ref == own)
                set(p, name, value);
        for (Part &p : project_.pcb.parts)
            if (p.ref == own)
                set(p, name, value);
    }
}

void Document::set_param(const std::string &ref, const std::string &name, const std::string &value) {
    const Part *p = part(ref);
    if (!p || is_set(*p, name, value))
        return;
    remember();
    set_everywhere(prefix() + ref, name, value);
    announce();
}

void Document::set_size(const std::string &ref, const std::string &size) {
    const Part *p = part(ref);
    const ModuleInfo *m = p ? store.module(p->module) : nullptr;
    if (!m || m->family.empty() || m->size == size || !store.module(m->sized(size)))
        return;
    remember();
    const std::string module = m->sized(size), full = prefix() + ref;
    const auto slash = full.rfind('/');
    const std::string key = slash == std::string::npos ? "" : key_of(full.substr(0, slash)), own = full.substr(slash + 1);
    for (Part &q : key.empty() ? project_.schematic.parts : project_.insides.at(key).sheet.parts)
        if (q.ref == own)
            q.module = module;
    if (key.empty()) {
        for (Part &q : project_.board.parts)
            if (q.ref == own)
                q.module = module;
        for (PcbPart &q : project_.pcb.parts)
            if (q.ref == own) {
                q.module = module;
                set_footprint(q, store, "");
            }
    }
    announce();
}

void Document::set_selected_param(const std::string &name, const std::string &value) {
    remember();
    for (const ItemId &id : selection_) {
        if (id.kind != ItemId::Part)
            continue;
        if (view() == View::Sheet) {
            set(current().parts[id.index], name, value);
            continue;
        }
        Part &p = view() == View::Pcb ? project_.pcb.parts[id.index] : project_.board.parts[id.index];
        const std::string net = supply_net(p, store);
        for (Part &q : project_.schematic.parts) // the sheet would win otherwise
            if (q.module == p.module && supply_net(q, store) == net)
                set(q, name, value);
        set(p, name, value);
    }
    if (view() == View::Sheet && path_.empty()) {
        follow_sheet(project_.schematic, project_.board, store);
        follow_sheet(project_.schematic, project_.pcb, store);
    }
    announce();
}

void Document::set_knob(const std::string &ref, const std::string &name, const std::string &value) {
    const Part *p = find(ref);
    if (!p || is_set(*p, name, value))
        return;
    set_everywhere(ref, name, value);
    modified_ = true;
    Q_EMIT state_changed();
}
