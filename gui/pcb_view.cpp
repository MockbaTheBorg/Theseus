// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pcb_view.h"

#include <QMessageBox>
#include <QPushButton>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QProgressDialog>
#include <QTimer>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <mutex>
#include <thread>
#include <climits>
#include <cmath>

#include "render.h"
#include "net_classes.h"
#include "place.h"
#include "route.h"
#include "theme.h"
#include "tidy.h"
#include "tracks.h"

using namespace theseus;

namespace {

double apart(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

double to_line(QPointF p, Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
    const double t = l ? std::clamp(((p.x() - a.x) * dx + (p.y() - a.y) * dy) / l, 0.0, 1.0) : 0;
    return std::hypot(p.x() - (a.x + t * dx), p.y() - (a.y + t * dy));
}

QRectF rect_of(const Box &b) { return QRectF(QPointF(b.left, b.top), QPointF(b.right, b.bottom)); }

QString mm(int units) { return QString::number(units / 100.0, 'f', 2) + " mm"; }

constexpr int kGridStep = kGrid; // 1.27 mm

} // namespace

PcbView::PcbView(Document &doc, QWidget *parent) : EditView(doc, parent) {
    connect(&doc_, &Document::changed, this, &PcbView::rebuild);
    rebuild();
}

void PcbView::rebuild() {
    preview_.reset();
    dragging_ = following_ = banding_ = false;
    resizing_ = None;
    error_.clear();
    comparison_ = {};
    nets_ = {};
    intended_ = {};
    fills_.clear();
    smooth_ = {};
    pads_.clear();
    finder_.reset();
    clearance_.reset();
    walked_.reset();
    if (!doc_.project().has_pcb)
        return;
    const Pcb &b = doc_.pcb();
    if (b.layers != layers_) // work starts on the side with the copper
        layer_ = (layers_ = b.layers) == 1 ? Back : Front;
    pads_ = placed_pads(b, doc_.store);
    try {
        const Netlist sheet = extract_netlist(doc_.project().schematic, doc_.store);
        comparison_ = compare(doc_.project().schematic, b, doc_.store);
        nets_ = copper_nets(b, doc_.store, &sheet);
        intended_ = intended_nets(b, doc_.store, sheet);
        fills_ = fill_zones(b, doc_.store, sheet);
        smooth_ = smoothed(b, pads_, intended_);
    } catch (const std::exception &e) {
        error_ = QString::fromStdString(e.what());
    }
    show_hover();
    update();
}

// The net of the copper that the pad is on, or else the net of the sheet that it is meant for, as when nothing
// joins it yet.
std::string PcbView::net_of_pad(std::size_t i) const {
    if (i < nets_.pads.size() && !nets_.pads[i].empty())
        return nets_.pads[i];
    return i < intended_.pads.size() ? intended_.pads[i] : std::string();
}

std::string PcbView::net_at(Point at) const {
    for (std::size_t i = 0; i < pads_.size(); i++)
        if ((layer_ == Front ? pads_[i].front : pads_[i].back) && std::abs(at.x - pads_[i].at.x) * 2 <= pads_[i].width &&
            std::abs(at.y - pads_[i].at.y) * 2 <= pads_[i].height)
            return net_of_pad(i);
    const Pcb &b = doc_.pcb();
    for (std::size_t i = 0; i < b.tracks.size() && i < nets_.tracks.size(); i++)
        if (b.tracks[i].layer == layer_ && (b.tracks[i].a == at || b.tracks[i].b == at))
            return nets_.tracks[i];
    for (std::size_t i = 0; i < b.vias.size() && i < nets_.vias.size(); i++)
        if (b.vias[i].at == at)
            return nets_.vias[i];
    return {};
}

// ---------------------------------------------------------------- painting

void PcbView::draw(QPainter &p, QSize size, double scale, QPointF offset, bool grid) const {
    const Theme &t = Theme::current();
    const Pcb &b = shown();
    const Selection &sel = doc_.selection();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(offset);
    p.scale(scale, scale);
    p.fillRect(rect_of(b.outline), t["pcb_board"]);
    if (grid && scale * kGridStep > 6) {
        p.setPen(QPen(t["grid"], 0));
        std::vector<QPointF> dots;
        for (int y = b.outline.top; y <= b.outline.bottom; y += kGridStep)
            for (int x = b.outline.left; x <= b.outline.right; x += kGridStep)
                dots.emplace_back(x, y);
        p.drawPoints(dots.data(), static_cast<int>(dots.size()));
    }
    const bool fresh = !preview_; // nets belong to the board as committed
    auto marked = [&](const std::vector<std::string> &nets, std::size_t i) {
        return fresh && !marked_.empty() && i < nets.size() && nets[i] == marked_;
    };
    // The side that is not worked on first, paler.
    for (const Layer side : {layer_ == Front ? Back : Front, layer_}) {
        QColor colour = t[side == Back ? "pcb_back" : b.single() ? "pcb_edge" : "pcb_front"]; // grey: wire jumpers
        for (const ZoneFill &z : fills_) { // drawn apart, where clear strokes can take copper away again
            if (z.layer != side || size.isEmpty())
                continue;
            QImage layer(size, QImage::Format_ARGB32_Premultiplied);
            layer.fill(Qt::transparent);
            QPainter q(&layer);
            q.setRenderHint(QPainter::Antialiasing);
            q.translate(offset);
            q.scale(scale, scale);
            const bool lit = fresh && !marked_.empty() && z.net == marked_;
            for (const Stroke &s : z.strokes) {
                q.setCompositionMode(s.dark ? QPainter::CompositionMode_Source : QPainter::CompositionMode_Clear);
                const QColor c = lit ? t["selection"] : colour;
                if (s.box) {
                    q.fillRect(rect_of(s.area), c);
                } else {
                    q.setPen(QPen(c, s.width, Qt::SolidLine, Qt::RoundCap));
                    if (s.a == s.b)
                        q.drawPoint(render::to_qt(s.a));
                    else
                        q.drawLine(render::to_qt(s.a), render::to_qt(s.b));
                }
            }
            q.end();
            p.save();
            p.resetTransform();
            p.setOpacity(side == layer_ ? 0.6 : 0.35);
            p.drawImage(0, 0, layer);
            p.restore();
        }
        p.setOpacity(side == layer_ ? 1.0 : b.single() ? 0.75 : 0.45);
        const bool round = fresh && smooth_.tracks.size() == b.tracks.size();
        if (round) {
            for (const Drop &x : smooth_.drops)
                if (x.layer == side)
                    p.fillPath(render::path_of(x.outline), !marked_.empty() && x.net == marked_ ? t["selection"] : colour);
            for (const Bend &x : smooth_.bends)
                if (b.tracks[x.track].layer == side) {
                    const bool lit = sel.contains({ItemId::Wire, static_cast<int>(x.track)}) || marked(nets_.tracks, x.track);
                    p.strokePath(render::path_of(points_of(x)), QPen(lit ? t["selection"] : colour, b.tracks[x.track].width,
                                                                     Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                }
        }
        for (std::size_t i = 0; i < b.tracks.size(); i++) {
            const Track &x = round ? smooth_.tracks[i] : b.tracks[i];
            if (x.layer != side)
                continue;
            const bool lit = sel.contains({ItemId::Wire, static_cast<int>(i)}) || marked(nets_.tracks, i);
            p.setPen(QPen(lit ? t["selection"] : colour, x.width, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(render::to_qt(x.a), render::to_qt(x.b));
        }
        const std::vector<PlacedPad> pads = preview_ ? placed_pads(b, doc_.store) : pads_;
        for (std::size_t i = 0; i < pads.size(); i++) {
            const PlacedPad &x = pads[i];
            if (!(side == Front ? x.front : x.back))
                continue;
            const bool lit = marked(nets_.pads, i) || sel.contains({ItemId::Part, x.part});
            p.setPen(Qt::NoPen);
            p.setBrush(lit ? t["selection"] : colour);
            const QRectF r(x.at.x - x.width / 2.0, x.at.y - x.height / 2.0, x.width, x.height);
            if (x.pad->shape == Pad::Rect)
                p.drawRect(r);
            else
                p.drawRoundedRect(r, std::min(x.width, x.height) / 2.0, std::min(x.width, x.height) / 2.0);
        }
    }
    p.setOpacity(1);
    for (std::size_t i = 0; i < b.vias.size(); i++) {
        const Via &v = b.vias[i];
        const bool lit = sel.contains({ItemId::Via, static_cast<int>(i)}) || marked(nets_.vias, i);
        p.setPen(Qt::NoPen);
        p.setBrush(lit ? t["selection"] : t[b.single() ? "pcb_back" : "pcb_edge"]);
        p.drawEllipse(render::to_qt(v.at), v.size / 2.0, v.size / 2.0);
    }
    p.setBrush(t["pcb_hole"]); // the holes go through everything
    for (const PlacedPad &x : preview_ ? placed_pads(b, doc_.store) : pads_)
        if (x.pad->drill)
            p.drawEllipse(render::to_qt(x.at), x.pad->drill / 2.0, x.pad->drill / 2.0);
    for (const Via &v : b.vias)
        p.drawEllipse(render::to_qt(v.at), v.drill / 2.0, v.drill / 2.0);
    for (std::size_t i = 0; i < b.holes.size(); i++) { // for screws: the hole, and where the head goes
        const Hole &h = b.holes[i];
        const bool lit = sel.contains({ItemId::Hole, static_cast<int>(i)});
        p.setPen(Qt::NoPen);
        p.setBrush(t["pcb_hole"]);
        p.drawEllipse(render::to_qt(h.at), h.drill / 2.0, h.drill / 2.0);
        p.setPen(QPen(lit ? t["selection"] : t["pcb_silk"], lit ? 15 : 8, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(render::to_qt(h.at), h.clear / 2.0, h.clear / 2.0);
    }

    // Silkscreen and texts, as the factory prints them; the back seen through the board.
    p.setBrush(Qt::NoBrush);
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const PcbPart &x = b.parts[i];
        const bool chosen = sel.contains({ItemId::Part, static_cast<int>(i)});
        p.setOpacity(x.place.mirror && layer_ == Front && !chosen ? 0.45 : 1.0);
        p.setPen(QPen(chosen ? t["selection"] : t["pcb_silk"], 15, Qt::SolidLine, Qt::RoundCap));
        for (const auto &[a, c] : silk_of(x, doc_.store))
            p.drawLine(render::to_qt(a), render::to_qt(c));
    }
    if (b.single()) { // where the wire jumpers go
        p.setOpacity(1);
        p.setPen(QPen(t["pcb_silk"], 15, Qt::SolidLine, Qt::RoundCap));
        for (const Track &x : b.tracks)
            if (x.layer == Front)
                for (const auto &[a, c] : jumper_dashes(b, x))
                    p.drawLine(render::to_qt(a), render::to_qt(c));
    }
    for (const SilkText &x : silk_texts(b, doc_.store)) {
        const bool chosen = sel.contains({x.kind == SilkText::Own ? ItemId::Note : ItemId::Part, static_cast<int>(x.index)});
        p.setOpacity(x.layer != layer_ && !(b.single() && x.layer == Front) && !chosen ? 0.45 : 1.0);
        p.setPen(QPen(chosen ? t["selection"] : t["pcb_silk"], pen_of(x), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (const auto &[a, c] : strokes_of(x))
            if (a == c)
                p.drawPoint(render::to_qt(a));
            else
                p.drawLine(render::to_qt(a), render::to_qt(c));
    }
    p.setOpacity(1);
    if (grid) // a padlock at the corner of each locked part, on the screen only
        for (const PcbPart &x : b.parts)
            if (x.locked) {
                const Box body = body_of(x, doc_.store);
                const QPointF c(body.left + 40, body.top + 40);
                p.setPen(QPen(t["text"], 10));
                p.setBrush(Qt::NoBrush);
                p.drawArc(QRectF(c.x() - 18, c.y() - 34, 36, 40), 0, 180 * 16);
                p.setPen(Qt::NoPen);
                p.setBrush(t["text"]);
                p.drawRect(QRectF(c.x() - 28, c.y() - 14, 56, 40));
            }
    p.setBrush(Qt::NoBrush);
    if (scale * 60 > 7) { // pad numbers when there is room
        QFont font = p.font();
        font.setPixelSize(55);
        p.setFont(font);
        p.setPen(t["text"]);
        for (const PlacedPad &x : preview_ ? placed_pads(b, doc_.store) : pads_)
            p.drawText(QRectF(x.at.x - 100, x.at.y - 40, 200, 80), Qt::AlignCenter, QString::fromStdString(x.pad->number));
    }
    p.setPen(QPen(t["pcb_edge"], 10));
    p.setBrush(Qt::NoBrush);
    p.drawRect(rect_of(b.outline));
    if (show_missing_ && fresh && !running_) {
        p.setPen(QPen(t["ratsnest"], 8));
        for (const Missing &m : comparison_.missing)
            p.drawLine(render::to_qt(m.a), render::to_qt(m.b));
    }
}

void PcbView::paintEvent(QPaintEvent *) {
    const Theme &t = Theme::current();
    QPainter p(this);
    p.fillRect(rect(), t["background"]);
    draw(p, size(), scale_, offset_, grid_);
    if (tool_ == Route && inside_) {
        const Point at = snapped(to_sheet(mouse_), false);
        const QColor colour = t[layer_ == Front ? "pcb_front" : "pcb_back"];
        p.setOpacity(0.7);
        for (const Track &x : legs_to(at)) {
            p.setPen(QPen(colour, x.width, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(render::to_qt(x.a), render::to_qt(x.b));
        }
        p.setOpacity(1);
        p.setPen(QPen(t["cursor"], 10));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(render::to_qt(at), 60, 60);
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

void PcbView::set_tool(Tool t) {
    if (running_ && t != Select)
        return;
    preview_.reset();
    route_.reset();
    following_ = dragging_ = false;
    tool_ = t;
    setCursor(t == Select ? Qt::ArrowCursor : Qt::CrossCursor);
    show_hover();
    update();
}

void PcbView::cancel() {
    if (tool_ == Route && route_) {
        route_.reset();
        update();
    } else if (tool_ != Select || preview_) {
        set_tool(Select);
    } else {
        doc_.select({});
    }
}

void PcbView::place_module(const std::string &) {
    Q_EMIT refused("Parts come from the schematic: put them there, then PCB > Update from the schematic");
}

void PcbView::show_missing(bool on) {
    show_missing_ = on;
    update();
}

void PcbView::switch_layer() {
    if (running_)
        return;
    if (tool_ == Route && route_) {
        Pcb b = doc_.pcb();
        const bool there = std::any_of(b.vias.begin(), b.vias.end(), [&](const Via &v) { return v.at == *route_; });
        const bool pad = std::any_of(pads_.begin(), pads_.end(), [&](const PlacedPad &x) {
            return x.pad->drill && x.at == *route_;
        });
        if (!there && !pad) {
            back_.push_back({*route_, layer_});
            b.vias.push_back({*route_, b.rules.via, b.rules.via_drill});
            const Point keep = *route_;
            doc_.commit(std::move(b), doc_.selection());
            route_ = keep;
        }
    }
    layer_ = layer_ == Front ? Back : Front;
    show_hover();
    update();
}

void PcbView::flip_corner() {
    diagonal_first_ = !diagonal_first_;
    update();
}

void PcbView::start_move() {
    if (doc_.selection().empty() || running_)
        return;
    if (all_locked()) {
        Q_EMIT refused("Locked: press Ctrl+L to unlock it first");
        return;
    }
    drag_from_ = to_sheet(mouse_);
    following_ = true;
}

void PcbView::transform(bool mirror) {
    if (running_)
        return;
    if (all_locked()) {
        Q_EMIT refused("Locked: press Ctrl+L to unlock it first");
        return;
    }
    Pcb b = doc_.pcb();
    bool any = false;
    for (const ItemId &id : doc_.selection())
        if (id.kind == ItemId::Part && b.parts[static_cast<std::size_t>(id.index)].locked) {
            continue;
        } else if (id.kind == ItemId::Part) {
            Placement &at = b.parts[static_cast<std::size_t>(id.index)].place;
            const Box before = body_of(b.parts[static_cast<std::size_t>(id.index)], doc_.store);
            if (mirror) // to the other side
                at.mirror = !at.mirror;
            else
                at.rotation = (at.rotation + (at.mirror ? 3 : 1)) & 3;
            // The part keeps its middle, on the grid.
            const Box after = body_of(b.parts[static_cast<std::size_t>(id.index)], doc_.store);
            auto one = [](int v) { return static_cast<int>(std::lround(v / double(kGridStep))) * kGridStep; };
            at.at = at.at + Point{one((before.left + before.right - after.left - after.right) / 2),
                                  one((before.top + before.bottom - after.top - after.bottom) / 2)};
            any = true;
        } else if (id.kind == ItemId::Note) {
            PcbText &x = b.texts[static_cast<std::size_t>(id.index)];
            if (mirror)
                x.layer = x.layer == Front ? Back : Front;
            else
                x.rotation = (x.rotation + (x.layer == Back ? 3 : 1)) & 3;
            any = true;
        }
    if (any)
        doc_.commit(std::move(b), doc_.selection());
}

Selection PcbView::everything() const {
    Selection s;
    const Pcb &b = doc_.pcb();
    for (std::size_t i = 0; i < b.parts.size(); i++)
        s.insert({ItemId::Part, static_cast<int>(i)});
    for (std::size_t i = 0; i < b.tracks.size(); i++)
        s.insert({ItemId::Wire, static_cast<int>(i)});
    for (std::size_t i = 0; i < b.vias.size(); i++)
        s.insert({ItemId::Via, static_cast<int>(i)});
    for (std::size_t i = 0; i < b.holes.size(); i++)
        s.insert({ItemId::Hole, static_cast<int>(i)});
    for (std::size_t i = 0; i < b.texts.size(); i++)
        s.insert({ItemId::Note, static_cast<int>(i)});
    return s;
}

void PcbView::update_from_sheet() {
    if (running_)
        return;
    Pcb b = with_sheet(doc_.project().schematic, doc_.pcb(), doc_.store);
    if (b.parts.size() == doc_.pcb().parts.size())
        Q_EMIT refused("Every part of the schematic is on the board already; values follow the schematic");
    doc_.commit(std::move(b));
}

void PcbView::autoroute() {
    if (running_)
        return;
    Pcb b = doc_.pcb();
    Routed r = route_with_progress(b);
    if (b.single() && !b.jumpers && !r.failed.empty()) {
        QStringList left;
        for (const Missing &m : r.failed)
            if (const QString n = QString::fromStdString(m.net); !left.contains(n))
                left << n;
        const int nets = static_cast<int>(left.size());
        if (nets > 12)
            left = left.mid(0, 12) << QString("and %1 more").arg(nets - 12);
        QMessageBox ask(QMessageBox::Question, "Route on one layer",
                        QString("In this time the router found no way for %1 of the connections on one layer, of the nets %2.\n\n"
                                "Wire jumpers can take them over the other tracks. Moving parts apart may help too.")
                            .arg(r.failed.size())
                            .arg(left.join(", ")),
                        QMessageBox::NoButton, this);
        const QPushButton *yes = ask.addButton("Use wire jumpers", QMessageBox::AcceptRole);
        ask.addButton("Leave them", QMessageBox::RejectRole);
        ask.exec();
        if (ask.clickedButton() == yes) {
            b.jumpers = true;
            const int made = r.made;
            r = route_with_progress(b);
            r.made += made;
        }
    }
    if (r.made == 0 && r.failed.empty()) {
        Q_EMIT refused("Nothing to route: the board has every connection of the schematic");
        return;
    }
    doc_.commit(std::move(b));
    QString text = QString("Routed %1 connections").arg(r.made);
    if (!r.failed.empty()) {
        std::set<std::string> nets;
        for (const Missing &m : r.failed)
            nets.insert(m.net);
        QStringList names;
        for (const std::string &n : nets)
            names << QString::fromStdString(n);
        text += QString("; no way found for %1 (%2): move parts apart and route again").arg(r.failed.size()).arg(names.join(", "));
    }
    Q_EMIT refused(text);
}

void PcbView::add_note() {
    if (running_ || !doc_.project().has_pcb)
        return;
    bool ok = false;
    const QString text = QInputDialog::getText(this, "Text on the silkscreen", "Text:", QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || text.isEmpty())
        return;
    Pcb b = doc_.pcb();
    const QPointF at = inside_ ? to_sheet(mouse_) : render::to_qt({(b.outline.left + b.outline.right) / 2, (b.outline.top + b.outline.bottom) / 2});
    auto one = [](double v) { return static_cast<int>(std::lround(v / kGridStep)) * kGridStep; };
    b.texts.push_back({text.toStdString(), {one(at.x()), one(at.y())}, 120, 0, layer_});
    const int index = static_cast<int>(b.texts.size()) - 1;
    doc_.commit(std::move(b), {{ItemId::Note, index}});
}

void PcbView::add_zone() {
    if (running_)
        return;
    std::set<std::string> names;
    for (const auto &[pin, net] : extract_netlist(doc_.project().schematic, doc_.store).pin_nets)
        if (!net.empty())
            names.insert(net);
    QStringList nets;
    for (const char *first : {"GND", "VSS", "0V"}) // a ground plane is what is usually wanted
        if (names.erase(first))
            nets << first;
    for (const std::string &n : names)
        nets << QString::fromStdString(n);
    if (nets.isEmpty()) {
        Q_EMIT refused("The schematic has no nets for a copper plane");
        return;
    }
    bool ok = false;
    const QString net = QInputDialog::getItem(this, "Copper plane", "Net of the plane:", nets, 0, true, &ok);
    if (!ok || net.isEmpty())
        return;
    const QString side = doc_.pcb().single() ? QString("Back")
                                             : QInputDialog::getItem(this, "Copper plane", "Side of the board:", {"Back", "Front"}, 0, false, &ok);
    if (!ok)
        return;
    Pcb b = doc_.pcb();
    const Layer layer = side == "Front" ? Front : Back;
    std::erase_if(b.zones, [&](const Zone &z) { return z.layer == layer; }); // one plane on each side
    b.zones.push_back({net.toStdString(), layer});
    doc_.commit(std::move(b));
}

// The router runs on its own thread. A board that takes longer than half a second shows a window with how far it
// got, and Stop, which keeps the board that had the most connections so far. Until then the window takes no input.
// With `room` it may move the parts, and tells there what it did.
Routed PcbView::route_with_progress(Pcb &b, std::vector<std::string> only, RoomMade *room) {
    const Schematic sheet = doc_.project().schematic;
    std::atomic<bool> stop = false, done = false;
    std::mutex lock;
    RouteProgress now;
    RoomProgress placing;
    Routed result;
    std::exception_ptr error;
    RouteControl control;
    control.stop = &stop;
    control.seconds = only.empty() ? b.route_seconds : std::min(b.route_seconds, 20);
    control.only = std::move(only);
    control.progress = [&](const RouteProgress &p) {
        const std::lock_guard hold(lock);
        now = p;
    };
    std::thread worker([&] {
        try {
            if (room) {
                *room = make_room(sheet, b, doc_.store, control, [&](const RoomProgress &p) {
                    const std::lock_guard hold(lock);
                    placing = p;
                });
                result = room->routed;
            } else {
                result = theseus::autoroute(sheet, b, doc_.store, control);
            }
        } catch (...) {
            error = std::current_exception();
        }
        done = true;
    });
    QElapsedTimer waited;
    waited.start();
    while (!done && waited.elapsed() < 500) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!done) {
        QProgressDialog dialog("Routing...", "Stop", 0, 1, this);
        dialog.setWindowTitle("Route the missing connections");
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.setMinimumDuration(0);
        dialog.setAutoClose(false);
        dialog.setAutoReset(false);
        connect(&dialog, &QProgressDialog::canceled, &dialog, [&] { stop = true; });
        QTimer timer;
        connect(&timer, &QTimer::timeout, &dialog, [&] {
            if (done) {
                dialog.done(QDialog::Accepted);
                return;
            }
            RouteProgress p;
            RoomProgress q;
            {
                const std::lock_guard hold(lock);
                p = now;
                q = placing;
            }
            if (room) {
                dialog.setMaximum(static_cast<int>(control.seconds * 10));
                dialog.setValue(std::min(static_cast<int>(waited.elapsed() / 100), dialog.maximum() - 1));
                dialog.setLabelText(stop          ? QString("Stopping: keeping the best board so far...")
                                    : q.finishing ? QString("Routing the best placement: %1 connections left so far").arg(q.left)
                                                  : QString("%1 placements tried, %2 better; the best leaves %3 connections")
                                                        .arg(q.tries).arg(q.better).arg(q.left));
                return;
            }
            dialog.setMaximum(std::max(p.total, 1));
            dialog.setValue(std::min(p.laid, std::max(p.total, 1)));
            QString text = stop ? QString("Stopping: keeping the most connections so far...")
                           : p.improving ? QString("Shorter tracks, round %1: %2 of %3 connections tried, %4 shorter so far")
                                               .arg(p.round).arg(p.laid).arg(p.total).arg(p.better)
                                : p.fewer_vias ? QString("Fewer vias: %1 of %2 connections laid").arg(p.laid).arg(p.total)
                                               : QString("Round %1: %2 of %3 connections laid, %4 taken up to make room")
                                                     .arg(p.round).arg(p.laid).arg(p.total).arg(p.taken_up);
            dialog.setLabelText(text);
        });
        timer.start(100);
        dialog.exec();
        if (!done) // closed by its window frame: the same as Stop
            stop = true;
        window()->activateWindow(); // the keys go to the board again
        setFocus();
    }
    worker.join();
    if (error)
        std::rethrow_exception(error);
    if (stop)
        Q_EMIT refused("Stopped");
    return result;
}

void PcbView::route_and_move() {
    if (running_ || doc_.pcb().parts.empty())
        return;
    Pcb b = doc_.pcb();
    RoomMade room;
    const Routed r = route_with_progress(b, {}, &room);
    if (r.made == 0) {
        Q_EMIT refused("Nothing was routed; the board stays as it was");
        return;
    }
    doc_.commit(std::move(b));
    Q_EMIT refused(QString("Routed %1 connections, %2 left (%3 where the parts were), and moved %4 parts")
                       .arg(r.made).arg(r.failed.size()).arg(room.left_before).arg(room.moved));
}

void PcbView::unroute() {
    if (running_ || (doc_.pcb().tracks.empty() && doc_.pcb().vias.empty()))
        return;
    Pcb b = doc_.pcb();
    const std::size_t tracks = b.tracks.size(), vias = b.vias.size();
    b.tracks.clear();
    b.vias.clear();
    doc_.commit(std::move(b));
    Q_EMIT refused(QString("Removed %1 tracks and %2 vias").arg(tracks).arg(vias));
}

void PcbView::remove_zones() {
    if (running_ || doc_.pcb().zones.empty())
        return;
    Pcb b = doc_.pcb();
    b.zones.clear();
    doc_.commit(std::move(b));
}

std::vector<std::string> PcbView::selected_nets() const {
    std::set<std::string> out;
    for (const ItemId &id : doc_.selection())
        if (id.kind == ItemId::Wire || id.kind == ItemId::Via) {
            const auto &list = id.kind == ItemId::Wire ? nets_.tracks : nets_.vias;
            if (const auto i = static_cast<std::size_t>(id.index); i < list.size() && !list[i].empty())
                out.insert(list[i]);
        }
    return {out.begin(), out.end()};
}

Selection PcbView::extended(Extent extent) const {
    const Pcb &b = doc_.pcb();
    Selection out;
    auto take = [&](const std::vector<std::size_t> &list, ItemId::Kind kind) {
        for (std::size_t i : list)
            out.insert({kind, static_cast<int>(i)});
    };
    const std::vector<std::string> nets = selected_nets();
    auto wanted = [&](const std::string &net) { return std::find(nets.begin(), nets.end(), net) != nets.end(); };
    if (extent == Nets)
        for (const auto &[list, kind] : {std::pair{&nets_.tracks, ItemId::Wire}, {&nets_.vias, ItemId::Via}})
            for (std::size_t i = 0; i < list->size(); i++)
                if (wanted((*list)[i]))
                    out.insert({kind, static_cast<int>(i)});
    const Runs runs(b, pads_);
    for (const ItemId &id : doc_.selection()) {
        if (id.kind != ItemId::Wire && id.kind != ItemId::Via)
            continue;
        const bool via = id.kind == ItemId::Via;
        out.insert(id);
        if (extent == Tracks) {
            const Runs::Run r = runs.of(via, static_cast<std::size_t>(id.index));
            take(r.tracks, ItemId::Wire), take(r.vias, ItemId::Via);
        } else if (!out.contains(id) || nets.empty()) { // copper of no net of the schematic: what touches it
            const Linked l = linked_copper(b, via, static_cast<std::size_t>(id.index));
            take(l.tracks, ItemId::Wire), take(l.vias, ItemId::Via);
        }
    }
    return out;
}

void PcbView::select_net() {
    const Pcb &b = doc_.pcb();
    Selection sel = extended(Nets);
    std::string net;
    if (const std::vector<std::string> nets = selected_nets(); nets.size() == 1)
        net = nets.front();
    if (sel.empty() && !marked_.empty()) { // under the mouse
        net = marked_;
        for (std::size_t i = 0; i < b.tracks.size() && i < nets_.tracks.size(); i++)
            if (nets_.tracks[i] == net)
                sel.insert({ItemId::Wire, static_cast<int>(i)});
        for (std::size_t i = 0; i < b.vias.size() && i < nets_.vias.size(); i++)
            if (nets_.vias[i] == net)
                sel.insert({ItemId::Via, static_cast<int>(i)});
    }
    if (sel.empty()) {
        Q_EMIT refused("Select a track or via, or point at copper, to select its net");
        return;
    }
    doc_.select(sel);
    Q_EMIT refused(QString("%1 segments and vias of net %2").arg(sel.size()).arg(net.empty() ? QString("(none)") : QString::fromStdString(net)));
}

void PcbView::select_tracks() {
    const Selection sel = extended(Tracks);
    if (sel.empty()) {
        Q_EMIT refused("Select a segment or a via first");
        return;
    }
    double length = 0;
    for (const ItemId &id : sel)
        if (id.kind == ItemId::Wire) {
            const Track &t = doc_.pcb().tracks[static_cast<std::size_t>(id.index)];
            length += std::hypot(t.b.x - t.a.x, t.b.y - t.a.y);
        }
    doc_.select(sel);
    Q_EMIT refused(QString("%1 segments and vias, %2 long").arg(sel.size()).arg(mm(static_cast<int>(length))));
}

namespace {

void take_away(Pcb &b, const Selection &sel) {
    std::vector<Track> tracks;
    std::vector<Via> vias;
    for (std::size_t i = 0; i < b.tracks.size(); i++)
        if (!sel.contains({ItemId::Wire, static_cast<int>(i)}))
            tracks.push_back(b.tracks[i]);
    for (std::size_t i = 0; i < b.vias.size(); i++)
        if (!sel.contains({ItemId::Via, static_cast<int>(i)}))
            vias.push_back(b.vias[i]);
    b.tracks = std::move(tracks);
    b.vias = std::move(vias);
}

} // namespace

void PcbView::remove_tracks(Extent extent) {
    const Selection sel = extended(extent);
    if (running_ || sel.empty())
        return;
    Pcb b = doc_.pcb();
    take_away(b, sel);
    doc_.commit(std::move(b));
    Q_EMIT refused(QString("Removed %1 segments and vias").arg(sel.size()));
}

void PcbView::reroute(Extent extent) {
    const Selection sel = extended(extent);
    const std::vector<std::string> nets = selected_nets();
    if (running_ || sel.empty())
        return;
    if (nets.empty()) {
        Q_EMIT refused("This copper has no net of the schematic to route it for");
        return;
    }
    Pcb b = doc_.pcb();
    const double before = copper_length(b);
    take_away(b, sel);
    const Routed r = route_with_progress(b, nets);
    if (!r.failed.empty()) {
        Q_EMIT refused(QString("No other way found for %1; the track stays as it was").arg(QString::fromStdString(r.failed.front().net)));
        return;
    }
    const double gain = (before - copper_length(b)) / 100;
    const QString vias = QString("(a via counts as %1 mm)").arg(via_length(b) / 100, 0, 'f', 1);
    doc_.commit(std::move(b));
    Q_EMIT refused(gain > 0.5    ? QString("Routed again, %1 mm shorter %2").arg(gain, 0, 'f', 1).arg(vias)
                   : gain < -0.5 ? QString("Routed again, %1 mm longer %2").arg(-gain, 0, 'f', 1).arg(vias)
                                 : QString("Routed again: this is the shortest way the router finds here"));
}

bool PcbView::all_locked() const {
    bool any = false;
    for (const ItemId &id : doc_.selection()) {
        if (id.kind != ItemId::Part || !doc_.pcb().parts[static_cast<std::size_t>(id.index)].locked)
            return false;
        any = true;
    }
    return any;
}

void PcbView::lock_parts() {
    if (running_)
        return;
    Pcb b = doc_.pcb();
    std::vector<std::size_t> chosen;
    for (const ItemId &id : doc_.selection())
        if (id.kind == ItemId::Part)
            chosen.push_back(static_cast<std::size_t>(id.index));
    if (chosen.empty()) {
        Q_EMIT refused("Select the parts to lock or unlock first");
        return;
    }
    // All locked: they come free; otherwise all get locked.
    const bool lock = std::any_of(chosen.begin(), chosen.end(), [&](std::size_t i) { return !b.parts[i].locked; });
    for (const std::size_t i : chosen)
        b.parts[i].locked = lock;
    doc_.commit(std::move(b), doc_.selection());
    Q_EMIT refused(QString("%1 %2 part%3").arg(lock ? "Locked" : "Unlocked").arg(chosen.size()).arg(chosen.size() == 1 ? "" : "s"));
}

// Arranging runs on its own thread, with a window that tells how long it still takes and a Stop that keeps the
// best arrangement so far.
void PcbView::arrange() {
    if (running_ || doc_.pcb().parts.empty())
        return;
    const Schematic sheet = doc_.project().schematic;
    Pcb b = doc_.pcb();
    constexpr double kSeconds = 20;
    std::atomic<bool> stop = false, done = false;
    Arranged result;
    std::exception_ptr error;
    std::thread worker([&] {
        try {
            result = arrange_parts(sheet, b, doc_.store, kSeconds, 254, &stop);
        } catch (...) {
            error = std::current_exception();
        }
        done = true;
    });
    QProgressDialog dialog("Arranging the parts...", "Stop", 0, static_cast<int>(kSeconds * 10), this);
    dialog.setWindowTitle("Arrange the parts");
    dialog.setWindowModality(Qt::ApplicationModal);
    dialog.setMinimumDuration(300);
    dialog.setAutoClose(false);
    dialog.setAutoReset(false);
    connect(&dialog, &QProgressDialog::canceled, &dialog, [&] { stop = true; });
    QElapsedTimer waited;
    waited.start();
    QTimer timer;
    connect(&timer, &QTimer::timeout, &dialog, [&] {
        if (done) {
            dialog.done(QDialog::Accepted);
            return;
        }
        dialog.setValue(std::min(static_cast<int>(waited.elapsed() / 100), dialog.maximum()));
    });
    timer.start(100);
    dialog.exec();
    if (!done)
        stop = true;
    worker.join();
    window()->activateWindow();
    setFocus();
    if (error) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception &e) {
            QMessageBox::information(this, "Arrange the parts", QString::fromStdString(e.what()));
            return;
        }
    }
    const bool had = !doc_.pcb().tracks.empty() || !doc_.pcb().vias.empty();
    doc_.commit(std::move(b));
    QString text = QString("Arranged the parts: connections of %1 mm, were %2 mm").arg(result.after, 0, 'f', 0).arg(result.before, 0, 'f', 0);
    if (had)
        text += "; the tracks and vias went, as the pads moved";
    Q_EMIT refused(text);
}

void PcbView::edit_route_time() {
    if (running_)
        return;
    bool ok = false;
    const int s = QInputDialog::getInt(this, "Router time",
                                       "Seconds the router may take. Once every connection is laid, the time left goes to\n"
                                       "laying them again shorter and with fewer vias; Stop keeps the best board so far.",
                                       doc_.pcb().route_seconds, 1, 3600, 10, &ok);
    if (!ok || s == doc_.pcb().route_seconds)
        return;
    Pcb b = doc_.pcb();
    b.route_seconds = s;
    doc_.commit(std::move(b));
}

void PcbView::edit_classes() {
    if (running_)
        return;
    std::set<std::string> names;
    try {
        for (const auto &[pin, net] : extract_netlist(doc_.project().schematic, doc_.store).pin_nets)
            if (!net.empty())
                names.insert(net);
    } catch (const std::exception &) {
    }
    Rules r = doc_.pcb().rules;
    if (!edit_net_classes(this, r, {names.begin(), names.end()}))
        return;
    Pcb b = doc_.pcb();
    b.rules = r;
    doc_.commit(std::move(b), doc_.selection());
}

void PcbView::fit_outline() {
    if (running_)
        return;
    Pcb b = doc_.pcb();
    b.outline = {INT_MAX, INT_MAX, INT_MIN, INT_MIN};
    auto take = [&](Box x) {
        b.outline = {std::min(b.outline.left, x.left), std::min(b.outline.top, x.top), std::max(b.outline.right, x.right),
                     std::max(b.outline.bottom, x.bottom)};
    };
    for (const PcbPart &x : b.parts)
        take(body_of(x, doc_.store));
    for (const Track &x : b.tracks)
        take({std::min(x.a.x, x.b.x), std::min(x.a.y, x.b.y), std::max(x.a.x, x.b.x), std::max(x.a.y, x.b.y)});
    for (const Hole &h : b.holes) // with the heads of the screws
        take(keepout_of(h));
    if (b.outline.left > b.outline.right)
        return;
    auto down = [](int v) { return static_cast<int>(std::floor(v / double(kGridStep))) * kGridStep; };
    auto up = [](int v) { return static_cast<int>(std::ceil(v / double(kGridStep))) * kGridStep; };
    b.outline = {down(b.outline.left - 200), down(b.outline.top - 200), up(b.outline.right + 200), up(b.outline.bottom + 200)};
    doc_.commit(std::move(b), doc_.selection());
}

// ---------------------------------------------------------------- tracks

Point PcbView::snapped(QPointF at, bool free) const {
    const double reach = std::max(60.0, 8 / scale_);
    std::optional<Point> best;
    double nearest = reach;
    auto offer = [&](Point p) {
        if (const double d = apart(render::to_qt(p), at); d < nearest)
            nearest = d, best = p;
    };
    for (const PlacedPad &x : pads_)
        if (layer_ == Front ? x.front : x.back)
            offer(x.at);
    for (const Track &x : doc_.pcb().tracks)
        if (x.layer == layer_)
            offer(x.a), offer(x.b);
    for (const Via &v : doc_.pcb().vias)
        offer(v.at);
    if (best)
        return *best;
    if (free)
        return {static_cast<int>(std::lround(at.x())), static_cast<int>(std::lround(at.y()))};
    auto one = [](double v) { return static_cast<int>(std::lround(v / kGridStep)) * kGridStep; };
    return {one(at.x()), one(at.y())};
}

// Straight on, then at 45 degrees, or the other way round.
std::vector<Track> PcbView::leg(Point to) const {
    const Point a = *route_;
    const int dx = to.x - a.x, dy = to.y - a.y, m = std::min(std::abs(dx), std::abs(dy));
    const int sx = (dx > 0) - (dx < 0), sy = (dy > 0) - (dy < 0);
    if (doc_.pcb().single() && layer_ == Front && to != a) // a wire jumper
        return {{a, to, kJumper, Front}};
    const Point corner = diagonal_first_ ? Point{a.x + sx * m, a.y + sy * m} : Point{to.x - sx * m, to.y - sy * m};
    const int width = track_width();
    std::vector<Track> out;
    for (auto [from, end] : {std::pair{a, corner}, std::pair{corner, to}})
        if (from != end)
            out.push_back({from, end, width, layer_});
    return out;
}

const Wayfinder *PcbView::finder() const {
    if (!finder_ && doc_.project().has_pcb && error_.isEmpty())
        try {
            finder_ = std::make_unique<Wayfinder>(doc_.pcb(), doc_.store, extract_netlist(doc_.project().schematic, doc_.store));
        } catch (const std::exception &) {
        }
    return finder_.get();
}

// Walk around: when the leg would come too close to the copper of another net, a way around it on the same side,
// unless that is much longer; then the leg, which shoves the others aside. Ctrl keeps the leg.
std::vector<Track> PcbView::legs_to(Point to) const {
    if (!route_)
        return {};
    const bool ctrl = QGuiApplication::keyboardModifiers() & Qt::ControlModifier;
    if (walked_ && walked_->first == to && !ctrl)
        return walked_->second;
    std::vector<Track> out = leg(to);
    if (ctrl || out.empty() || !error_.isEmpty() || (doc_.pcb().single() && layer_ == Front))
        return out;
    if (!clearance_)
        clearance_ = std::make_unique<Clearance>(doc_.pcb(), doc_.store, intended_);
    const bool clear = std::all_of(out.begin(), out.end(), [&](const Track &t) {
        return clearance_->fits_track(t.a, t.b, t.width, t.layer, route_net_);
    });
    if (!clear)
        if (const Wayfinder *f = finder()) {
            double straight = 0, around = 0;
            for (const Track &t : out)
                straight += std::hypot(double(t.b.x - t.a.x), double(t.b.y - t.a.y));
            if (const auto way = f->find(*route_, to, layer_, route_net_, false, 600)) {
                for (const Track &t : way->tracks)
                    around += std::hypot(double(t.b.x - t.a.x), double(t.b.y - t.a.y));
                if (around <= 2 * straight + 500)
                    out = way->tracks;
            }
        }
    walked_ = {to, out};
    return out;
}

void PcbView::tidy() {
    if (running_ || doc_.pcb().tracks.empty())
        return;
    Pcb b = doc_.pcb();
    int gone = 0;
    try {
        const Schematic &s = doc_.project().schematic;
        gone = pull_tight(b, doc_.store, extract_netlist(s, doc_.store));
        // Through a copper plane a run can seem to join what it does not: nothing that was joined comes apart.
        if (compare(s, b, doc_.store).missing.size() > comparison_.missing.size())
            gone = 0;
    } catch (const std::exception &e) {
        Q_EMIT refused(QString::fromStdString(e.what()));
        return;
    }
    if (gone <= 0) {
        Q_EMIT refused("The tracks are as tight as they go");
        return;
    }
    doc_.commit(std::move(b));
    Q_EMIT refused(QString("Pulled the tracks tight: %1 fewer pieces").arg(gone));
}

void PcbView::finish_track() {
    if (running_ || tool_ != Route || !route_) {
        Q_EMIT refused("Start a track first: End finishes it to the nearest pad of its net");
        return;
    }
    const Wayfinder *f = finder();
    std::optional<Wayfinder::Way> way;
    if (f)
        try {
            way = theseus::finish_track(doc_.pcb(), doc_.store, extract_netlist(doc_.project().schematic, doc_.store), *f,
                                        *route_, layer_, route_net_);
        } catch (const std::exception &) {
        }
    if (!way) {
        Q_EMIT refused(route_net_.empty() ? QString("This track has no net to finish it to")
                                          : "No way found to a pad of " + QString::fromStdString(route_net_) + " that it does not reach yet");
        return;
    }
    Pcb b = doc_.pcb();
    b.tracks.insert(b.tracks.end(), way->tracks.begin(), way->tracks.end());
    b.vias.insert(b.vias.end(), way->vias.begin(), way->vias.end());
    if (!way->tracks.empty())
        layer_ = way->tracks.back().layer;
    doc_.commit(std::move(b));
    route_.reset();
    show_hover();
}

void PcbView::click_route(Point at) {
    if (!route_) {
        route_ = at;
        route_net_ = net_at(at);
        width_.reset();
        back_.clear();
        show_hover();
        return;
    }
    if (at == *route_)
        return;
    back_.push_back({*route_, layer_});
    Pcb b = doc_.pcb();
    const std::vector<Track> legs = legs_to(at);
    const std::vector<Track> straight = leg(at);
    const bool around = !std::equal(legs.begin(), legs.end(), straight.begin(), straight.end(), [](const Track &x, const Track &y) {
        return x.a == y.a && x.b == y.b && x.layer == y.layer;
    }); // clear already
    // The other nets make way, unless Ctrl is held or they cannot.
    const bool jumper = b.single() && layer_ == Front;
    if (jumper || around || (QGuiApplication::keyboardModifiers() & Qt::ControlModifier) ||
        !shove_route(b, doc_.store, nets_, legs, route_net_, kGridStep))
        b.tracks.insert(b.tracks.end(), legs.begin(), legs.end());
    // Ends on a pad, or on copper that was there already.
    const bool ends = std::any_of(pads_.begin(), pads_.end(), [&](const PlacedPad &x) { return x.at == at; }) ||
                      std::any_of(doc_.pcb().tracks.begin(), doc_.pcb().tracks.end(),
                                  [&](const Track &x) { return x.layer == layer_ && (x.a == at || x.b == at); }) ||
                      std::any_of(doc_.pcb().vias.begin(), doc_.pcb().vias.end(), [&](const Via &v) { return v.at == at; });
    if (jumper) { // its other hole; from there the track goes on
        if (std::none_of(b.vias.begin(), b.vias.end(), [&](const Via &v) { return v.at == at; }))
            b.vias.push_back({at, b.rules.via, b.rules.via_drill});
        layer_ = Back;
    }
    doc_.commit(std::move(b));
    route_ = ends ? std::nullopt : std::optional<Point>(at);
    if (!route_)
        back_.clear();
    show_hover();
}

Box PcbView::selection_box() const {
    const Pcb &b = doc_.pcb();
    std::optional<Box> out;
    auto add = [&](Point p) {
        if (!out)
            out = Box::around(p);
        out->include(p);
    };
    for (const ItemId &i : doc_.selection()) {
        const auto at = std::size_t(i.index);
        if (i.kind == ItemId::Part && at < b.parts.size()) {
            const Box x = body_of(b.parts[at], doc_.store);
            add({x.left, x.top});
            add({x.right, x.bottom});
        } else if (i.kind == ItemId::Wire && at < b.tracks.size()) {
            add(b.tracks[at].a);
            add(b.tracks[at].b);
        } else if (i.kind == ItemId::Via && at < b.vias.size()) {
            add(b.vias[at].at);
        } else if (i.kind == ItemId::Hole && at < b.holes.size()) {
            const Box x = keepout_of(b.holes[at]);
            add({x.left, x.top});
            add({x.right, x.bottom});
        } else if (i.kind == ItemId::Note && at < b.texts.size()) {
            const Box x = box_of(b.texts[at]);
            add({x.left, x.top});
            add({x.right, x.bottom});
        }
    }
    return out.value_or(content());
}

void PcbView::place_via() {
    if (running_)
        return;
    if (drawing()) {
        switch_layer();
        return;
    }
    Pcb b = doc_.pcb();
    const Point at = snapped(to_sheet(mouse_), false);
    if (std::any_of(b.vias.begin(), b.vias.end(), [&](const Via &v) { return v.at == at; }))
        return;
    b.vias.push_back({at, b.rules.via, b.rules.via_drill});
    doc_.commit(std::move(b), {{ItemId::Via, int(doc_.pcb().vias.size())}});
}

void PcbView::place_hole() {
    if (running_ || drawing())
        return;
    Pcb b = doc_.pcb();
    const Point at = snapped(to_sheet(mouse_), false);
    Hole h = b.holes.empty() ? Hole{} : b.holes.back();
    h.at = at;
    if (std::any_of(b.holes.begin(), b.holes.end(), [&](const Hole &x) { return x.at == at; }))
        return;
    b.holes.push_back(h);
    doc_.commit(std::move(b), {{ItemId::Hole, int(doc_.pcb().holes.size())}});
}

bool PcbView::drawing() const {
    return tool_ == Route && route_;
}

void PcbView::finish_here() {
    if (!drawing())
        return;
    click_route(snapped(to_sheet(mouse_), false));
    route_.reset();
    back_.clear();
    show_hover();
    update();
}

void PcbView::take_back() {
    if (!drawing())
        return;
    if (back_.empty()) { // nothing laid yet
        route_.reset();
    } else {
        const Step last = back_.back();
        back_.pop_back();
        doc_.undo();
        route_ = last.at;
        layer_ = last.layer;
    }
    show_hover();
    update();
}

void PcbView::set_side(Layer side) {
    if (side != layer_)
        switch_layer();
}

int PcbView::track_width() const {
    return width_ ? *width_ : doc_.pcb().rules.track_of(route_net_);
}

void PcbView::step_width(int steps) {
    if (!drawing())
        return;
    // In 0.01 mm. Never narrower than the rules allow.
    static constexpr int kWidths[] = {15, 20, 25, 30, 40, 50, 65, 80, 100, 130, 150, 200, 250};
    const int now = track_width(), least = doc_.pcb().rules.track;
    int i = 0;
    while (i + 1 < static_cast<int>(std::size(kWidths)) && kWidths[i] < now)
        i++;
    if (steps < 0 && kWidths[i] >= now)
        i = std::max(0, i - 1);
    else if (steps > 0)
        i = std::min(static_cast<int>(std::size(kWidths)) - 1, kWidths[i] > now ? i : i + 1);
    width_ = std::max(kWidths[i], least);
    walked_.reset();
    show_hover();
    update();
}

// ---------------------------------------------------------------- selecting and moving

std::optional<ItemId> PcbView::item_at(QPointF at) const {
    const Pcb &b = doc_.pcb();
    const double slack = 4 / scale_;
    for (std::size_t i = b.vias.size(); i-- > 0;)
        if (apart(render::to_qt(b.vias[i].at), at) < b.vias[i].size / 2.0 + slack)
            return ItemId{ItemId::Via, static_cast<int>(i)};
    for (std::size_t i = b.holes.size(); i-- > 0;)
        if (apart(render::to_qt(b.holes[i].at), at) < b.holes[i].clear / 2.0 + slack)
            return ItemId{ItemId::Hole, static_cast<int>(i)};
    for (const Layer side : {layer_, layer_ == Front ? Back : Front})
        for (std::size_t i = b.tracks.size(); i-- > 0;)
            if (b.tracks[i].layer == side && to_line(at, b.tracks[i].a, b.tracks[i].b) < b.tracks[i].width / 2.0 + slack)
                return ItemId{ItemId::Wire, static_cast<int>(i)};
    for (std::size_t i = b.texts.size(); i-- > 0;)
        if (rect_of(box_of(b.texts[i])).contains(at))
            return ItemId{ItemId::Note, static_cast<int>(i)};
    // Parts on the side that is worked on win.
    std::optional<ItemId> other;
    for (std::size_t i = b.parts.size(); i-- > 0;)
        if (rect_of(body_of(b.parts[i], doc_.store)).contains(at)) {
            const ItemId id{ItemId::Part, static_cast<int>(i)};
            if (b.parts[i].place.mirror == (layer_ == Back))
                return id;
            other = other ? other : id;
        }
    return other;
}

// The cursor over the sides `edge` of the board: arrows across a side, or along the diagonal at a corner.
Qt::CursorShape PcbView::edge_cursor(int edge) {
    switch (edge) {
    case Left | Top:
    case Right | Bottom:
        return Qt::SizeFDiagCursor;
    case Right | Top:
    case Left | Bottom:
        return Qt::SizeBDiagCursor;
    case Left:
    case Right:
        return Qt::SizeHorCursor;
    case Top:
    case Bottom:
        return Qt::SizeVerCursor;
    default:
        return Qt::ArrowCursor;
    }
}

int PcbView::edge_at(QPointF at) const {
    const Box &o = doc_.pcb().outline;
    const double near = 5 / scale_;
    const bool across = at.y() > o.top - near && at.y() < o.bottom + near, along = at.x() > o.left - near && at.x() < o.right + near;
    int out = None;
    if (across && std::abs(at.x() - o.left) < near)
        out |= Left;
    else if (across && std::abs(at.x() - o.right) < near)
        out |= Right;
    if (along && std::abs(at.y() - o.top) < near)
        out |= Top;
    else if (along && std::abs(at.y() - o.bottom) < near)
        out |= Bottom;
    return out;
}

const Part *PcbView::part_at(QPointF at) const {
    const auto hit = item_at(at);
    return hit && hit->kind == ItemId::Part ? &doc_.pcb().parts[static_cast<std::size_t>(hit->index)] : nullptr;
}

void PcbView::move_to(QPointF at) {
    Pcb b = doc_.pcb();
    auto one = [](double v) { return static_cast<int>(std::lround(v / kGridStep)) * kGridStep; };
    const Point by{one(at.x() - drag_from_.x()), one(at.y() - drag_from_.y())};
    if (resizing_ != None) {
        // Each side held moves by as much as the mouse did across it, in steps of the grid; the others stay.
        Box &o = b.outline;
        if (resizing_ & Left)
            o.left += by.x;
        if (resizing_ & Right)
            o.right += by.x;
        if (resizing_ & Top)
            o.top += by.y;
        if (resizing_ & Bottom)
            o.bottom += by.y;
        if (o.right - o.left < 500 || o.bottom - o.top < 500)
            return;
    } else if (stretched_) { // the joints stay joined
        if (stretched_->kind == ItemId::Wire) {
            const Point step = drag_step(b.tracks[static_cast<std::size_t>(stretched_->index)],
                                         {static_cast<int>(std::lround(at.x() - drag_from_.x())),
                                          static_cast<int>(std::lround(at.y() - drag_from_.y()))},
                                         kGridStep);
            const auto index = static_cast<std::size_t>(stretched_->index);
            if (QGuiApplication::keyboardModifiers() & Qt::ControlModifier) { // Ctrl: over the others, no shoving
                stretch_to_ = drag_track(b, doc_.store, index, step);
            } else {
                const std::optional<int> to = shove_drag(b, doc_.store, nets_, index, step, kGridStep);
                if (!to)
                    return; // blocked: it stays where it last could go
                stretch_to_ = *to;
            }
        } else {
            drag_via(b, static_cast<std::size_t>(stretched_->index), by);
        }
    } else if (all_locked()) {
        Q_EMIT refused("Locked: press Ctrl+L to unlock it first");
        return;
    } else {
        for (const ItemId &id : doc_.selection()) {
            const auto i = static_cast<std::size_t>(id.index);
            if (id.kind == ItemId::Part && !b.parts[i].locked)
                b.parts[i].place.at = b.parts[i].place.at + by;
            if (id.kind == ItemId::Wire)
                b.tracks[i].a = b.tracks[i].a + by, b.tracks[i].b = b.tracks[i].b + by;
            if (id.kind == ItemId::Via)
                b.vias[i].at = b.vias[i].at + by;
            if (id.kind == ItemId::Hole)
                b.holes[i].at = b.holes[i].at + by;
            if (id.kind == ItemId::Note)
                b.texts[i].at = b.texts[i].at + by;
        }
    }
    preview_ = std::move(b);
    update();
}

void PcbView::finish_move() {
    dragging_ = following_ = false;
    resizing_ = None;
    const std::optional<ItemId> stretched = std::exchange(stretched_, std::nullopt);
    if (!preview_)
        return;
    Pcb b = std::move(*preview_);
    preview_.reset();
    Selection sel = doc_.selection();
    if (stretched && stretched->kind == ItemId::Wire) // the dragged track may have another place in the list now
        sel = stretch_to_ >= 0 ? Selection{{ItemId::Wire, stretch_to_}} : Selection{};
    doc_.commit(std::move(b), sel);
}

void PcbView::mousePressEvent(QMouseEvent *e) {
    mouse_ = press_ = e->position();
    inside_ = true;
    const QPointF here = to_sheet(mouse_);
    if (e->button() == Qt::MiddleButton || e->button() == Qt::RightButton) {
        panning_ = true;
        pan_button_ = e->button();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (running_) {
        if (const Part *x = part_at(here)) {
            const int index = static_cast<int>(x - doc_.pcb().parts.data());
            doc_.select({{ItemId::Part, index}});
            int pin = -1;
            double best = 1e18;
            for (const PlacedPad &q : placed_pads(doc_.pcb(), doc_.store))
                if (const double d = std::hypot(q.at.x - here.x(), q.at.y - here.y()); q.part == index && q.pin >= 0 && d < best)
                    best = d, pin = q.pin;
            press_part(*x, pin);
        }
        return;
    }
    if (following_) {
        finish_move();
        return;
    }
    if (tool_ == Route) {
        click_route(snapped(here, e->modifiers() & Qt::ShiftModifier));
        update();
        return;
    }
    const bool modified = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
    const auto hit = item_at(here);
    drag_from_ = here;
    if (!hit && (resizing_ = edge_at(here)) != None) {
        dragging_ = true;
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
        dragging_ = sel.contains(*hit);
        // One track or via alone is dragged with what joins it.
        if (dragging_ && sel.size() == 1 && (hit->kind == ItemId::Wire || hit->kind == ItemId::Via)) {
            stretched_ = *hit;
            stretch_to_ = hit->index;
        }
    } else {
        if (!modified)
            doc_.select({});
        banding_ = true;
    }
}

void PcbView::mouseMoveEvent(QMouseEvent *e) {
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
    if (tool_ == Select && !dragging_ && !following_)
        setCursor(edge_cursor(edge_at(to_sheet(mouse_))));
    show_hover();
}

void PcbView::mouseReleaseEvent(QMouseEvent *e) {
    mouse_ = e->position();
    const QPointF here = to_sheet(mouse_);
    if (panning_ && e->button() == pan_button_) {
        panning_ = false;
        setCursor(tool_ == Select ? Qt::ArrowCursor : Qt::CrossCursor);
        if (e->button() == Qt::RightButton && (mouse_ - press_).manhattanLength() < 4) {
            if (drawing()) {
                Q_EMIT menu_requested(e->globalPosition().toPoint());
            } else if (tool_ != Select || following_) {
                cancel();
            } else {
                const auto hit = item_at(here);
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
    if (dragging_)
        finish_move();
    if (banding_) {
        banding_ = false;
        const QRectF r = QRectF(to_sheet(press_), here).normalized();
        Selection sel = e->modifiers() & Qt::ShiftModifier ? doc_.selection() : Selection{};
        const Pcb &b = doc_.pcb();
        if (r.width() * scale_ > 3 || r.height() * scale_ > 3) {
            auto has = [&](Point p) { return r.contains(render::to_qt(p)); };
            for (std::size_t i = 0; i < b.parts.size(); i++)
                if (r.contains(rect_of(body_of(b.parts[i], doc_.store))))
                    sel.insert({ItemId::Part, static_cast<int>(i)});
            for (std::size_t i = 0; i < b.tracks.size(); i++)
                if (has(b.tracks[i].a) && has(b.tracks[i].b))
                    sel.insert({ItemId::Wire, static_cast<int>(i)});
            for (std::size_t i = 0; i < b.vias.size(); i++)
                if (has(b.vias[i].at))
                    sel.insert({ItemId::Via, static_cast<int>(i)});
            for (std::size_t i = 0; i < b.holes.size(); i++)
                if (r.contains(rect_of(keepout_of(b.holes[i]))))
                    sel.insert({ItemId::Hole, static_cast<int>(i)});
            for (std::size_t i = 0; i < b.texts.size(); i++)
                if (r.contains(rect_of(box_of(b.texts[i]))))
                    sel.insert({ItemId::Note, static_cast<int>(i)});
        }
        doc_.select(sel);
        update();
    }
}

void PcbView::mouseDoubleClickEvent(QMouseEvent *e) {
    const QPointF here = to_sheet(e->position());
    if (running_ || e->button() != Qt::LeftButton) {
        mousePressEvent(e);
        if (const Part *p = part_at(here); p && e->button() == Qt::LeftButton)
            Q_EMIT open_requested(QString::fromStdString(p->ref));
        return;
    }
    if (tool_ == Route) { // ends the track
        mousePressEvent(e);
        route_.reset();
        update();
        return;
    }
    if (item_at(here))
        Q_EMIT edit_requested();
}

void PcbView::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_V && !e->modifiers()) {
        switch_layer();
        return;
    }
    EditView::keyPressEvent(e);
}

void PcbView::show_hover() {
    const std::string before = std::exchange(marked_, {});
    auto redraw = [&] {
        if (before != marked_)
            update();
    };
    if (!inside_ || !isVisible() || preview_) {
        redraw();
        return;
    }
    const QPointF here = to_sheet(mouse_);
    const Pcb &b = doc_.pcb();
    const QString side = layer_ == Front ? "front" : "back";
    QStringList words;
    if (tool_ == Route)
        words << (route_ ? QString("Click to lay the track, %1 mm, on the %2; V changes the side with a via, / turns "
                                   "the corner, Backspace takes back, Enter ends here, End finishes it to the nearest pad")
                               .arg(track_width() / 100.0, 0, 'f', 2)
                               .arg(side)
                         : "Click a pad or a track to start a track on the " + side + ", V changes the side");
    for (std::size_t i = 0; i < pads_.size(); i++) {
        const PlacedPad &x = pads_[i];
        if (std::abs(here.x() - x.at.x) * 2 <= x.width && std::abs(here.y() - x.at.y) * 2 <= x.height) {
            const PcbPart &part = b.parts[static_cast<std::size_t>(x.part)];
            const ModuleInfo *m = doc_.store.module(part.module);
            QString pin = QString::fromStdString(part.ref + " pad " + x.pad->number);
            if (m && x.pin >= 0 && !part.ref.starts_with("#"))
                pin += " " + QString::fromStdString(m->pins[static_cast<std::size_t>(x.pin)].name);
            words << pin;
            marked_ = net_of_pad(i);
            break;
        }
    }
    const auto hit = tool_ == Select ? item_at(here) : std::nullopt;
    if (hit && hit->kind == ItemId::Part && words.size() == 0) {
        const PcbPart &x = b.parts[static_cast<std::size_t>(hit->index)];
        const ModuleInfo *m = doc_.store.module(x.module);
        words << QString::fromStdString(x.ref) + "   " + (m ? QString::fromStdString(m->title) : QString()) + "   " +
                     QString::fromStdString(m ? footprint_of(*m, x.footprint).name : std::string()) +
                     (x.place.mirror ? "   on the back" : "");
    }
    if (hit && hit->kind == ItemId::Wire) {
        const Track &x = b.tracks[static_cast<std::size_t>(hit->index)];
        words << (b.single() && x.layer == Front ? QString("wire jumper") : "segment " + mm(x.width) + (x.layer == Front ? " on the front" : " on the back")) + ", " +
                     mm(static_cast<int>(std::hypot(x.b.x - x.a.x, x.b.y - x.a.y))) + " long";
        if (static_cast<std::size_t>(hit->index) < nets_.tracks.size())
            marked_ = nets_.tracks[static_cast<std::size_t>(hit->index)];
    }
    if (hit && hit->kind == ItemId::Via) {
        const Via &v = b.vias[static_cast<std::size_t>(hit->index)];
        words << "via " + mm(v.size) + ", hole " + mm(v.drill);
        if (static_cast<std::size_t>(hit->index) < nets_.vias.size())
            marked_ = nets_.vias[static_cast<std::size_t>(hit->index)];
    }
    if (hit && hit->kind == ItemId::Hole) {
        const Hole &h = b.holes[static_cast<std::size_t>(hit->index)];
        words << "hole for a screw " + mm(h.drill) + ", its head " + mm(h.clear) + " across";
    }
    if (!marked_.empty())
        words << "net " + QString::fromStdString(marked_);
    if (words.empty() && edge_at(here) != None)
        words << "Drag the edge or a corner to make the board bigger or smaller";
    if (words.empty())
        words << error_;
    if (words.join("").isEmpty())
        words << QString("Board %1 x %2, %3 connections to make. W draws a track, V changes the side, F8 checks the rules.")
                     .arg(mm(b.outline.right - b.outline.left), mm(b.outline.bottom - b.outline.top))
                     .arg(comparison_.missing.size());
    Q_EMIT hover(words.join("   "));
    redraw();
}
