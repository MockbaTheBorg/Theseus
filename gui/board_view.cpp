// SPDX-License-Identifier: AGPL-3.0-or-later
#include "board_view.h"

#include <QInputDialog>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPathStroker>
#include <algorithm>
#include <cmath>

#include "board_render.h"
#include "subcircuit.h"
#include "theme.h"
#include "wire_list.h"

using namespace theseus;

namespace {

Point to_pitch(QPointF p) {
    auto one = [](double v) { return static_cast<int>(std::lround(v / kPitch)) * kPitch; };
    return {one(p.x()), one(p.y())};
}

double apart(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

} // namespace

BoardView::BoardView(Document &doc, QWidget *parent) : EditView(doc, parent) {
    connect(&doc_, &Document::changed, this, &BoardView::rebuild);
    rebuild();
}

void BoardView::rebuild() {
    preview_.reset();
    pulling_.reset();
    dragging_ = following_ = banding_ = false;
    refusal_.clear();
    netlist_error_.clear();
    netlist_ = {};
    comparison_ = {};
    strips_.clear();
    posts_.clear();
    const Protoboard &b = doc_.board();
    lanes_ = render::wire_lanes(b.wires);
    for (const BoardPart &x : b.parts)
        if (const ModuleInfo *m = doc_.store.module(x.module);
            m && (package_of(*m).kind == Package::Beside || package_of(*m).kind == Package::Pins)) // and Dupont wires on pins
            for (const PlugPoint &p : plug_points(x, doc_.store))
                posts_.insert(p.at);
    if (!doc_.project().has_board)
        return;
    std::optional<Netlist> sheet;
    try {
        if (doc_.project().has_sheet) {
            sheet = extract_netlist(doc_.project().schematic, doc_.store);
            comparison_ = compare(doc_.project().schematic, b, doc_.store);
        }
    } catch (const std::exception &e) {
        netlist_error_ = "Schematic: " + QString::fromStdString(e.what());
    }
    try {
        netlist_ = extract_netlist(b, doc_.store, sheet ? &*sheet : nullptr);
        strips_ = strip_nets(b, doc_.store, sheet ? &*sheet : nullptr);
    } catch (const std::exception &e) {
        netlist_error_ = QString::fromStdString(e.what());
    }
    show_hover();
    update();
}

// ---------------------------------------------------------------- painting

void BoardView::draw(QPainter &p, QSize, double scale, QPointF offset, bool) const {
    const Theme &t = Theme::current();
    const Protoboard &b = shown();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(offset);
    p.scale(scale, scale);
    const Selection &sel = doc_.selection();
    auto style = [&](ItemId::Kind kind, std::size_t i) {
        return render::Style{.selected = sel.contains({kind, static_cast<int>(i)})};
    };

    for (std::size_t i = 0; i < b.boards.size(); i++) {
        render::board(p, b.boards[i], scale, b.boards.size() > 1 ? static_cast<int>(i) + 1 : 0);
        if (style(ItemId::Board, i).selected) {
            const Box a = b.boards[i].area();
            p.setPen(QPen(t["selection"], 30));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(QPointF(a.left, a.top), QPointF(a.right, a.bottom)), 60, 60);
        }
    }
    if (!marked_.empty() && !preview_) { // every hole that belongs to the net under the mouse
        std::vector<QPointF> holes;
        for (const Board &x : b.boards)
            for (Point h : x.holes())
                if (const auto it = strips_.find(x.strip(h)); it != strips_.end() && it->second == marked_)
                    holes.push_back(render::to_qt(h));
        for (const auto &[colour, size] : {std::pair{t["selection"], 150}, std::pair{t["hole"], 78}}) {
            p.setPen(QPen(colour, size, Qt::SolidLine, Qt::SquareCap));
            p.drawPoints(holes.data(), static_cast<int>(holes.size()));
        }
    }
    const render::Lanes moved_lanes = preview_ ? render::wire_lanes(b.wires) : render::Lanes();
    const render::Lanes &lanes = preview_ ? moved_lanes : lanes_;
    std::vector<Box> chips; // flat wires can cross them
    for (const BoardPart &x : b.parts)
        if (const ModuleInfo *m = doc_.store.module(x.module); m && package_of(*m).kind == Package::Dip)
            chips.push_back(body_of(x, doc_.store));
    auto crosses = [&](const BoardWire &w) {
        for (std::size_t k = 1; k < w.points.size(); k++)
            for (const Box &c : chips)
                if (std::min(w.points[k].x, w.points[k - 1].x) < c.right && std::max(w.points[k].x, w.points[k - 1].x) > c.left &&
                    std::min(w.points[k].y, w.points[k - 1].y) < c.bottom && std::max(w.points[k].y, w.points[k - 1].y) > c.top)
                    return true;
        return false;
    };
    auto wires = [&](bool flat, bool over) {
        for (std::size_t i = 0; i < b.wires.size(); i++) {
            if (b.wires[i].flat != flat || (flat && crosses(b.wires[i]) != over))
                continue;
            render::Style s = style(ItemId::Wire, i);
            s.selected |= !preview_ && !marked_.empty() && i < netlist_.wire_nets.size() && netlist_.wire_nets[i] == marked_;
            render::board_wire(p, b.wires[i], s,
                               i < netlist_.wire_nets.size() ? level_colour(netlist_.wire_nets[i]) : std::nullopt,
                               i < lanes.size() ? lanes[i] : std::vector<int>());
        }
    };
    wires(true, false);
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        render::Style st = style(ItemId::Part, i);
        st.pressed = !pressed_.empty() && b.parts[i].ref == pressed_;
        render::board_part(p, b.parts[i], doc_.store, st, scale);
    }
    for (const BoardPart &x : b.parts)
        if (const ModuleInfo *m = doc_.store.module(x.module); m && m->behavior.contains("display")) {
            const auto it = displays_.find(x.ref);
            render::board_screen(p, x, *m, it == displays_.end() ? std::string() : it->second);
        }
    wires(true, true);
    wires(false, true);
    for (const BoardPart &x : b.parts) {
        if (const auto it = lights_.find(x.ref); it != lights_.end() && it->second > 0) {
            const auto colour = x.params.find("colour");
            render::light(p, render::lamp_at(x, doc_.store),
                          colour == x.params.end() ? "red" : QString::fromStdString(colour->second), it->second);
        }
        if (const auto it = readings_.find(x.ref); it != readings_.end())
            render::display(p, x, doc_.store, it->second);
    }
    if (show_missing_ && !running_ && !preview_) {
        p.setPen(QPen(t["missing"], 16));
        for (const Missing &m : comparison_.missing)
            p.drawLine(render::to_qt(m.a), render::to_qt(m.b));
    }
    for (std::size_t i = 0; i < b.notes.size(); i++)
        render::note(p, b.notes[i], style(ItemId::Note, i));
}

