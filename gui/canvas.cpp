// SPDX-License-Identifier: AGPL-3.0-or-later
#include "canvas.h"

#include <QInputDialog>
#include <QMouseEvent>
#include <QPainter>
#include <cmath>
#include <tuple>

#include "theme.h"

using namespace theseus;

Canvas::Canvas(Document &doc, QWidget *parent) : EditView(doc, parent) {
    connect(&doc_, &Document::changed, this, &Canvas::rebuild);
    connect(&doc_, &Document::view_changed, this, &Canvas::show_path);
    rebuild();
}

void Canvas::rebuild() {
    preview_.reset();
    dragging_ = following_ = banding_ = false;
    junctions_ = doc_.sheet().junctions(doc_.store);
    open_pins_ = doc_.sheet().open_pins(doc_.store);
    netlist_error_.clear();
    try {
        netlist_ = extract_netlist(doc_.sheet(), doc_.store);
    } catch (const std::exception &e) {
        netlist_ = {};
        netlist_error_ = QString::fromStdString(e.what());
    }
    plot_key_.clear();
    if (!doc_.sheet().plots.empty())
        try {
            plot_key_ = circuit_key(plot_netlist(doc_.sheet(), doc_.project().insides, doc_.store));
        } catch (const std::exception &) {
        }
    show_hover();
    update();
}

void Canvas::show_path() {
    if (doc_.path() == path_)
        return;
    looks_[path_] = {scale_, offset_};
    path_ = doc_.path();
    set_tool(Select);
    if (const auto it = looks_.find(path_); it != looks_.end())
        std::tie(scale_, offset_) = it->second;
    else
        fit();
    rebuild();
}

// ---------------------------------------------------------------- painting

