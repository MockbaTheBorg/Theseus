// SPDX-License-Identifier: AGPL-3.0-or-later
#include "render.h"

#include <algorithm>
#include <QFontMetricsF>
#include <QPainterPath>
#include <cmath>

#include "subcircuit.h"
#include "theme.h"

using namespace theseus;

namespace render {

QColor tint(QColor c, const Style &s) {
    if (s.selected)
        c = Theme::current()["selection"];
    if (s.ghost)
        c.setAlphaF(0.65f);
    return c;
}

namespace {

constexpr double kText = 127;

// KiCad writes ~{NAME} for a name with a bar over it.
struct Piece {
    QString text;
    bool bar;
};
std::vector<Piece> pieces(const std::string &s) {
    std::vector<Piece> out;
    const QString q = QString::fromStdString(s);
    for (int i = 0; i < q.size();) {
        const int open = q.indexOf(QLatin1String("~{"), i), close = open < 0 ? -1 : q.indexOf('}', open);
        if (close < 0) {
            out.push_back({q.mid(i), false});
            break;
        }
        if (open > i)
            out.push_back({q.mid(i, open - i), false});
        out.push_back({q.mid(open + 2, close - open - 2), true});
        i = close + 1;
    }
    return out;
}

enum Align { Left, Center, Right };

// One line of text, vertically centred on `at`, or standing on it.
void text(QPainter &p, QPointF at, const std::string &s, double size, Align align, bool vertical, bool above = false) {
    const QFont f = font(size);
    const QFontMetricsF m(f);
    const auto list = pieces(s);
    double width = 0;
    for (const Piece &x : list)
        width += m.horizontalAdvance(x.text);
    p.save();
    p.translate(at);
    if (vertical)
        p.rotate(-90);
    p.setFont(f);
    double x = align == Left ? 0 : align == Right ? -width : -width / 2;
    const double cap = m.capHeight(), y = above ? -size * 0.25 : cap / 2;
    for (const Piece &q : list) {
        const double w = m.horizontalAdvance(q.text);
        p.drawText(QPointF(x, y), q.text);
        if (q.bar) {
            QPen pen = p.pen();
            pen.setWidthF(size * 0.1);
            p.setPen(pen);
            p.drawLine(QPointF(x, y - cap - size * 0.18), QPointF(x + w * 0.94, y - cap - size * 0.18));
        }
        x += w;
    }
    p.restore();
}

// A filled arc is a wedge from its centre, as in KiCad: the OR gate needs it.
QPainterPath arc(QPointF a, QPointF m, QPointF b, bool wedge) {
    QPainterPath path(a);
    const double d = 2 * (a.x() * (m.y() - b.y()) + m.x() * (b.y() - a.y()) + b.x() * (a.y() - m.y()));
    if (std::abs(d) < 1e-6) {
        path.lineTo(b);
        return path;
    }
    auto sq = [](QPointF p) { return p.x() * p.x() + p.y() * p.y(); };
    const QPointF c((sq(a) * (m.y() - b.y()) + sq(m) * (b.y() - a.y()) + sq(b) * (a.y() - m.y())) / d,
                    (sq(a) * (b.x() - m.x()) + sq(m) * (a.x() - b.x()) + sq(b) * (m.x() - a.x())) / d);
    const double r = std::hypot(a.x() - c.x(), a.y() - c.y());
    auto angle = [&](QPointF p) { return std::atan2(c.y() - p.y(), p.x() - c.x()) * 180 / M_PI; };
    auto turn = [](double v) { return std::fmod(std::fmod(v, 360) + 360, 360); };
    const double start = angle(a), to_mid = turn(angle(m) - start), to_end = turn(angle(b) - start);
    if (wedge) {
        path = QPainterPath(c);
        path.lineTo(a);
    }
    path.arcTo(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), start, to_mid <= to_end ? to_end : to_end - 360);
    if (wedge)
        path.closeSubpath();
    return path;
}

QPointF direction(int angle) {
    switch (angle) {
    case 0:
        return {1, 0};
    case 90:
        return {0, -1};
    case 180:
        return {-1, 0};
    default:
        return {0, 1};
    }
}

void pin(QPainter &p, const Symbol &s, const SymbolPin &pin, const Placement &place, const Style &style) {
    const Theme &t = Theme::current();
    const QPointF at = to_qt(place.apply(pin.at));
    const int angle = place.apply_angle(pin.angle);
    const QPointF d = direction(angle), side(d.y(), d.x()), body = at + d * pin.length;
    const bool inverted = pin.shape.find("inverted") != std::string::npos;
    const bool clock = pin.shape.find("clock") != std::string::npos;
    constexpr double kBubble = 45;

    p.setPen(QPen(tint(t["pin"], style), 15, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawLine(at, inverted ? body - d * 2 * kBubble : body);
    if (inverted)
        p.drawEllipse(body - d * kBubble, kBubble, kBubble);
    if (clock) {
        const QPointF triangle[] = {body + side * 60, body + d * 90, body - side * 60};
        p.drawPolyline(triangle, 3);
    }

    const bool vertical = angle == 90 || angle == 270;
    const bool forward = angle == 0 || angle == 90; // text reads away from the pin's end
    if (s.show_names && !pin.name.empty()) {
        p.setPen(tint(t["pin_name"], style));
        if (s.name_offset > 0)
            text(p, body + d * (s.name_offset + (clock ? 90 : 0)), pin.name, pin.name_size, forward ? Left : Right,
                 vertical);
        else
            text(p, (at + body) / 2, pin.name, pin.name_size, Center, vertical, true);
    }
    if (s.show_numbers && pin.length > 0) {
        p.setPen(tint(t["pin_number"], style));
        text(p, (at + body) / 2 - (vertical ? QPointF(25, 0) : QPointF(0, 25)), pin.number, kText * 0.85, Center,
             vertical, true);
    }
}

} // namespace

QFont font(double size) {
    QFont f("DejaVu Sans");
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(std::max(1, int(std::lround(size * 1.15))));
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}

void symbol(QPainter &p, const Symbol &s, int unit, const Placement &place, const Style &style) {
    const Theme &t = Theme::current();
    // Fills first, so that no body hides the outline of another shape.
    for (bool fill : {true, false})
        for (const Graphic &g : s.graphics) {
            if (!unit_has(g.unit, unit) || (fill && g.fill == Graphic::None) || (!fill && g.width < 0))
                continue;
            if (g.kind == Graphic::Text) {
                if (!fill) {
                    p.setPen(tint(t["symbol_line"], style));
                    text(p, to_qt(place.apply(g.points[0])), g.text, g.size, Center, false);
                }
                continue;
            }
            if (fill) {
                p.setPen(Qt::NoPen);
                p.setBrush(g.fill == Graphic::Outline ? tint(t["symbol_line"], style) : tint(t["symbol_fill"], {}));
            } else {
                p.setPen(QPen(tint(t["symbol_line"], style), g.width ? g.width : 15, Qt::SolidLine, Qt::RoundCap,
                              Qt::RoundJoin));
                p.setBrush(Qt::NoBrush);
            }
            QPainterPath path;
            std::vector<QPointF> q;
            for (Point x : g.points)
                q.push_back(to_qt(place.apply(x)));
            if (g.kind == Graphic::Rectangle) {
                path.addRect(QRectF(q[0], q[1]).normalized());
            } else if (g.kind == Graphic::Circle) {
                path.addEllipse(q[0], g.radius, g.radius);
            } else if (g.kind == Graphic::Arc) {
                path = arc(q[0], q[1], q[2], fill);
            } else {
                path.moveTo(q[0]);
                for (std::size_t i = 1; i < q.size(); i++)
                    path.lineTo(q[i]);
            }
            p.drawPath(path);
        }
    for (const SymbolPin &x : s.pins)
        if (unit_has(x.unit, unit) && !x.hidden)
            pin(p, s, x, place, style);
}

QString engineering(const std::string &value, const std::string &unit) {
    double v = 0;
    if (!parse_number(value, v))
        return QString::fromStdString(value);
    static const std::pair<double, const char *> kScales[] = {{1e9, "G"},  {1e6, "M"},  {1e3, "k"},  {1, ""},
                                                              {1e-3, "m"}, {1e-6, "µ"}, {1e-9, "n"}, {1e-12, "p"}};
    const QString u = QString::fromStdString(unit);
    for (const auto &[scale, name] : kScales)
        if (std::abs(v) >= scale * 0.9999999)
            return QString::number(v / scale, 'g', 6) + (u.isEmpty() ? "" : " ") + QString::fromUtf8(name) + u;
    return QString::number(v) + (u.isEmpty() ? "" : " " + u);
}

QString value_text(const Part &part, const SymbolStore &store) {
    const ModuleInfo *m = store.module(part.module);
    if (!m)
        return QString::fromStdString(part.module) + "?";
    if (is_subcircuit(m->name)) // "EPM7064S, 64 macrocells"
        return QString::fromStdString(m->title).section(',', 0, 0);
    if (is_connector(*m)) // its size, such as 2x05
        return QString::fromStdString(m->size);
    if (m->name == "logic-probe" || m->behavior.contains("instrument") || m->behavior.value("turns", false)) // its display or knob says it
        return {};
    if (const ParamInfo *c = m->find_param("colour")) {
        const auto it = part.params.find("colour");
        QString s = QString::fromStdString(it == part.params.end() ? c->value : it->second);
        if (const auto r = part.params.find("resistor"); r != part.params.end() && r->second != "none")
            s += ", " + QString::fromStdString(r->second);
        return s;
    }
    for (const ParamInfo &p : m->params)
        if (!p.unit.empty() && m->prefix != "U" && m->prefix != "FG") { // a chip is known by its number
            auto it = part.params.find(p.name);
            QString s = engineering(it == part.params.end() ? p.value : it->second, p.unit);
            return p.unit == "Ω" ? s.remove(QString::fromUtf8(" Ω")).replace(QString::fromUtf8("Ω"), "")
                                 : s;
        }
    return QString::fromStdString(m->name).toUpper();
}

// The name of the supply, with the voltage when the name does not tell it.
static QString supply_text(const Part &x, const SymbolStore &store) {
    QString s = QString::fromStdString(supply_net(x, store));
    if (const auto v = x.params.find("volts"); v != x.params.end())
        s += " (" + QString::fromStdString(v->second) + " V)";
    return s;
}

void part(QPainter &p, const Part &x, const SymbolStore &store, const Style &style) {
    const Theme &t = Theme::current();
    const Symbol &s = store.symbol(x.module);
    const std::string simulate = param_of(x, store, "simulate");
    const bool left_out = simulate == "false" || simulate == "0";
    p.save();
    if (left_out) // only on the boards: faint on the sheet
        p.setOpacity(0.4);
    symbol(p, s, x.unit, x.place, style);
    p.restore();

    const ModuleInfo *m = store.module(x.module);
    auto inside = [&](int pin, double into = 0.8) -> std::optional<QPointF> { // some way into the body from the pin
        for (const SymbolPin &q : s.pins)
            if (q.number == m->pins[static_cast<std::size_t>(pin)].number) {
                const double a = q.angle * M_PI / 180, reach = q.length + into * kGrid;
                const Point at = x.place.apply({q.at.x + static_cast<int>(std::lround(std::cos(a) * reach)),
                                                q.at.y - static_cast<int>(std::lround(std::sin(a) * reach))});
                return QPointF(at.x, at.y);
            }
        return {};
    };
    if (m && is_jumper(*m)) { // a bar across the pins of each shunt
        p.setPen(QPen(tint(t["accent"], style), 0.9 * kGrid, Qt::SolidLine, Qt::RoundCap));
        for (const auto &[a, b] : shunts_of(x, store))
            if (const auto u = inside(a), v = inside(b); u && v)
                p.drawLine(*u, *v);
    }
    if (m && left_out) {
        // What the simulation takes instead of the part: dashed lines between the pins it joins.
        const auto pin = [&](std::string name) {
            name.erase(0, name.find_first_not_of(' '));
            name.erase(name.find_last_not_of(' ') + 1);
            int i = m->find_pin(name);
            for (std::size_t k = 0; i < 0 && k < m->pins.size(); k++)
                if (m->pins[k].number == name)
                    i = static_cast<int>(k);
            return i;
        };
        p.setPen(QPen(tint(t["accent"], style), 0.25 * kGrid, Qt::DashLine, Qt::RoundCap));
        const std::string all = param_of(x, store, "joins");
        for (std::size_t at = 0; at < all.size();) {
            const std::size_t end = std::min(all.find(',', at), all.size()), dash = all.find('-', at);
            if (dash < end)
                if (const int a = pin(all.substr(at, dash - at)), b = pin(all.substr(dash + 1, end - dash - 1)); a >= 0 && b >= 0)
                    if (const auto u = inside(a, 0), v = inside(b, 0); u && v) // from the edges of the body
                        p.drawLine(*u, *v);
            at = end + 1;
        }
    }

    if (const auto c = x.params.find("closed"); c != x.params.end() && c->second == "true" && x.module == "switch") {
        const Graphic *lever = nullptr;
        for (const Graphic &g : s.graphics)
            if (g.kind != Graphic::Circle && g.points.size() == 2)
                lever = &g;
        if (lever) { // lay it on the other contact
            const Point a = x.place.apply(lever->points[0]), b = x.place.apply(lever->points[1]);
            p.setPen(QPen(t["background"], 40));
            p.drawLine(QPointF(a.x, a.y), QPointF(b.x, b.y));
            const Point d = x.place.apply({lever->points[1].x, lever->points[0].y});
            p.setPen(QPen(tint(t["symbol_line"], style), 15, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(a.x, a.y), QPointF(d.x, d.y));
        }
    }
    if (const auto chosen = selector_of(x, store); chosen && chosen->position > 1) { // turn the lever to its contact
        const ModuleInfo &m = *store.module(x.module);
        const int pin = m.find_pin(chosen->contacts[static_cast<std::size_t>(chosen->position - 1)]);
        const Graphic *lever = nullptr;
        for (const Graphic &g : s.graphics)
            if (g.kind == Graphic::Line && g.points.size() == 2)
                lever = &g;
        const auto to = std::find_if(s.pins.begin(), s.pins.end(), [&](const SymbolPin &q) {
            return pin >= 0 && q.number == m.pins[static_cast<std::size_t>(pin)].number;
        });
        if (lever && to != s.pins.end()) {
            const auto draw = [&](Point end) {
                const Point a = x.place.apply(lever->points[0]), b = x.place.apply(end);
                p.drawLine(QPointF(a.x, a.y), QPointF(b.x, b.y));
            };
            p.setPen(QPen(t["symbol_fill"], 40));
            draw(lever->points[1]);
            // It ends a little short of its contact, on the side it comes from.
            const int gap = to->at.y > lever->points[0].y ? -25 : 25;
            p.setPen(QPen(tint(t["symbol_line"], style), 15, Qt::SolidLine, Qt::RoundCap));
            draw({lever->points[1].x, to->at.y + gap});
        }
    }
    if (style.pressed) {
        p.setPen(QPen(t["accent"], 30));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(part_area(x, store).adjusted(-40, -40, 40, 40), 60, 60);
    }
    if (!style.texts || is_pins(x.module))
        return;
    const bool supply = is_supply_symbol(x.module);
    const QString ref = QString::fromStdString(x.ref) + (s.units > 1 ? QString(QChar('A' + x.unit - 1)) : QString());
    const QString value = supply ? supply_text(x, store) : value_text(x, store);
    const Box b = s.bounds(x.unit);
    Box area = Box::around(x.place.apply({b.left, b.top}));
    area.include(x.place.apply({b.right, b.bottom}));
    const double middle = (area.left + area.right) / 2.0;

    p.setPen(tint(t["reference"], style));
    if (supply) {
        text(p, {middle, x.module == "vcc" ? area.top - 90.0 : area.bottom + 100.0}, value.toStdString(), kText,
             Center, false);
        return;
    }
    const bool small = area.right - area.left <= 4 * kGrid && area.bottom - area.top > area.right - area.left;
    if (small) { // standing resistors and capacitors: texts to the right
        const double right = area.right + 70.0, y = (area.top + area.bottom) / 2.0;
        text(p, {right, y - 90}, ref.toStdString(), kText, Left, false);
        p.setPen(tint(t["value"], style));
        text(p, {right, y + 90}, value.toStdString(), kText, Left, false);
        return;
    }
    // Where the symbol file puts them, turned with the part but still read from left to right or upwards; not
    // on a unit of supply pins, where the places meant for the first unit do not fit.
    const ModuleInfo *info = store.module(x.module);
    if (s.reference.given && x.place.rotation % 2 == 0 && !(info && s.units > 1 && s.is_power_unit(x.unit, *info))) {
        auto field = [&](const Symbol::Field &f, const QString &str) {
            if (!f.given || f.hidden || str.isEmpty())
                return;
            const Point o = x.place.apply({0, 0}), e = x.place.apply(f.angle == 90 ? Point{0, -100} : Point{100, 0});
            const bool vertical = e.x == o.x;
            const int justify = (vertical ? e.y < o.y : e.x > o.x) ? f.justify : -f.justify;
            text(p, to_qt(x.place.apply(f.at)), str.toStdString(), f.size,
                 justify < 0 ? Left : justify > 0 ? Right : Center, vertical);
        };
        field(s.reference, ref);
        p.setPen(tint(t["value"], style));
        field(s.value, value);
        return;
    }
    // Above and below the body, beside pins that leave there.
    Box body{}; // without pins
    bool first = true;
    for (const Graphic &g : s.graphics)
        if (unit_has(g.unit, x.unit))
            for (Point q : g.points) {
                const Point r = x.place.apply(q);
                if (first)
                    body = Box::around(r);
                first = false;
                body.include(r);
            }
    bool top_pin = false, bottom_pin = false;
    for (const SymbolPin &q : s.pins)
        if (unit_has(q.unit, x.unit) && !q.hidden) {
            const int a = x.place.apply_angle(q.angle);
            top_pin |= a == 270;
            bottom_pin |= a == 90;
        }
    const double above = std::min(body.top, area.top + (top_pin ? 10000 : 0)) - 100.0;
    const double below = std::max(body.bottom, area.bottom - (bottom_pin ? 10000 : 0)) + 110.0;
    text(p, {top_pin ? double(body.left) : middle, above}, ref.toStdString(), kText, top_pin ? Left : Center, false);
    p.setPen(tint(t["value"], style));
    text(p, {bottom_pin ? double(body.left) : middle, below}, value.toStdString(), kText, bottom_pin ? Left : Center,
         false);
}

void label(QPainter &p, const Label &l, const Style &style) {
    p.setPen(tint(Theme::current()["label"], style));
    const bool vertical = l.rotation & 1;
    const bool back = l.rotation == 2 || l.rotation == 3;
    const QPointF lift = vertical ? QPointF(-20, 0) : QPointF(0, -20);
    text(p, to_qt(l.at) + lift, l.text, kText, back ? Right : Left, vertical, true);
}

void note(QPainter &p, const Note &n, const Style &style) {
    p.setPen(tint(Theme::current()["note"], style));
    double y = n.at.y;
    for (const QString &line : QString::fromStdString(n.text).split('\n')) {
        text(p, {double(n.at.x), y}, line.toStdString(), n.size, Left, false, true);
        y += n.size * 1.6;
    }
}

void no_connect(QPainter &p, Point at, const Style &style) {
    p.setPen(QPen(tint(Theme::current()["no_connect"], style), 15, Qt::SolidLine, Qt::RoundCap));
    const QPointF c = to_qt(at);
    p.drawLine(c - QPointF(60, 60), c + QPointF(60, 60));
    p.drawLine(c - QPointF(60, -60), c + QPointF(60, -60));
}

QRectF part_area(const Part &x, const SymbolStore &store) {
    const Box b = store.symbol(x.module).bounds(x.unit);
    return QRectF(to_qt(x.place.apply({b.left, b.top})), to_qt(x.place.apply({b.right, b.bottom})))
        .normalized()
        .adjusted(-30, -30, 30, 30);
}

QRectF label_area(const Label &l) {
    const double w = std::max(100.0, QFontMetricsF(font(kText)).horizontalAdvance(QString::fromStdString(l.text)));
    const QPointF at = to_qt(l.at);
    switch (l.rotation) {
    case 0:
        return {at.x(), at.y() - 170, w, 190};
    case 1:
        return {at.x() - 170, at.y() - w, 190, w};
    case 2:
        return {at.x() - w, at.y() - 170, w, 190};
    default:
        return {at.x() - 170, at.y(), 190, w};
    }
}

QRectF note_area(const Note &n) {
    const QStringList lines = QString::fromStdString(n.text).split('\n');
    double w = 100;
    for (const QString &l : lines)
        w = std::max(w, QFontMetricsF(font(n.size)).horizontalAdvance(l));
    return {double(n.at.x), n.at.y - n.size * 1.4, w, n.size * 1.6 * lines.size()};
}

namespace {

QColor light_colour(const QString &colour) {
    return colour == "green"    ? QColor(60, 255, 90)
           : colour == "yellow" ? QColor(255, 220, 40)
           : colour == "blue"   ? QColor(80, 140, 255)
           : colour == "white"  ? QColor(255, 255, 255)
                                : QColor(255, 50, 40);
}

// Bytes: the brightness of a to g and the point, digit after digit. `shapes` names the segments that each digit
// has, such as "bc" for the 1 of a clock display, in the order of the bytes; empty: all of them. An LCD has dark
// segments on grey glass instead of lit ones on a black face.
void segments(QPainter &p, const QRectF &area, int digits, QColor lit, const std::string &bytes,
              const std::vector<std::string> &shapes = {}, bool lcd = false) {
    const QColor face = lcd ? QColor(186, 192, 180) : QColor(24, 25, 28), dark = lcd ? QColor(178, 184, 172) : QColor(52, 54, 59);
    if (lcd)
        lit = QColor(28, 32, 30);
    p.fillRect(area, face);
    // One digit is 10 wide and 18 high, in a cell of 15 by 22.
    const double scale = std::min(area.width() / (15 * digits), area.height() / 22);
    p.translate(area.center());
    p.scale(scale, scale);
    p.setPen(Qt::NoPen);
    const QPolygonF flat({{1.1, 0}, {2, -0.9}, {8, -0.9}, {8.9, 0}, {8, 0.9}, {2, 0.9}});
    const QPolygonF upright({{0, 1.1}, {0.9, 2}, {0.9, 7}, {0, 7.9}, {-0.9, 7}, {-0.9, 2}});
    const std::pair<const QPolygonF *, QPointF> where[] = {{&flat, {0, 0}}, {&upright, {10, 0}}, {&upright, {10, 9}}, {&flat, {0, 18}},
                                                           {&upright, {0, 9}}, {&upright, {0, 0}}, {&flat, {0, 9}}};
    std::size_t at = 0;
    for (int d = 0; d < digits; d++) {
        const std::string &has = static_cast<std::size_t>(d) < shapes.size() ? shapes[d] : std::string();
        p.save();
        p.translate(15 * (d - (digits - 1) / 2.0) - 5.6, -9);
        p.shear(-0.12, 0);
        p.translate(1.1, 0);
        for (int i = 0; i < 8; i++) {
            if (!has.empty() && has.find("abcdefg."[i]) == std::string::npos)
                continue; // the digit has no such segment
            const double part = at < bytes.size() ? static_cast<unsigned char>(bytes[at]) / 255.0 : 0;
            at++;
            auto mix = [&](int a, int b) { return static_cast<int>(a + (b - a) * part); };
            p.setBrush(QColor(mix(dark.red(), lit.red()), mix(dark.green(), lit.green()), mix(dark.blue(), lit.blue())));
            if (i == 7)
                p.drawEllipse(QPointF(12.6, 18), 1.05, 1.05);
            else
                p.drawPolygon(where[i].first->translated(where[i].second));
        }
        p.restore();
    }
}

} // namespace

// An LCD: the message "frame", see modules/displays/lcd.h.
void dots(QPainter &p, const QRectF &area, const QString &colour, const std::string &bytes, bool glows) {
    struct Look {
        QColor lit, unlit, dot, dot_unlit; // the glass with and without its backlight, and a dot on each
    };
    const QColor glow = colour == "blue" ? QColor(90, 190, 255) : colour == "yellow" ? QColor(255, 220, 60) : QColor(245, 248, 255);
    const Look look = glows              ? Look{{8, 9, 11}, {8, 9, 11}, glow, glow} // dots that give light, on black
                      : colour == "blue" ? Look{{38, 66, 214}, {30, 36, 84}, {236, 242, 255}, {110, 120, 165}}
                      : colour == "grey" ? Look{{206, 218, 214}, {143, 152, 143}, {30, 34, 38}, {34, 38, 38}}
                                         : Look{{164, 205, 32}, {116, 134, 58}, {28, 40, 34}, {30, 40, 30}};
    auto mix = [](const QColor &a, const QColor &b, double part) {
        auto one = [&](int from, int to) { return static_cast<int>(from + (to - from) * part); };
        return QColor(one(a.red(), b.red()), one(a.green(), b.green()), one(a.blue(), b.blue()));
    };
    auto at = [&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    const bool running = bytes.size() > 6 && bytes.size() == 6 + static_cast<std::size_t>(at(0) | at(1) << 8) * at(2);
    const double light = running ? at(5) / 255.0 : 0;
    const QColor glass = mix(look.unlit, look.lit, light), dot = mix(look.dot_unlit, look.dot, light);
    p.fillRect(area, glass);
    if (!running)
        return;
    const int columns = at(0) | at(1) << 8, rows = at(2), wide = at(3), high = at(4);
    constexpr int kDot = 5; // pixels of the picture for a dot, with the gap to the next one
    auto place = [](int i, int cell) { return (i + (cell ? i / cell : 0) + 1) * kDot; };
    QImage picture(place(columns - 1, wide) + 2 * kDot, place(rows - 1, high) + 2 * kDot, QImage::Format_RGB32);
    picture.fill(glass);
    QRgb shades[256];
    for (int i = 0; i < 256; i++)
        shades[i] = mix(glass, dot, i / 255.0).rgb();
    for (int y = 0; y < rows; y++)
        for (int line = 0; line < kDot - 1; line++) {
            auto *pixels = reinterpret_cast<QRgb *>(picture.scanLine(place(y, high) + line));
            for (int x = 0; x < columns; x++)
                std::fill_n(pixels + place(x, wide), kDot - 1, shades[at(static_cast<std::size_t>(6 + y * columns + x))]);
        }
    const QSizeF size = QSizeF(picture.size()).scaled(area.size(), Qt::KeepAspectRatio);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size), picture);
}

// An RGB LED: the brightness of red, green and blue. The colour is their mix, as bright as the strongest.
void rgb(QPainter &p, const QRectF &area, const std::string &bytes) {
    if (bytes.size() < 3)
        return;
    const int r = static_cast<unsigned char>(bytes[0]), g = static_cast<unsigned char>(bytes[1]),
              b = static_cast<unsigned char>(bytes[2]), most = std::max({r, g, b});
    if (most == 0)
        return;
    QColor c(r * 255 / most, g * 255 / most, b * 255 / most);
    const QPointF at = area.center();
    const double radius = std::max(area.width(), area.height()) * 0.66;
    QRadialGradient glow(at, radius);
    c.setAlpha(most);
    glow.setColorAt(0, c);
    c.setAlpha(most * 2 / 3);
    glow.setColorAt(0.35, c);
    c.setAlpha(0);
    glow.setColorAt(1, c);
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(at, radius, radius);
    p.setBrush(Qt::NoBrush);
}

// A colour screen with a backlight, such as a TFT: the message "frame" with red, green and blue for each dot. The
// rows take two bytes.
void pixels(QPainter &p, const QRectF &area, const std::string &bytes) {
    auto at = [&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    const std::size_t columns = bytes.size() > 6 ? at(0) | at(1) << 8 : 0, rows = bytes.size() > 6 ? at(2) | at(3) << 8 : 0;
    const QColor glass(14, 15, 18);
    if (columns == 0 || bytes.size() != 6 + 3 * columns * rows) {
        p.fillRect(area, glass);
        return;
    }
    const double light = 0.04 + 0.96 * at(5) / 255.0; // with no backlight a picture is barely seen
    QImage picture(static_cast<int>(columns), static_cast<int>(rows), QImage::Format_RGB32);
    for (std::size_t y = 0; y < rows; y++) {
        auto *line = reinterpret_cast<QRgb *>(picture.scanLine(static_cast<int>(y)));
        for (std::size_t x = 0; x < columns; x++) {
            const std::size_t i = 6 + 3 * (y * columns + x);
            auto lit = [&](std::size_t k) { return glass.red() + static_cast<int>((at(k) - glass.red()) * light); };
            line[x] = qRgb(std::max(0, lit(i)), std::max(0, lit(i + 1)), std::max(0, lit(i + 2)));
        }
    }
    const QSizeF size = QSizeF(picture.size()).scaled(area.size(), Qt::KeepAspectRatio);
    p.fillRect(area, glass);
    p.drawImage(QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size), picture);
}

void screen(QPainter &p, const QRectF &area, const Part &x, const ModuleInfo &m, const std::string &bytes) {
    const theseus::Json &d = m.behavior.at("display");
    if (d.at("type") == "rgb") {
        rgb(p, area, bytes);
        return;
    }
    if (d.at("type") == "pixels") {
        pixels(p, area, bytes);
        return;
    }
    const auto colour = x.params.find("colour");
    p.save();
    if (d.at("type") == "dots")
        dots(p, area, QString::fromStdString(colour == x.params.end() ? m.find_param("colour") ? m.find_param("colour")->value : "green" : colour->second),
             bytes, d.value("glows", false));
    else
        segments(p, area, d.at("digits"),
                 light_colour(colour == x.params.end() ? m.find_param("colour") ? QString::fromStdString(m.find_param("colour")->value) : "red"
                                                       : QString::fromStdString(colour->second)),
                 bytes, d.value("shapes", std::vector<std::string>()), d.value("lcd", false));
    p.restore();
}

void screen(QPainter &p, const Part &x, const ModuleInfo &m, const std::string &bytes) {
    const theseus::Json &a = m.behavior.at("display").at("area");
    screen(p, QRectF(to_qt(x.place.apply({a[0], a[1]})), to_qt(x.place.apply({a[2], a[3]}))).normalized(), x, m, bytes);
}

void light(QPainter &p, Point at, const QString &colour, int brightness) {
    QColor c = light_colour(colour);
    QRadialGradient g(to_qt(at), 330);
    c.setAlpha(brightness);
    g.setColorAt(0, c);
    c.setAlpha(brightness * 2 / 3);
    g.setColorAt(0.35, c);
    c.setAlpha(0);
    g.setColorAt(1, c);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(to_qt(at), 330, 330);
    p.setBrush(Qt::NoBrush);
}

void reading(QPainter &p, Point a, Point b, const QString &s) {
    QRectF r = QRectF(to_qt(a), to_qt(b)).normalized();
    p.save();
    p.translate(r.center());
    if (r.height() > r.width()) {
        p.rotate(-90);
        r = r.transposed();
    }
    const Theme &t = Theme::current();
    const bool high = s == "H", low = s == "L";
    p.setPen(t[high ? "level_high" : low ? "level_low" : s == "Z" ? "level_floating" : s == "X" ? "level_unknown" : "text"]);
    p.setFont(font(135));
    p.drawText(QRectF(-r.width() / 2, -r.height() / 2, r.width(), r.height()), Qt::AlignCenter, s);
    p.restore();
}

void display(QPainter &p, const Part &x, const SymbolStore &store, const QString &text) {
    bool drawn = false;
    for (const Graphic &g : store.symbol(x.module).graphics)
        if (g.kind == Graphic::Rectangle) {
            reading(p, x.place.apply(g.points[0]), x.place.apply(g.points[1]), text);
            drawn = true;
        }
    if (drawn)
        return;
    const QRectF a = part_area(x, store); // a meter: to the right of it
    const Point corner{static_cast<int>(a.center().x()) + 190, static_cast<int>(a.center().y()) + 60};
    reading(p, corner, {corner.x + 760, corner.y + 200}, text);
}

} // namespace render