void BoardView::paintEvent(QPaintEvent *) {
    const Theme &t = Theme::current();
    QPainter p(this);
    p.fillRect(rect(), t["background"]);
    draw(p, size(), scale_, offset_, grid_);

    const QPointF here = to_sheet(mouse_);
    if (tool_ == Place && inside_) {
        Selection placed;
        const Protoboard b = with_ghost(&placed);
        const bool bad = !ghost_problem(b, placed).empty();
        for (const ItemId &id : placed) {
            const render::Style ghost{.ghost = true};
            if (id.kind == ItemId::Board) {
                p.setOpacity(0.6);
                render::board(p, b.boards[id.index], scale_);
                p.setOpacity(1);
            } else if (id.kind == ItemId::Part) {
                render::board_part(p, b.parts[id.index], doc_.store, ghost, scale_);
            } else if (id.kind == ItemId::Wire) {
                render::board_wire(p, b.wires[id.index], ghost);
            } else {
                render::note(p, b.notes[id.index], ghost);
            }
            if (bad && id.kind == ItemId::Part) {
                const Box a = body_of(b.parts[id.index], doc_.store);
                p.setPen(QPen(t["error"], 24));
                p.setBrush(Qt::NoBrush);
                p.drawRect(QRectF(QPointF(a.left, a.top), QPointF(a.right, a.bottom)).adjusted(-40, -40, 40, 40));
            }
        }
    }
    if (tool_ == DrawWire && inside_) {
        const Point at = plug(here);
        if (!wire_.empty())
            render::board_wire(p, drawn_wire(at), {.ghost = true});
        const bool good = posts_.contains(at) || (doc_.board().board_at(at) && Holes(doc_.board(), doc_.store).free(at));
        p.setPen(QPen(good ? t["selection"] : t["error"], 18));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(render::to_qt(at), 75, 75);
    }
    if (preview_ && !refusal_.empty()) {
        p.setPen(QPen(t["error"], 24));
        p.setBrush(Qt::NoBrush);
        for (int i : doc_.selected_items().parts) {
            const Box a = body_of(preview_->parts[i], doc_.store);
            p.drawRect(QRectF(QPointF(a.left, a.top), QPointF(a.right, a.bottom)).adjusted(-40, -40, 40, 40));
        }
    }
    p.resetTransform();
    if (banding_) {
        QColor c = t["accent"];
        p.setPen(c);
        c.setAlpha(40);
        p.setBrush(c);
        p.drawRect(QRectF(press_, mouse_).normalized());
    }
}

// ---------------------------------------------------------------- tools

void BoardView::update_cursor() {
    setCursor(panning_ ? Qt::ClosedHandCursor : tool_ == Select ? Qt::ArrowCursor : Qt::CrossCursor);
}

void BoardView::set_tool(Tool t) {
    if (running_ && t != Select)
        return;
    preview_.reset();
    pulling_.reset();
    pushing_.reset();
    refusal_.clear();
    following_ = dragging_ = false;
    wire_.clear();
    first_lead_.reset();
    if (t != Place)
        ghost_ = {};
    if (t != DrawWire)
        colour_.clear();
    tool_ = t;
    update_cursor();
    show_hover();
    update();
}

void BoardView::cancel() {
    if (tool_ == DrawWire && !wire_.empty()) {
        wire_.clear();
        update();
    } else if (first_lead_) {
        first_lead_.reset();
        update();
    } else if (tool_ != Select || preview_) {
        set_tool(Select);
    } else {
        doc_.select({});
    }
}

bool BoardView::two_leads(const BoardPart &x) const {
    const ModuleInfo *m = doc_.store.module(x.module);
    return m && package_of(*m).kind == Package::Leads;
}

void BoardView::hang(Protoboard ghost, bool many) {
    set_tool(Place);
    ghost_ = std::move(ghost);
    ghost_is_many_ = many;
    ghost_from_sheet_ = false;
    ghost_board_.clear();
    show_hover();
    update();
}

// Not the name of another part of the schematic either.
std::string BoardView::free_reference(const Protoboard &b, const std::string &prefix) const {
    auto taken = [](const auto &parts, const std::string &ref) {
        return std::any_of(parts.begin(), parts.end(), [&](const Part &p) { return p.ref == ref; });
    };
    for (int n = 1;; n++)
        if (std::string ref = prefix + std::to_string(n); !taken(b.parts, ref) && !taken(doc_.project().schematic.parts, ref))
            return ref;
}

void BoardView::place_module(const std::string &module) {
    const ModuleInfo *m = doc_.store.module(module);
    if (running_ || !m)
        return;
    if (!fits_boards(*m)) {
        Q_EMIT refused(QString::fromStdString(m->title) + " has no package that fits into a protoboard. Place it on the schematic.");
        return;
    }
    BoardPart x;
    x.module = module;
    x.ref = is_supply_symbol(module) ? "#PWR" : free_reference(doc_.board(), m->prefix);
    x.second = {package_of(*m).span * kPitch, 0};
    Protoboard g;
    g.parts.push_back(std::move(x));
    hang(std::move(g), false);
}