void Canvas::draw(QPainter &p, QSize size, double scale, QPointF offset, bool grid) const {
    const Theme &t = Theme::current();
    const Schematic &s = shown();
    p.setRenderHint(QPainter::Antialiasing);

    if (grid && scale * kGrid >= 4) {
        const double step = scale * kGrid * (scale * kGrid < 9 ? 2 : 1);
        std::vector<QPointF> dots;
        for (double x = std::fmod(offset.x(), step); x < size.width(); x += step)
            for (double y = std::fmod(offset.y(), step); y < size.height(); y += step)
                dots.emplace_back(x, y);
        p.setPen(QPen(t["grid"], scale * kGrid > 20 ? 2 : 1.4));
        p.drawPoints(dots.data(), static_cast<int>(dots.size()));
    }

    p.translate(offset);
    p.scale(scale, scale);
    const Selection &sel = doc_.selection();
    const std::string prefix = doc_.prefix();
    auto style = [&](ItemId::Kind kind, std::size_t i) {
        return render::Style{.selected = sel.contains({kind, static_cast<int>(i)})};
    };

    for (std::size_t i = 0; i < s.parts.size(); i++) {
        render::Style st = style(ItemId::Part, i);
        st.pressed = !pressed_.empty() && s.parts[i].ref == pressed_;
        render::part(p, s.parts[i], doc_.store, st);
    }
    for (const Part &x : s.parts)
        if (const ModuleInfo *m = doc_.store.module(x.module); m && m->behavior.contains("display")) {
            const auto it = displays_.find(prefix + x.ref);
            render::screen(p, x, *m, it == displays_.end() ? std::string() : it->second);
        }
    for (const Part &x : s.parts)
        if (const auto it = lights_.find(prefix + x.ref); it != lights_.end() && it->second > 0) {
            const auto colour = x.params.find("colour");
            render::light(p, x.place.at, colour == x.params.end() ? "red" : QString::fromStdString(colour->second),
                          it->second);
        }
    for (const Part &x : s.parts) // the display is the part's rectangle
        if (const auto it = readings_.find(prefix + x.ref); it != readings_.end()) {
            render::display(p, x, doc_.store, it->second);
        }
    for (std::size_t i = 0; i < s.wires.size(); i++) {
        const bool selected = sel.contains({ItemId::Wire, static_cast<int>(i)});
        const QColor c = i < netlist_.wire_nets.size() ? level_colour(netlist_.wire_nets[i]).value_or(t["wire"]) : t["wire"];
        p.setPen(QPen(selected ? t["selection"] : c, selected ? 30 : 17, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(render::to_qt(s.wires[i].a), render::to_qt(s.wires[i].b));
    }
    if (!preview_) {
        p.setPen(Qt::NoPen);
        p.setBrush(t["junction"]);
        for (Point j : junctions_)
            p.drawEllipse(render::to_qt(j), 38, 38);
        p.setPen(QPen(t["open_pin"], 10));
        p.setBrush(Qt::NoBrush);
        if (grid)
            for (Point j : open_pins_)
                p.drawEllipse(render::to_qt(j), 32, 32);
    }
    for (std::size_t i = 0; i < s.labels.size(); i++)
        render::label(p, s.labels[i], style(ItemId::Label, i));
    for (std::size_t i = 0; i < s.notes.size(); i++)
        render::note(p, s.notes[i], style(ItemId::Note, i));
    for (std::size_t i = 0; i < s.plots.size(); i++)
        render::plot(p, s.plots[i], style(ItemId::Plot, i), s.plots[i].result.made_from != plot_key_);
    for (std::size_t i = 0; i < s.no_connects.size(); i++)
        render::no_connect(p, s.no_connects[i], style(ItemId::NoConnect, i));
}

void Canvas::paintEvent(QPaintEvent *) {
    const Theme &t = Theme::current();
    QPainter p(this);
    p.fillRect(rect(), t["background"]);
    draw(p, size(), scale_, offset_, grid_);

    const QPointF here = to_sheet(mouse_);
    const Point at = snap(here.x(), here.y());
    if (tool_ == Place && inside_) {
        p.save();
        p.translate(render::to_qt(at));
        const render::Style ghost{.ghost = true};
        for (const Part &x : ghost_.parts)
            render::part(p, x, doc_.store, ghost);
        p.setPen(QPen(t["wire"], 17));
        for (const Wire &w : ghost_.wires)
            p.drawLine(render::to_qt(w.a), render::to_qt(w.b));
        for (const Label &l : ghost_.labels)
            render::label(p, l, ghost);
        for (const Note &n : ghost_.notes)
            render::note(p, n, ghost);
        for (const Plot &x : ghost_.plots)
            render::plot(p, x, ghost, false);
        for (Point n : ghost_.no_connects)
            render::no_connect(p, n, ghost);
        p.restore();
    }
    if (tool_ == DrawWire) {
        p.setPen(QPen(t["selection"], 17, Qt::SolidLine, Qt::RoundCap));
        for (std::size_t i = 1; i < wire_.size(); i++)
            p.drawLine(render::to_qt(wire_[i - 1]), render::to_qt(wire_[i]));
        if (!wire_.empty())
            for (const Wire &w : corner(wire_.back(), at))
                p.drawLine(render::to_qt(w.a), render::to_qt(w.b));
    }
    if (tool_ == AddNoConnect && inside_)
        render::no_connect(p, at, {.ghost = true});
    if (tool_ != Select && tool_ != Place && inside_) { // where the click will land
        p.setPen(QPen(connectable(at) ? t["selection"] : t["cursor"], 12));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(render::to_qt(at), 45, 45);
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

void Canvas::update_cursor() {
    setCursor(panning_ ? Qt::ClosedHandCursor : tool_ == Select ? Qt::ArrowCursor : Qt::CrossCursor);
}

void Canvas::set_tool(Tool t) {
    if (running_ && t != Select)
        return;
    preview_.reset();
    following_ = dragging_ = false;
    wire_.clear();
    if (t != Place)
        ghost_ = {};
    tool_ = t;
    update_cursor();
    update();
}

void Canvas::cancel() {
    if (tool_ == DrawWire && !wire_.empty()) {
        wire_.clear();
        update();
    } else if (tool_ != Select || preview_) {
        set_tool(Select);
    } else {
        doc_.select({});
    }
}

void Canvas::place_module(const std::string &module) {
    if (running_)
        return;
    const ModuleInfo *m = doc_.store.module(module);
    if (!m)
        return;
    set_tool(Place);
    ghost_ = {};
    ghost_is_paste_ = false;
    Part p;
    p.module = module;
    p.ref = is_supply_symbol(module) ? "#PWR" : doc_.sheet().free_reference(m->prefix);
    ghost_.parts.push_back(std::move(p));
    update();
}

void Canvas::place_unit(const std::string &ref, int unit) {
    const auto &parts = doc_.sheet().parts;
    const auto it = std::find_if(parts.begin(), parts.end(), [&](const Part &p) { return p.ref == ref; });
    if (running_ || it == parts.end())
        return;
    Part p = *it;
    p.unit = unit;
    p.place = {};
    set_tool(Place);
    ghost_ = {};
    ghost_is_paste_ = false;
    ghost_.parts.push_back(std::move(p));
    update();
}

void Canvas::hang_clipboard(std::optional<QPointF> grab) {
    if (running_ || Document::clipboard().empty())
        return;
    set_tool(Place);
    Schematic pasted = doc_.sheet_to_paste();
    if (doc_.would_contain_itself(pasted.parts)) {
        set_tool(Select);
        Q_EMIT refused("A subcircuit cannot contain itself");
        return;
    }
    ghost_ = std::move(pasted);
    ghost_is_paste_ = true;
    const Box b = ghost_.bounds(doc_.store);
    const Point middle =
        grab ? snap(grab->x(), grab->y()) : snap((b.left + b.right) / 2.0, (b.top + b.bottom) / 2.0);
    for (Part &x : ghost_.parts)
        x.place.at = x.place.at - middle;
    for (Wire &w : ghost_.wires)
        w = {w.a - middle, w.b - middle};
    for (Label &l : ghost_.labels)
        l.at = l.at - middle;
    for (Note &n : ghost_.notes)
        n.at = n.at - middle;
    for (Plot &x : ghost_.plots)
        x.at = x.at - middle;
    for (Point &n : ghost_.no_connects)
        n = n - middle;
    update();
}

void Canvas::add_plot() {
    if (running_)
        return;
    set_tool(Place);
    ghost_ = {};
    ghost_is_paste_ = false;
    // A guess at what it shows: the first generator on the sheet, and a net called OUT.
    Plot x;
    for (const Part &p : doc_.sheet().parts)
        if (p.module == "signal-generator" || p.module == "function-generator") {
            x.settings["source"] = p.ref;
            break;
        }
    for (const Label &l : doc_.sheet().labels)
        if (l.text == "OUT")
            x.settings["output"] = "OUT";
    x.at = snap(-x.width / 2.0, -x.height / 2.0);
    ghost_.plots.push_back(std::move(x));
    update();
}

void Canvas::start_move() {
    if (running_ || doc_.selection().empty())
        return;
    set_tool(Select);
    const QPointF here = to_sheet(mouse_);
    drag_from_ = snap(here.x(), here.y());
    following_ = true;
}

void Canvas::flip_corner() {
    vertical_first_ = !vertical_first_;
    update();
}

void Canvas::transform(bool mirror) {
    if (running_)
        return;
    if (tool_ != Place) {
        if (!preview_)
            doc_.transform_selected(mirror);
        return;
    }
    Selection all;
    auto add = [&](ItemId::Kind kind, std::size_t n) {
        for (std::size_t i = 0; i < n; i++)
            all.insert({kind, static_cast<int>(i)});
    };
    add(ItemId::Part, ghost_.parts.size());
    add(ItemId::Wire, ghost_.wires.size());
    add(ItemId::Label, ghost_.labels.size());
    add(ItemId::Note, ghost_.notes.size());
    add(ItemId::NoConnect, ghost_.no_connects.size());
    add(ItemId::Plot, ghost_.plots.size());
    ghost_ = transformed(ghost_, all, {}, mirror, doc_.store);
    update();
}

void Canvas::move_to(Point at) {
    preview_ = moved(doc_.sheet(), doc_.selection(), at - drag_from_, doc_.store);
    update();
}

void Canvas::drop_ghost() {
    const QPointF here = to_sheet(mouse_);
    const Point at = snap(here.x(), here.y());
    Schematic s = doc_.sheet();
    Selection sel;
    for (Part &x : ghost_.parts) // a real chip from the drawers gets contents of its own
        if (const ModuleInfo *m = doc_.store.module(x.module); m && is_template(*m) && !is_subcircuit(x.module))
            x.module = "sub:" + doc_.add_inside(new_inside(*m));
    std::map<std::string, std::string> renamed; // units of one component stay together
    for (Part x : ghost_.parts) {
        x.place.at = x.place.at + at;
        if (ghost_is_paste_ && !is_supply_symbol(x.module)) {
            auto [it, fresh] = renamed.try_emplace(x.ref, "");
            if (fresh) {
                const ModuleInfo *m = doc_.store.module(x.module);
                it->second = s.free_reference(m ? m->prefix : "U");
            }
            x.ref = it->second;
        }
        s.parts.push_back(x);
        sel.insert({ItemId::Part, static_cast<int>(s.parts.size()) - 1});
    }
    for (const Wire &w : ghost_.wires) {
        s.wires.push_back({w.a + at, w.b + at});
        sel.insert({ItemId::Wire, static_cast<int>(s.wires.size()) - 1});
    }
    for (const Label &l : ghost_.labels) {
        s.labels.push_back({l.text, l.at + at, l.rotation});
        sel.insert({ItemId::Label, static_cast<int>(s.labels.size()) - 1});
    }
    for (const Note &n : ghost_.notes) {
        s.notes.push_back({n.text, n.at + at, n.size});
        sel.insert({ItemId::Note, static_cast<int>(s.notes.size()) - 1});
    }
    for (Point n : ghost_.no_connects)
        s.no_connects.push_back(n + at);
    for (Plot x : ghost_.plots) {
        x.at = x.at + at;
        s.plots.push_back(std::move(x));
        sel.insert({ItemId::Plot, static_cast<int>(s.plots.size()) - 1});
    }

    const bool single = !ghost_is_paste_ && ghost_.parts.size() == 1;
    Part next = single ? ghost_.parts[0] : Part{};
    doc_.commit(std::move(s), std::move(sel));
    if (!single) {
        set_tool(Select);
        return;
    }
    // The next gate of the same chip follows, as in KiCad. Supplies can be placed many times.
    if (is_supply_symbol(next.module)) {
        update();
        return;
    }
    next.unit = doc_.sheet().free_unit(next.ref, doc_.store);
    const ModuleInfo *m = doc_.store.module(next.module);
    if (next.unit && m) {
        ghost_.parts = {next};
        update();
    } else {
        set_tool(Select);
    }
}

// ---------------------------------------------------------------- wires

bool Canvas::connectable(Point p) const {
    const Schematic &s = doc_.sheet();
    for (const Wire &w : s.wires)
        if (on_wire(w, p))
            return true;
    for (const Label &l : s.labels)
        if (l.at == p)
            return true;
    for (const PlacedPin &q : placed_pins(s, doc_.store))
        if (q.at == p && !q.pin->hidden)
            return true;
    return false;
}

std::vector<Wire> Canvas::corner(Point a, Point b) const {
    if (a.x == b.x || a.y == b.y)
        return {{a, b}};
    const Point c = vertical_first_ ? Point{a.x, b.y} : Point{b.x, a.y};
    return {{a, c}, {c, b}};
}

void Canvas::click_wire(Point at) {
    if (wire_.empty()) {
        wire_.push_back(at);
        return;
    }
    if (at == wire_.back()) {
        finish_wire();
        return;
    }
    for (const Wire &w : corner(wire_.back(), at))
        wire_.push_back(w.b);
    if (connectable(at))
        finish_wire();
}

void Canvas::select_net() {
    const Schematic &s = doc_.sheet();
    std::set<std::string> nets;
    auto add = [&](const ItemId &i) {
        if (i.kind == ItemId::Wire && std::size_t(i.index) < netlist_.wire_nets.size())
            nets.insert(netlist_.wire_nets[std::size_t(i.index)]);
        else if (i.kind == ItemId::Label && std::size_t(i.index) < netlist_.label_nets.size())
            nets.insert(netlist_.label_nets[std::size_t(i.index)]);
    };
    for (const ItemId &i : doc_.selection())
        add(i);
    if (nets.empty())
        if (const auto hit = item_at(to_sheet(mouse_)))
            add(*hit);
    nets.erase("");
    if (nets.empty()) {
        Q_EMIT refused("Select a wire or a label, or point at one, to select its net");
        return;
    }
    Selection sel;
    for (std::size_t i = 0; i < s.wires.size() && i < netlist_.wire_nets.size(); i++)
        if (nets.contains(netlist_.wire_nets[i]))
            sel.insert({ItemId::Wire, int(i)});
    for (std::size_t i = 0; i < s.labels.size() && i < netlist_.label_nets.size(); i++)
        if (nets.contains(netlist_.label_nets[i]))
            sel.insert({ItemId::Label, int(i)});
    doc_.select(sel);
}

Box Canvas::selection_box() const {
    const Schematic &s = doc_.sheet();
    Schematic only;
    for (const ItemId &i : doc_.selection()) {
        const auto at = std::size_t(i.index);
        if (i.kind == ItemId::Part && at < s.parts.size())
            only.parts.push_back(s.parts[at]);
        else if (i.kind == ItemId::Wire && at < s.wires.size())
            only.wires.push_back(s.wires[at]);
        else if (i.kind == ItemId::Label && at < s.labels.size())
            only.labels.push_back(s.labels[at]);
        else if (i.kind == ItemId::Note && at < s.notes.size())
            only.notes.push_back(s.notes[at]);
        else if (i.kind == ItemId::NoConnect && at < s.no_connects.size())
            only.no_connects.push_back(s.no_connects[at]);
        else if (i.kind == ItemId::Plot && at < s.plots.size())
            only.plots.push_back(s.plots[at]);
    }
    return only.bounds(doc_.store);
}

bool Canvas::drawing() const {
    return tool_ == DrawWire && !wire_.empty();
}

void Canvas::finish_here() {
    if (!drawing())
        return;
    const QPointF here = to_sheet(mouse_);
    click_wire(snap(here.x(), here.y()));
    finish_wire();
}

void Canvas::take_back() {
    if (!drawing())
        return;
    if (wire_.size() > 1)
        wire_.pop_back();
    else // only where it started
        wire_.clear();
    update();
}

void Canvas::finish_wire() {
    if (wire_.size() > 1) {
        Schematic s = doc_.sheet();
        for (std::size_t i = 1; i < wire_.size(); i++)
            s.wires.push_back({wire_[i - 1], wire_[i]});
        s.tidy(doc_.store);
        doc_.commit(std::move(s));
    }
    wire_.clear();
    update();
}

void Canvas::ask_label(Point at) {
    bool ok = false;
    const QString text = QInputDialog::getText(this, "Label", "Net name:", QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || text.isEmpty())
        return;
    Schematic s = doc_.sheet();
    int rotation = 0; // read away from the wire that ends here
    for (const Wire &w : s.wires)
        if (w.a == at || w.b == at) {
            const Point d = at - (w.a == at ? w.b : w.a);
            rotation = d.x > 0 ? 0 : d.x < 0 ? 2 : d.y < 0 ? 1 : 3;
        }
    s.labels.push_back({text.toStdString(), at, rotation});
    doc_.commit(std::move(s));
}

void Canvas::ask_note(Point at) {
    bool ok = false;
    const QString text = QInputDialog::getMultiLineText(this, "Text", "Text on the sheet:", {}, &ok).trimmed();
    if (!ok || text.isEmpty())
        return;
    Schematic s = doc_.sheet();
    s.notes.push_back({text.toStdString(), at, 178});
    doc_.commit(std::move(s));
    set_tool(Select);
}

// ---------------------------------------------------------------- mouse

std::optional<ItemId> Canvas::item_at(QPointF p) const {
    const Schematic &s = doc_.sheet();
    const double reach = std::max(35.0, 5 / scale_);
    for (std::size_t i = 0; i < s.labels.size(); i++)
        if (render::label_area(s.labels[i]).contains(p))
            return ItemId{ItemId::Label, static_cast<int>(i)};
    for (std::size_t i = 0; i < s.no_connects.size(); i++)
        if (QLineF(render::to_qt(s.no_connects[i]), p).length() < std::max(60.0, reach))
            return ItemId{ItemId::NoConnect, static_cast<int>(i)};
    for (std::size_t i = 0; i < s.wires.size(); i++) {
        const QPointF a = render::to_qt(s.wires[i].a), d = render::to_qt(s.wires[i].b) - a, e = p - a;
        const double len2 = QPointF::dotProduct(d, d);
        const double t = len2 > 0 ? std::clamp(QPointF::dotProduct(e, d) / len2, 0.0, 1.0) : 0;
        if (QLineF(a + d * t, p).length() < reach)
            return ItemId{ItemId::Wire, static_cast<int>(i)};
    }
    // The smallest part wins, so that one inside another's area can be reached.
    std::optional<ItemId> best;
    double best_area = 0;
    for (std::size_t i = 0; i < s.parts.size(); i++) {
        const QRectF r = render::part_area(s.parts[i], doc_.store);
        if (r.contains(p) && (!best || r.width() * r.height() < best_area)) {
            best = ItemId{ItemId::Part, static_cast<int>(i)};
            best_area = r.width() * r.height();
        }
    }
    if (best)
        return best;
    for (std::size_t i = 0; i < s.notes.size(); i++)
        if (render::note_area(s.notes[i]).contains(p))
            return ItemId{ItemId::Note, static_cast<int>(i)};
    for (std::size_t i = s.plots.size(); i-- > 0;) // the one drawn last is on top
        if (render::plot_area(s.plots[i]).contains(p))
            return ItemId{ItemId::Plot, static_cast<int>(i)};
    return {};
}

void Canvas::mousePressEvent(QMouseEvent *e) {
    mouse_ = press_ = e->position();
    inside_ = true;
    const QPointF here = to_sheet(mouse_);
    const Point at = snap(here.x(), here.y());
    if (e->button() == Qt::MiddleButton || e->button() == Qt::RightButton) {
        panning_ = true;
        pan_button_ = e->button();
        update_cursor();
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;

    const auto hit = item_at(here);
    if (running_) {
        if (hit && hit->kind == ItemId::Part) {
            doc_.select({*hit});
            const Part &x = doc_.sheet().parts[hit->index];
            const ModuleInfo *m = doc_.store.module(x.module);
            int pin = -1;
            double best = 1e18;
            for (const SymbolPin &q : doc_.store.symbol(x.module).pins)
                if (const Point at = x.place.apply(q.at); m && (q.unit == 0 || q.unit == x.unit)) {
                    const double d = std::hypot(at.x - here.x(), at.y - here.y());
                    if (d < best)
                        best = d, pin = m->find_pin_number(q.number);
                }
            press_part(x, pin);
        }
        return;
    }
    if (following_) { // ends a move that was started from the keyboard
        following_ = false;
        Schematic s = preview_ ? *preview_ : doc_.sheet();
        preview_.reset();
        const Selection keep = doc_.selection();
        if (std::all_of(keep.begin(), keep.end(), [](const ItemId &i) { return i.kind != ItemId::Wire; }))
            s.tidy(doc_.store); // renumbers the wires
        doc_.commit(std::move(s), keep);
        return;
    }
    switch (tool_) {
    case Place:
        drop_ghost();
        return;
    case DrawWire:
        click_wire(at);
        update();
        return;
    case AddLabel:
        ask_label(at);
        return;
    case AddNote:
        ask_note(at);
        return;
    case AddNoConnect: {
        Schematic s = doc_.sheet();
        auto it = std::find(s.no_connects.begin(), s.no_connects.end(), at);
        if (it == s.no_connects.end())
            s.no_connects.push_back(at);
        else
            s.no_connects.erase(it);
        doc_.commit(std::move(s));
        return;
    }
    case Select:
        break;
    }

    if (hit && (e->modifiers() & Qt::AltModifier)) { // Alt+drag copies
        if (!doc_.selection().contains(*hit))
            doc_.select({*hit});
        copy_drag(here);
        return;
    }
    // A click on an open pin starts a wire there.
    const bool modified = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
    if (!modified && std::find(open_pins_.begin(), open_pins_.end(), at) != open_pins_.end() &&
        QLineF(render::to_qt(at), here).length() < 50) {
        set_tool(DrawWire);
        click_wire(at);
        return;
    }
    Selection sel = doc_.selection();
    if (hit) {
        if (modified) {
            if (!sel.erase(*hit))
                sel.insert(*hit);
        } else if (!sel.contains(*hit)) {
            sel = {*hit};
        }
        doc_.select(sel);
        drag_from_ = at;
        dragging_ = sel.contains(*hit);
    } else {
        if (!modified)
            doc_.select({});
        banding_ = true;
    }
}

void Canvas::mouseMoveEvent(QMouseEvent *e) {
    const QPointF before = mouse_;
    mouse_ = e->position();
    inside_ = true;
    const QPointF here = to_sheet(mouse_);
    if (panning_) {
        offset_ += mouse_ - before;
        update();
        return;
    }
    if (following_ || (dragging_ && (preview_ || (mouse_ - press_).manhattanLength() > 5)))
        move_to(snap(here.x(), here.y()));
    else if (banding_ || tool_ != Select)
        update();
    show_hover();
}

void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    mouse_ = e->position();
    if (panning_ && e->button() == pan_button_) {
        panning_ = false;
        update_cursor();
        // A right click that did not pan ends the current action.
        if (e->button() == Qt::RightButton && (mouse_ - press_).manhattanLength() < 4) {
            if (drawing())
                Q_EMIT menu_requested(e->globalPosition().toPoint());
            else if (tool_ != Select || following_)
                cancel();
            else {
                const auto hit = item_at(to_sheet(mouse_));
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
    if (dragging_) {
        dragging_ = false;
        if (preview_) {
            Schematic s = std::move(*preview_);
            preview_.reset();
            // Tidying renumbers the wires: find the selected ones again by where they are.
            Selection keep;
            std::vector<Wire> chosen;
            for (const ItemId &i : doc_.selection())
                if (i.kind == ItemId::Wire)
                    chosen.push_back(s.wires[static_cast<std::size_t>(i.index)]);
                else
                    keep.insert(i);
            s.tidy(doc_.store);
            for (std::size_t i = 0; i < s.wires.size(); i++)
                for (const Wire &c : chosen)
                    if ((on_wire(s.wires[i], c.a) && on_wire(s.wires[i], c.b)) ||
                        (on_wire(c, s.wires[i].a) && on_wire(c, s.wires[i].b)))
                        keep.insert({ItemId::Wire, static_cast<int>(i)});
            doc_.commit(std::move(s), keep);
        }
    }
    if (banding_) {
        banding_ = false;
        const QRectF r = QRectF(to_sheet(press_), to_sheet(mouse_)).normalized();
        Selection sel = e->modifiers() & Qt::ShiftModifier ? doc_.selection() : Selection{};
        const Schematic &s = doc_.sheet();
        auto all = [&](ItemId::Kind kind, std::size_t n, auto inside) {
            for (std::size_t i = 0; i < n; i++)
                if (inside(i))
                    sel.insert({kind, static_cast<int>(i)});
        };
        auto has = [&](Point p) { return r.contains(render::to_qt(p)); };
        all(ItemId::Part, s.parts.size(), [&](auto i) { return r.contains(render::part_area(s.parts[i], doc_.store)); });
        all(ItemId::Wire, s.wires.size(), [&](auto i) { return has(s.wires[i].a) && has(s.wires[i].b); });
        all(ItemId::Label, s.labels.size(), [&](auto i) { return has(s.labels[i].at); });
        all(ItemId::Note, s.notes.size(), [&](auto i) { return r.contains(render::note_area(s.notes[i])); });
        all(ItemId::NoConnect, s.no_connects.size(), [&](auto i) { return has(s.no_connects[i]); });
        all(ItemId::Plot, s.plots.size(), [&](auto i) { return r.contains(render::plot_area(s.plots[i])); });
        if (r.width() * scale_ > 3 || r.height() * scale_ > 3)
            doc_.select(sel);
        update();
    }
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *e) {
    if (running_ || e->button() != Qt::LeftButton) {
        mousePressEvent(e);
        if (const auto hit = item_at(to_sheet(e->position()));
            e->button() == Qt::LeftButton && hit && hit->kind == ItemId::Part)
            Q_EMIT open_requested(QString::fromStdString(doc_.sheet().parts[hit->index].ref));
        return;
    }
    if (tool_ == DrawWire) {
        finish_wire();
        return;
    }
    if (const auto hit = item_at(to_sheet(e->position())); tool_ == Select && hit) {
        const std::string ref = hit->kind == ItemId::Part ? doc_.sheet().parts[hit->index].ref : std::string();
        if (hit->kind != ItemId::Part || !doc_.open(doc_.prefix() + ref))
            Q_EMIT edit_requested();
    }
}

void Canvas::show_hover() {
    if (!inside_)
        return;
    const QPointF here = to_sheet(mouse_);
    QString text;
    const Schematic &s = doc_.sheet();
    if (tool_ == DrawWire)
        text = wire_.empty() ? "Click to start a wire" : "Click to turn or connect, / flips the corner, Backspace takes back, Enter ends here, Esc cancels";
    else if (tool_ == Place)
        text = "Click to place, R rotates, X mirrors, Esc ends";
    else if (const auto hit = item_at(here)) {
        auto net = [&](const std::string &n) {
            return n.empty() ? QString("Not connected") : "Net " + QString::fromStdString(n);
        };
        const auto i = static_cast<std::size_t>(hit->index);
        if (hit->kind == ItemId::Wire && i < netlist_.wire_nets.size()) {
            text = net(netlist_.wire_nets[i]);
        } else if (hit->kind == ItemId::Label && i < netlist_.label_nets.size()) {
            text = net(netlist_.label_nets[i]);
        } else if (hit->kind == ItemId::Plot) {
            const Plot &x = s.plots[i];
            text = x.result.made_from.empty()       ? "Plot   F9 computes it, double click changes what it shows"
                   : x.result.made_from != plot_key_ ? "Plot   out of date: the circuit has changed. F9 computes it again"
                                                     : "Plot   double click changes what it shows";
        } else if (hit->kind == ItemId::Part) {
            const Part &x = s.parts[i];
            const ModuleInfo *m = doc_.store.module(x.module);
            if (m && is_pins(x.module) && x.unit <= static_cast<int>(m->pins.size())) {
                const auto &pin = m->pins[static_cast<std::size_t>(x.unit - 1)];
                const auto it = netlist_.pin_nets.find({x.ref, pin.name});
                Q_EMIT hover("Pin " + QString::fromStdString(pin.number + " " + pin.name) + " of this subcircuit   " +
                             net(it == netlist_.pin_nets.end() ? "" : it->second));
                return;
            }
            text = (x.ref.starts_with("#") ? "" : QString::fromStdString(x.ref) + "   ") +
                   (m ? QString::fromStdString(m->title) : "Unknown module " + QString::fromStdString(x.module));
            for (const SymbolPin &pin : doc_.store.symbol(x.module).pins) {
                const QPointF p = render::to_qt(x.place.apply(pin.at));
                if (!m || !unit_has(pin.unit, x.unit) || QLineF(p, here).length() > 60)
                    continue;
                if (const int k = m->find_pin_number(pin.number); k >= 0) {
                    auto it = netlist_.pin_nets.find({x.ref, m->pins[k].name});
                    text += "   pin " + QString::fromStdString(m->pins[k].number + " " + m->pins[k].name) + "   " +
                            net(it == netlist_.pin_nets.end() ? "" : it->second);
                }
            }
        }
    }
    if (text.isEmpty())
        text = netlist_error_;
    Q_EMIT hover(text);
}

const Part *Canvas::part_at(QPointF p) const {
    const auto hit = item_at(p);
    return hit && hit->kind == ItemId::Part ? &doc_.sheet().parts[hit->index] : nullptr;
}

Selection Canvas::everything() const {
    Selection all;
    const Schematic &s = doc_.sheet();
    auto put = [&](ItemId::Kind k, std::size_t n) {
        for (std::size_t i = 0; i < n; i++)
            all.insert({k, int(i)});
    };
    put(ItemId::Part, s.parts.size());
    put(ItemId::Wire, s.wires.size());
    put(ItemId::Label, s.labels.size());
    put(ItemId::Note, s.notes.size());
    put(ItemId::NoConnect, s.no_connects.size());
    put(ItemId::Plot, s.plots.size());
    return all;
}