bool BoardView::place_next() {
    if (running_ || comparison_.parts.empty())
        return false;
    // Chips first, because they need the most room.
    std::optional<BoardPart> best;
    auto size = [&](const BoardPart &p) {
        const Package &k = package_of(*doc_.store.module(p.module));
        return k.kind == Package::Beside ? 0 : k.leads.size();
    };
    for (const std::string &ref : comparison_.parts)
        if (auto p = part_from_sheet(doc_.project().schematic, ref, doc_.store);
            p && fits_boards(*doc_.store.module(p->module)) && (!best || size(*p) > size(*best)))
            best = std::move(p);
    if (!best)
        return false;
    Protoboard g;
    g.parts.push_back(std::move(*best));
    hang(std::move(g), false);
    ghost_from_sheet_ = true;
    return true;
}

void BoardView::place_board(const std::string &preset) {
    if (running_)
        return;
    Protoboard g = board_preset(preset, vertical_boards());
    if (g.boards.size() == 1 && !doc_.board().boards.empty())
        g.boards[0].split = g.boards[0].split_second = doc_.board().boards.back().split;
    hang(std::move(g), false);
    ghost_board_ = preset;
}

void BoardView::place_rest() {
    if (running_)
        return;
    try {
        Protoboard b = with_missing_parts(doc_.project().schematic, doc_.board(), doc_.store);
        if (b.parts.size() == doc_.board().parts.size())
            return;
        doc_.commit(std::move(b));
        fit();
    } catch (const std::exception &e) {
        Q_EMIT refused(QString::fromStdString(e.what()));
    }
}

void BoardView::wire_rest() {
    if (running_)
        return;
    try {
        Protoboard b = with_missing_wires(doc_.project().schematic, doc_.board(), doc_.store);
        if (b.wires.size() != doc_.board().wires.size())
            doc_.commit(std::move(b));
        if (!comparison_.missing.empty())
            Q_EMIT refused(QString::number(comparison_.missing.size()) + " connections found no free holes");
    } catch (const std::exception &e) {
        Q_EMIT refused(QString::fromStdString(e.what()));
    }
}

void BoardView::begin_wire(bool flat) {
    set_tool(DrawWire);
    flat_ = flat;
    show_hover();
}

void BoardView::hang_clipboard(std::optional<QPointF> grab) {
    if (running_ || Document::board_clipboard().empty())
        return;
    Protoboard g = doc_.board_to_paste();
    const Box b = g.bounds(doc_.store);
    const Point middle = to_pitch(grab ? *grab : QPointF(b.left + b.right, b.top + b.bottom) / 2);
    Items all;
    for (std::size_t i = 0; i < g.parts.size(); i++)
        all.parts.insert(static_cast<int>(i));
    for (std::size_t i = 0; i < g.wires.size(); i++)
        all.wires.insert(static_cast<int>(i));
    for (std::size_t i = 0; i < g.notes.size(); i++)
        all.notes.insert(static_cast<int>(i));
    hang(moved(g, all, Point{} - middle, doc_.store), true);
}

void BoardView::start_move() {
    if (running_ || doc_.selection().empty())
        return;
    set_tool(Select);
    drag_from_ = to_sheet(mouse_);
    following_ = true;
}

void BoardView::flip_corner() {
    vertical_first_ = !vertical_first_;
    update();
}

void BoardView::transform(bool mirror) {
    if (running_ || mirror) { // a part seen from below does not plug in
        if (mirror)
            Q_EMIT refused("Parts on a board cannot be mirrored");
        return;
    }
    if (tool_ == Place) {
        if (!ghost_board_.empty()) {
            set_vertical_boards(!vertical_boards());
            place_board(std::string(ghost_board_));
            return;
        }
        if (ghost_.parts.size() == 1 && !ghost_is_many_)
            turn(ghost_.parts[0], doc_.store);
        update();
        return;
    }
    const Items items = doc_.selected_items();
    if (!preview_ && items.parts.empty() && items.boards.size() == 1) {
        const int i = *items.boards.begin();
        Protoboard b = doc_.board();
        const auto plugged = [&](Point p) { return b.boards[i].has_hole(p); };
        for (const auto &[p, n] : Holes(b, doc_.store).used)
            if (plugged(p)) {
                Q_EMIT refused("A board can be turned only while nothing is plugged in");
                return;
            }
        b.boards[i].vertical = !b.boards[i].vertical;
        b.boards[i].group = 0;
        if (const std::string why = cannot_place(b, items.boards, {}, {}, doc_.store); !why.empty()) {
            Q_EMIT refused("It cannot be turned there: " + QString::fromStdString(why));
            return;
        }
        snap_together(b, items.boards);
        doc_.commit(std::move(b), doc_.selection());
        return;
    }
    if (preview_ || items.parts.size() != 1)
        return;
    Protoboard b = turned(doc_.board(), *items.parts.begin(), doc_.store);
    if (const std::string why = cannot_place(b, {}, items.parts, {}, doc_.store); !why.empty()) {
        Q_EMIT refused("It cannot be turned there: " + QString::fromStdString(why));
        return;
    }
    doc_.commit(std::move(b), doc_.selection());
}

Selection BoardView::everything() const {
    Selection all;
    const Protoboard &b = doc_.board();
    auto put = [&](ItemId::Kind k, std::size_t n) {
        for (std::size_t i = 0; i < n; i++)
            all.insert({k, static_cast<int>(i)});
    };
    put(ItemId::Board, b.boards.size());
    put(ItemId::Part, b.parts.size());
    put(ItemId::Wire, b.wires.size());
    put(ItemId::Note, b.notes.size());
    return all;
}

void BoardView::show_missing(bool on) {
    show_missing_ = on;
    update();
}

Point BoardView::plug(QPointF at) const {
    Point best = to_pitch(at);
    double reach = 120;
    for (Point p : posts_)
        if (const double d = apart(render::to_qt(p), at); d < reach) {
            reach = d;
            best = p;
        }
    return best;
}

Protoboard BoardView::with_ghost(Selection *placed) const {
    Protoboard b = doc_.board();
    Point at = to_pitch(to_sheet(mouse_));
    if (!ghost_.boards.empty()) { // lies down beside its neighbours
        Protoboard all = b;
        std::set<int> fresh;
        for (Board x : ghost_.boards) {
            x.at = x.at + at;
            fresh.insert(static_cast<int>(all.boards.size()));
            all.boards.push_back(x);
        }
        at = at + towards_neighbours(all, fresh);
    }
    int group = 0; // one that is not in use
    for (const Board &x : b.boards)
        group = std::max(group, x.group);
    auto mark = [&](ItemId::Kind k, std::size_t size) {
        if (placed)
            placed->insert({k, static_cast<int>(size) - 1});
    };
    for (Board x : ghost_.boards) {
        x.at = x.at + at;
        if (x.group)
            x.group += group;
        b.boards.push_back(x);
        mark(ItemId::Board, b.boards.size());
    }
    for (BoardPart x : ghost_.parts) {
        if (first_lead_) {
            x.place.at = *first_lead_;
            x.second = at;
        } else {
            if (!ghost_is_many_ && ghost_.boards.empty())
                x = oriented(std::move(x), at);
            x.place.at = x.place.at + at;
            x.second = x.second + at;
        }
        if ((ghost_is_many_ || !ghost_.boards.empty()) && !is_supply_symbol(x.module) &&
            (ghost_is_many_ || doc_.board().parts.end() != std::find_if(doc_.board().parts.begin(), doc_.board().parts.end(),
                                                                        [&](const BoardPart &o) { return o.ref == x.ref; }))) {
            const ModuleInfo *m = doc_.store.module(x.module);
            x.ref = free_reference(b, m ? m->prefix : "U");
        }
        b.parts.push_back(std::move(x));
        mark(ItemId::Part, b.parts.size());
    }
    for (BoardWire w : ghost_.wires) {
        for (Point &p : w.points)
            p = p + at;
        b.wires.push_back(std::move(w));
        mark(ItemId::Wire, b.wires.size());
    }
    for (Note n : ghost_.notes) {
        n.at = n.at + at;
        b.notes.push_back(std::move(n));
        mark(ItemId::Note, b.notes.size());
    }
    return b;
}

// Chips lie along the board that is under the mouse. R turns them from there.
BoardPart BoardView::oriented(BoardPart x, Point at) const {
    const ModuleInfo *m = doc_.store.module(x.module);
    const Package::Kind kind = m ? package_of(*m).kind : Package::Beside;
    if (kind == Package::Beside || kind == Package::Leads)
        return x;
    const auto &boards = doc_.board().boards;
    const auto under = std::find_if(boards.begin(), boards.end(), [&](const Board &b) { return b.area().contains(at); });
    const bool vertical = under != boards.end() ? under->vertical : boards.empty() ? vertical_boards() : boards[0].vertical;
    if (vertical)
        x.place.rotation = (x.place.rotation + 3) & 3;
    return x;
}

std::string BoardView::ghost_problem(const Protoboard &b, const Selection &placed) const {
    std::set<int> boards, parts, wires;
    for (const ItemId &id : placed)
        (id.kind == ItemId::Board ? boards : id.kind == ItemId::Part ? parts : wires).insert(id.index);
    if (!placed.empty() && placed.rbegin()->kind == ItemId::Note)
        wires.clear();
    if (!ghost_is_many_ && parts.size() == 1 && !first_lead_ && two_leads(b.parts.back())) {
        const Point at = b.parts.back().place.at; // the other lead is placed afterwards
        if (!b.board_at(at))
            return "every lead needs a hole";
        return Holes(doc_.board(), doc_.store).free(at) ? "" : "hole " + b.board_at(at)->name(at) + " is taken";
    }
    if (first_lead_ && b.parts.back().second == *first_lead_)
        return "the other lead needs a hole of its own";
    return cannot_place(b, boards, parts, wires, doc_.store);
}

void BoardView::drop() {
    if (tool_ != Place)
        return;
    Selection placed;
    Protoboard b = with_ghost(&placed);
    if (const std::string why = ghost_problem(b, placed); !why.empty()) {
        Q_EMIT refused("It does not fit there: " + QString::fromStdString(why));
        return;
    }
    if (!ghost_is_many_ && ghost_.parts.size() == 1 && !first_lead_ && two_leads(ghost_.parts[0])) {
        first_lead_ = b.parts.back().place.at;
        show_hover();
        update();
        return;
    }
    const bool next = ghost_from_sheet_, again = ghost_.parts.size() == 1 && is_supply_symbol(ghost_.parts[0].module);
    const Protoboard ghost = ghost_;
    std::set<int> boards;
    for (const ItemId &id : placed)
        if (id.kind == ItemId::Board)
            boards.insert(id.index);
    snap_together(b, boards);
    doc_.commit(std::move(b), std::move(placed));
    if (next && place_next())
        return;
    if (again && !next) {
        hang(ghost, false);
        return;
    }
    set_tool(Select);
}

// ---------------------------------------------------------------- wires

BoardWire BoardView::drawn_wire(Point to) const {
    BoardWire w{wire_, flat_, colour_.empty() ? kWireColours[next_colour_] : colour_};
    if (flat_ && wire_.back().x != to.x && wire_.back().y != to.y)
        w.points.push_back(vertical_first_ ? Point{wire_.back().x, to.y} : Point{to.x, wire_.back().y});
    w.points.push_back(to);
    if (!colour_.empty())
        return w;
    // Supplies keep their usual colours.
    for (Point p : {w.points.front(), to}) {
        const Board *b = doc_.board().board_at(p);
        const std::string name = b ? b->name(p) : std::string();
        const std::string net = net_at(p);
        if (name.find("- rail") != std::string::npos || (netlist_.circuit.contains("components") &&
            netlist_.circuit["components"].contains("#" + net) && netlist_.circuit["components"]["#" + net]["module"] == "gnd"))
            w.colour = "black";
        else if (name.find("+ rail") != std::string::npos)
            w.colour = "red";
    }
    return w;
}

std::optional<std::pair<int, int>> BoardView::rail_clicked() const {
    const auto &boards = doc_.board().boards;
    const Point p{static_cast<int>(clicked_.x()), static_cast<int>(clicked_.y())};
    for (int i = 0; i < static_cast<int>(boards.size()); i++)
        if (const auto rail = boards[i].rail_at(p))
            return std::pair(i, *rail);
    return {};
}

void BoardView::choose_colour(const std::string &c) {
    const std::set<int> wires = doc_.selected_items().wires;
    if (tool_ == Select && !wires.empty()) {
        Protoboard b = doc_.board();
        for (int i : wires)
            b.wires[i].colour = c;
        doc_.commit(std::move(b), doc_.selection());
        return;
    }
    colour_ = c;
    Q_EMIT refused("New wires are " + QString::fromStdString(c));
    update();
}

// Digits are the colours of resistors. A minus lets them take turns again.
void BoardView::keyPressEvent(QKeyEvent *e) {
    static const char *const kCode[] = {"black", "brown", "red", "orange", "yellow", "green", "blue", "purple", "grey", "white"};
    const int digit = e->key() - Qt::Key_0;
    if (!running_ && digit >= 0 && digit <= 9 && !(e->modifiers() & ~Qt::KeypadModifier) &&
        (tool_ == DrawWire || !doc_.selected_items().wires.empty())) {
        choose_colour(kCode[digit]);
        return;
    }
    if (!running_ && e->key() == Qt::Key_Minus && tool_ == DrawWire) {
        colour_.clear();
        update();
        return;
    }
    EditView::keyPressEvent(e);
}

std::optional<std::size_t> BoardView::segment_at(const BoardWire &w, QPointF at) const {
    std::optional<std::size_t> best;
    double near = 130;
    for (std::size_t k = 0; w.flat && k + 1 < w.points.size(); k++) {
        const QPointF a = render::to_qt(w.points[k]), d = render::to_qt(w.points[k + 1]) - a;
        const double len = QPointF::dotProduct(d, d);
        const double t = len > 0 ? std::clamp(QPointF::dotProduct(at - a, d) / len, 0.0, 1.0) : 0;
        if (const double far = apart(a + d * t, at); far < near) {
            near = far;
            best = k;
        }
    }
    return best;
}

void BoardView::select_net() {
    const Protoboard &b = doc_.board();
    std::set<std::string> nets;
    auto add = [&](const ItemId &i) {
        if (i.kind == ItemId::Wire && std::size_t(i.index) < b.wires.size())
            nets.insert(net_at(b.wires[std::size_t(i.index)].points.front()));
    };
    for (const ItemId &i : doc_.selection())
        add(i);
    if (nets.empty())
        if (const auto hit = item_at(to_sheet(mouse_)))
            add(*hit);
    nets.erase("");
    if (nets.empty()) {
        Q_EMIT refused("Select a wire, or point at one, to select the wires of its net");
        return;
    }
    Selection sel;
    for (std::size_t i = 0; i < b.wires.size(); i++)
        if (nets.contains(net_at(b.wires[i].points.front())))
            sel.insert({ItemId::Wire, int(i)});
    doc_.select(sel);
}

Box BoardView::selection_box() const {
    const Protoboard &b = doc_.board();
    Protoboard only;
    for (const ItemId &i : doc_.selection()) {
        const auto at = std::size_t(i.index);
        if (i.kind == ItemId::Part && at < b.parts.size())
            only.parts.push_back(b.parts[at]);
        else if (i.kind == ItemId::Wire && at < b.wires.size())
            only.wires.push_back(b.wires[at]);
        else if (i.kind == ItemId::Board && at < b.boards.size())
            only.boards.push_back(b.boards[at]);
        else if (i.kind == ItemId::Note && at < b.notes.size())
            only.notes.push_back(b.notes[at]);
    }
    return only.bounds(doc_.store);
}

bool BoardView::drawing() const {
    return tool_ == DrawWire && !wire_.empty();
}

void BoardView::finish_here() {
    if (drawing())
        click_wire(plug(to_sheet(mouse_)));
    update();
}

void BoardView::take_back() {
    if (!drawing())
        return;
    if (flat_ && wire_.size() > 1)
        wire_.pop_back();
    else
        wire_.clear();
    show_hover();
    update();
}

void BoardView::click_wire(Point at) {
    const bool post = posts_.contains(at), hole = doc_.board().board_at(at) != nullptr;
    if (flat_ && !wire_.empty() && hole && !Holes(doc_.board(), doc_.store).free(at) && at != wire_.back()) {
        Q_EMIT refused("That hole is taken");
        return;
    }
    if (!post && (!hole || !Holes(doc_.board(), doc_.store).free(at))) {
        Q_EMIT refused(hole ? "That hole is taken" : "A wire goes from hole to hole, or to an instrument's connector");
        return;
    }
    const Point from = wire_.empty() ? at : wire_.front(); // undo may have changed what is there
    if (!posts_.contains(from) && !(doc_.board().board_at(from) && Holes(doc_.board(), doc_.store).free(from)))
        wire_.clear();
    if (wire_.empty()) {
        wire_.push_back(at);
        show_hover();
        return;
    }
    if (at == wire_.front())
        return;
    Protoboard b = doc_.board();
    b.wires.push_back(drawn_wire(at));
    wire_.clear();
    next_colour_ = next_colour_ + 1 < kWireColours.size() ? next_colour_ + 1 : 2;
    doc_.commit(std::move(b));
}

std::string BoardView::net_at(Point p) const {
    const Board *b = doc_.board().board_at(p);
    const auto it = strips_.find(b ? b->strip(p) : p);
    return it == strips_.end() ? std::string() : it->second;
}

// ---------------------------------------------------------------- mouse

std::optional<BoardView::End> BoardView::end_at(QPointF at) const {
    const Protoboard &b = doc_.board();
    auto near = [&](Point p) { return apart(render::to_qt(p), at) < 100; };
    for (std::size_t i = 0; i < b.wires.size(); i++)
        for (bool last : {false, true})
            if (near(last ? b.wires[i].points.back() : b.wires[i].points.front()))
                return End{{ItemId::Wire, static_cast<int>(i)}, last};
    for (std::size_t i = 0; i < b.parts.size(); i++)
        if (two_leads(b.parts[i]))
            for (bool last : {false, true})
                if (near(last ? b.parts[i].second : b.parts[i].place.at))
                    return End{{ItemId::Part, static_cast<int>(i)}, last};
    return {};
}

std::optional<ItemId> BoardView::item_at(QPointF at) const {
    const Protoboard &b = doc_.board();
    if (const auto e = end_at(at))
        return e->item;
    for (std::size_t i = 0; i < b.notes.size(); i++)
        if (render::note_area(b.notes[i]).contains(at))
            return ItemId{ItemId::Note, static_cast<int>(i)};
    auto wires = [&](bool flat) -> std::optional<ItemId> {
        QPainterPathStroker s;
        s.setWidth(std::max(flat ? 130.0 : 90.0, 8 / scale_));
        for (std::size_t i = b.wires.size(); i-- > 0;)
            if (b.wires[i].flat == flat &&
                s.createStroke(render::wire_path(b.wires[i], i < lanes_.size() ? lanes_[i] : std::vector<int>())).contains(at))
                return ItemId{ItemId::Wire, static_cast<int>(i)};
        return {};
    };
    if (const auto w = wires(false))
        return w;
    std::optional<ItemId> best;
    double best_area = 0;
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const Box a = body_of(b.parts[i], doc_.store);
        const double size = double(a.right - a.left) * (a.bottom - a.top);
        bool inside = at.x() >= a.left && at.x() <= a.right && at.y() >= a.top && at.y() <= a.bottom;
        if (inside && two_leads(b.parts[i])) { // a slanted one fills only a part of its rectangle
            const QPointF p = render::to_qt(b.parts[i].place.at), d = render::to_qt(b.parts[i].second) - p;
            const double len = QPointF::dotProduct(d, d);
            const double t = len > 0 ? std::clamp(QPointF::dotProduct(at - p, d) / len, 0.0, 1.0) : 0;
            inside = apart(p + d * t, at) < 130 || apart(p + d / 2, at) < 220;
        }
        if (inside && (!best || size < best_area)) {
            best = ItemId{ItemId::Part, static_cast<int>(i)};
            best_area = size;
        }
    }
    if (best)
        return best;
    if (const auto w = wires(true))
        return w;
    for (std::size_t i = 0; i < b.boards.size(); i++) {
        const Box a = b.boards[i].area();
        if (at.x() >= a.left && at.x() <= a.right && at.y() >= a.top && at.y() <= a.bottom)
            return ItemId{ItemId::Board, static_cast<int>(i)};
    }
    return {};
}

const Part *BoardView::part_at(QPointF p) const {
    // Jumpers may hang over it.
    const Protoboard &b = doc_.board();
    for (const BoardPart &x : b.parts) {
        const Box a = body_of(x, doc_.store);
        if (p.x() >= a.left && p.x() <= a.right && p.y() >= a.top && p.y() <= a.bottom)
            return &x;
    }
    return nullptr;
}

void BoardView::move_to(QPointF at) {
    if (pulling_) {
        Protoboard b = doc_.board();
        const Point to = plug(at);
        const auto i = static_cast<std::size_t>(pulling_->item.index);
        if (pulling_->item.kind == ItemId::Wire) {
            BoardWire &w = b.wires[i];
            const Point other = pulling_->last ? w.points.front() : w.points.back();
            if (w.flat && w.points.size() > 3) {
                (pulling_->last ? w.points.back() : w.points.front()) = to;
                straighten(w);
            } else if (w.flat) { // laid anew from the end that stays
                w.points = {other, to};
                if (other.x != to.x && other.y != to.y)
                    w.points.insert(w.points.begin() + 1, vertical_first_ ? Point{other.x, to.y} : Point{to.x, other.y});
            } else {
                (pulling_->last ? w.points.back() : w.points.front()) = to;
            }
            refusal_ = other == to ? "both ends are in one hole" : cannot_place(b, {}, {}, {static_cast<int>(i)}, doc_.store);
        } else {
            (pulling_->last ? b.parts[i].second : b.parts[i].place.at) = to;
            refusal_ = b.parts[i].second == b.parts[i].place.at ? "both leads are in one hole"
                                                                 : cannot_place(b, {}, {static_cast<int>(i)}, {}, doc_.store);
        }
        preview_ = std::move(b);
    } else if (pushing_) {
        Protoboard b = doc_.board();
        const int i = *doc_.selected_items().wires.begin();
        b.wires[i] = bent(b.wires[i], *pushing_, to_pitch(at - drag_from_));
        preview_ = std::move(b);
        refusal_.clear();
    } else {
        Items items = doc_.selected_items();
        items.boards = snapped_together(doc_.board(), items.boards);
        items.parts.merge(hardware_of(doc_.board(), items.boards, doc_.store));
        Point by = to_pitch(at - drag_from_);
        if (!items.boards.empty()) {
            Protoboard there = doc_.board();
            for (int i : items.boards)
                there.boards[i].at = there.boards[i].at + by;
            by = by + towards_neighbours(there, items.boards);
        }
        preview_ = moved(doc_.board(), items, by, doc_.store);
        refusal_ = cannot_place(*preview_, items.boards, items.parts, items.wires, doc_.store);
    }
    update();
}

void BoardView::finish_move() {
    dragging_ = following_ = false;
    pulling_.reset();
    pushing_.reset();
    if (!preview_)
        return;
    Protoboard b = std::move(*preview_);
    preview_.reset();
    update();
    if (!refusal_.empty()) {
        Q_EMIT refused("It cannot be there: " + QString::fromStdString(refusal_));
        refusal_.clear();
        return;
    }
    snap_together(b, snapped_together(b, doc_.selected_items().boards));
    doc_.commit(std::move(b), doc_.selection());
}

void BoardView::mousePressEvent(QMouseEvent *e) {
    mouse_ = press_ = e->position();
    inside_ = true;
    const QPointF here = to_sheet(mouse_);
    if (e->button() == Qt::MiddleButton || e->button() == Qt::RightButton) {
        panning_ = true;
        pan_button_ = e->button();
        update_cursor();
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (running_) {
        if (const Part *x = part_at(here)) {
            const auto *p = static_cast<const BoardPart *>(x);
            doc_.select({{ItemId::Part, static_cast<int>(p - doc_.board().parts.data())}});
            int pin = -1;
            double best = 1e18;
            for (const PlugPoint &q : plug_points(*p, doc_.store))
                if (const double d = std::hypot(q.at.x - here.x(), q.at.y - here.y()); q.pin >= 0 && d < best)
                    best = d, pin = q.pin;
            press_part(*x, pin);
        }
        return;
    }
    if (following_) {
        finish_move();
        return;
    }
    if (tool_ == Place) {
        drop();
        return;
    }
    if (tool_ == DrawWire) {
        const Point at = plug(here);
        // A corner on the way: where no hole is, or with Shift.
        const bool ends = doc_.board().board_at(at) || posts_.contains(at);
        if (flat_ && !wire_.empty() && (!ends || (e->modifiers() & Qt::ShiftModifier))) {
            if (at != wire_.back())
                wire_ = drawn_wire(at).points;
        } else {
            click_wire(at);
        }
        update();
        return;
    }
    if (tool_ == AddNote) {
        bool ok = false;
        const QString text = QInputDialog::getMultiLineText(this, "Text", "Text beside the board:", {}, &ok).trimmed();
        if (ok && !text.isEmpty()) {
            Protoboard b = doc_.board();
            b.notes.push_back({text.toStdString(), to_pitch(here), 178});
            doc_.commit(std::move(b));
        }
        set_tool(Select);
        return;
    }

    const bool modified = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
    const auto hit = item_at(here);
    if (hit && hit->kind != ItemId::Board && (e->modifiers() & Qt::AltModifier)) { // Alt+drag copies
        if (!doc_.selection().contains(*hit))
            doc_.select({*hit});
        copy_drag(here);
        return;
    }
    // A click on a free hole or a connector starts a wire there.
    const Point at = plug(here);
    if (!modified && (!hit || hit->kind == ItemId::Board || posts_.contains(at)) && apart(render::to_qt(at), here) < 90 &&
        !end_at(here) &&
        (posts_.contains(at) || (doc_.board().board_at(at) && Holes(doc_.board(), doc_.store).free(at)))) {
        begin_wire(flat_);
        click_wire(at);
        return;
    }
    Selection sel = doc_.selection();
    drag_from_ = here;
    if (hit && (hit->kind != ItemId::Board || sel.contains(*hit))) {
        if (modified) {
            if (!sel.erase(*hit))
                sel.insert(*hit);
        } else if (!sel.contains(*hit)) {
            sel = {*hit};
        }
        doc_.select(sel);
        dragging_ = sel.contains(*hit);
        if (const auto end = end_at(here); end && dragging_ && sel.size() == 1)
            pulling_ = end;
        else if (dragging_ && sel.size() == 1 && hit->kind == ItemId::Wire)
            pushing_ = segment_at(doc_.board().wires[hit->index], here);
    } else {
        if (!modified)
            doc_.select({});
        banding_ = true; // a click without moving selects the board
    }
}

void BoardView::mouseMoveEvent(QMouseEvent *e) {
    const QPointF before = mouse_;
    mouse_ = e->position();
    inside_ = true;
    if (panning_) {
        offset_ += mouse_ - before;
        update();
        return;
    }
    if (following_ || (dragging_ && (preview_ || (mouse_ - press_).manhattanLength() > 5)))
        move_to(to_sheet(mouse_));
    else if (banding_ || tool_ != Select)
        update();
    show_hover();
}

void BoardView::mouseReleaseEvent(QMouseEvent *e) {
    mouse_ = e->position();
    const QPointF here = to_sheet(mouse_);
    if (panning_ && e->button() == pan_button_) {
        panning_ = false;
        update_cursor();
        if (e->button() == Qt::RightButton && (mouse_ - press_).manhattanLength() < 4) {
            if (drawing()) {
                Q_EMIT menu_requested(e->globalPosition().toPoint());
            } else if (tool_ != Select || following_) {
                cancel();
            } else {
                const auto hit = item_at(here);
                clicked_ = here;
                if (!hit)
                    doc_.select({});
                else if (!doc_.selection().contains(*hit))
                    doc_.select({*hit});
                Q_EMIT menu_requested(e->globalPosition().toPoint());
            }
        }
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    release_part();
    if (copying_)
        end_copy_drag(tool_ == Place, (mouse_ - press_).manhattanLength() > 5);
    if (dragging_)
        finish_move();
    if (banding_) {
        banding_ = false;
        const QRectF r = QRectF(to_sheet(press_), here).normalized();
        Selection sel = e->modifiers() & Qt::ShiftModifier ? doc_.selection() : Selection{};
        const Protoboard &b = doc_.board();
        if (r.width() * scale_ > 3 || r.height() * scale_ > 3) {
            auto all = [&](ItemId::Kind kind, std::size_t n, auto inside) {
                for (std::size_t i = 0; i < n; i++)
                    if (inside(i))
                        sel.insert({kind, static_cast<int>(i)});
            };
            auto rect = [](const Box &x) { return QRectF(QPointF(x.left, x.top), QPointF(x.right, x.bottom)); };
            auto has = [&](Point p) { return r.contains(render::to_qt(p)); };
            all(ItemId::Board, b.boards.size(), [&](auto i) { return r.contains(rect(b.boards[i].area())); });
            all(ItemId::Part, b.parts.size(), [&](auto i) { return r.contains(rect(body_of(b.parts[i], doc_.store))); });
            all(ItemId::Wire, b.wires.size(),
                [&](auto i) { return has(b.wires[i].points.front()) && has(b.wires[i].points.back()); });
            all(ItemId::Note, b.notes.size(), [&](auto i) { return r.contains(render::note_area(b.notes[i])); });
            doc_.select(sel);
        } else if (const auto hit = item_at(here)) {
            sel.insert(*hit);
            doc_.select(sel);
        }
        update();
    }
}

void BoardView::mouseDoubleClickEvent(QMouseEvent *e) {
    const QPointF here = to_sheet(e->position());
    if (running_ || e->button() != Qt::LeftButton) {
        mousePressEvent(e);
        if (const Part *p = part_at(here); p && e->button() == Qt::LeftButton)
            Q_EMIT open_requested(QString::fromStdString(p->ref));
        return;
    }
    if (tool_ != Select) {
        mousePressEvent(e);
        return;
    }
    if (const Part *p = part_at(here); p && doc_.open(p->ref))
        return;
    if (item_at(here))
        Q_EMIT edit_requested();
}

void BoardView::show_hover() {
    const std::string before = std::exchange(marked_, {});
    auto redraw = [&] {
        if (before != marked_)
            update();
    };
    if (!inside_ || !isVisible()) {
        redraw();
        return;
    }
    const QPointF here = to_sheet(mouse_);
    const Protoboard &b = doc_.board();
    const Point at_now = plug(here);
    QString text;
    if (!refusal_.empty() && preview_) {
        text = "It cannot be there: " + QString::fromStdString(refusal_);
    } else if (tool_ == DrawWire) {
        text = wire_.empty() ? "Click a free hole or a connector to start a wire"
               : flat_       ? "Click a hole to end the wire, Shift+click or click beside the holes to make a corner, / flips the last one, Backspace takes back, 0 to 9 change the colour, Esc cancels"
                             : "Click a hole or a connector to end the wire, 0 to 9 change the colour, Esc cancels";
        if (!wire_.empty() && at_now != wire_.front())
            text = wire_text(drawn_wire(at_now)) + "   " + text;
    } else if (tool_ == Place) {
        const bool leads = ghost_.parts.size() == 1 && two_leads(ghost_.parts[0]);
        text = (ghost_.parts.size() == 1 ? QString::fromStdString(ghost_.parts[0].ref + " " + ghost_.parts[0].module) + "   "
                                         : QString()) +
               (first_lead_ ? "Click the hole of the other lead"
                : leads     ? "Click the hole of the first lead, R turns it, Esc ends"
                            : "Click to place, R turns it, Esc ends");
    }
    const Point at = plug(here);
    const Board *on = b.board_at(at);
    const bool near = apart(render::to_qt(at), here) < 110;
    const auto hit = tool_ == Select ? item_at(here) : std::nullopt;
    if (!preview_ && near && (posts_.contains(at) || on) && (!hit || hit->kind != ItemId::Part || posts_.contains(at) || end_at(here)))
        marked_ = net_at(at);
    if (hit && hit->kind == ItemId::Wire && static_cast<std::size_t>(hit->index) < netlist_.wire_nets.size())
        marked_ = netlist_.wire_nets[hit->index];
    if (text.isEmpty()) {
        QStringList words;
        if (hit && hit->kind == ItemId::Part) {
            const BoardPart &x = b.parts[hit->index];
            const ModuleInfo *m = doc_.store.module(x.module);
            words << (x.ref.starts_with("#") ? QString() : QString::fromStdString(x.ref) + "   ") +
                         (m ? QString::fromStdString(m->title) : "Unknown module " + QString::fromStdString(x.module));
        }
        if (near) // the pin that is plugged in here
            for (const BoardPart &x : b.parts)
                for (const PlugPoint &q : plug_points(x, doc_.store))
                    if (q.at == at && q.pin >= 0) {
                        const PinInfo &pin = doc_.store.module(x.module)->pins[q.pin];
                        words << QString::fromStdString(x.ref + " pin " + pin.number + " " + pin.name);
                        marked_ = net_at(at);
                    }
        if (near && on)
            words << "hole " + QString::fromStdString(b.hole_name(at));
        if (hit && hit->kind == ItemId::Wire)
            words << wire_text(b.wires[hit->index]);
        if (!marked_.empty())
            words << "net " + QString::fromStdString(marked_);
        text = words.join("   ");
    }
    if (text.isEmpty())
        text = netlist_error_;
    if (text.isEmpty() && doc_.project().has_sheet && (!comparison_.parts.empty() || !comparison_.missing.empty()))
        text = QString("Still to do: %1 parts, %2 connections. N places the next part.")
                   .arg(comparison_.parts.size())
                   .arg(comparison_.missing.size());
    Q_EMIT hover(text);
    redraw();
}
