// SPDX-License-Identifier: AGPL-3.0-or-later
#include "board_render.h"

#include <QFontMetricsF>
#include <cmath>
#include <set>

#include "theme.h"

using namespace theseus;

namespace render {

namespace {

constexpr double kP = kPitch;
const QColor kMetal(196, 198, 202), kPlastic(38, 39, 43);

QColor shade(QColor c, const Style &s) {
    if (s.ghost)
        c.setAlphaF(0.6f);
    return c;
}

// Text centred on a point, as high as `size`, and made smaller if it is wider than `room`.
void centred(QPainter &p, QPointF at, const QString &s, double size, double room = 1e9, bool vertical = false) {
    const double w = QFontMetricsF(font(size)).horizontalAdvance(s);
    if (w > room)
        size *= room / w;
    p.save();
    p.translate(at);
    if (vertical)
        p.rotate(-90);
    p.setFont(font(size));
    p.drawText(QRectF(-5000, -500, 10000, 1000), Qt::AlignCenter, s);
    p.restore();
}

void lead(QPainter &p, QPointF a, QPointF b, const Style &st, double width = 22) {
    p.setPen(QPen(shade(kMetal, st), width, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(a, b);
}

void outline(QPainter &p, const Style &st, double width = 8) {
    p.setPen(st.selected ? QPen(Theme::current()["selection"], 24) : QPen(QColor(0, 0, 0, st.ghost ? 90 : 160), width));
}

QColor band(int digit) {
    static const QColor k[] = {{20, 20, 20},    {120, 70, 30}, {210, 40, 30},   {240, 130, 30}, {245, 215, 50},
                               {40, 150, 60},   {50, 90, 210}, {140, 70, 180},  {130, 130, 130}, {245, 245, 245}};
    return k[std::clamp(digit, 0, 9)];
}

// The bands of a 5 % resistor: two digits, the power of ten, gold.
std::vector<QColor> bands(double ohms) {
    const QColor gold(200, 160, 60), silver(190, 190, 195);
    if (!(ohms > 0))
        return {band(0)};
    int power = static_cast<int>(std::floor(std::log10(ohms) + 1e-9)) - 1;
    int digits = static_cast<int>(std::lround(ohms / std::pow(10, power)));
    if (digits == 100) {
        digits = 10;
        power++;
    }
    return {band(digits / 10), band(digits % 10), power == -1 ? gold : power < -1 ? silver : band(power), gold};
}

void two_leads(QPainter &p, const BoardPart &x, const SymbolStore &store, const Style &st, const QString &text) {
    const ModuleInfo &m = *store.module(x.module);
    const QPointF a = to_qt(x.place.at), b = to_qt(x.second);
    const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
    const std::string type = m.behavior.contains("analog") ? m.behavior["analog"][0].value("type", "") : std::string();
    const bool lamp = m.find_param("colour") && type == "diode", polar = type == "capacitor" && m.prefix == "C" &&
                                                                      m.behavior["analog"][0].value("polar", false);
    p.save();
    p.translate((a + b) / 2);
    p.rotate(std::atan2(b.y() - a.y(), b.x() - a.x()) * 180 / M_PI);
    const double h = length / 2;
    lead(p, {-h, 0}, {h, 0}, st);
    outline(p, st);
    if (lamp) {
        const QString colour = QString::fromStdString(param_of(x, store, "colour"));
        QColor c = colour == "green"    ? QColor(70, 170, 80)
                   : colour == "yellow" ? QColor(215, 185, 50)
                   : colour == "blue"   ? QColor(70, 100, 200)
                   : colour == "white"  ? QColor(225, 225, 225)
                                        : QColor(190, 50, 45);
        p.setBrush(shade(c, st));
        // Flat at the cathode, which is pin 1 on the left.
        QPainterPath body;
        body.arcMoveTo(QRectF(-250, -250, 500, 500), 145);
        body.arcTo(QRectF(-250, -250, 500, 500), 145, -290);
        body.closeSubpath();
        p.drawPath(body);
    } else if (polar) {
        p.setBrush(shade(QColor(45, 62, 120), st));
        p.drawEllipse(QPointF(0, 0), 250, 250);
        p.setPen(Qt::NoPen);
        p.setBrush(shade(QColor(200, 205, 220), st));
        p.drawPie(QRectF(-250, -250, 500, 500), -28 * 16, 56 * 16); // the stripe beside the negative lead
        p.setPen(shade(Qt::white, st));
        centred(p, {-130, 0}, "+", 130);
    } else if (type == "capacitor") {
        p.setBrush(shade(QColor(214, 150, 70), st));
        p.drawRoundedRect(QRectF(-std::min(230.0, h + 60), -85, 2 * std::min(230.0, h + 60), 170), 80, 80);
    } else if (type == "diode") {
        const bool glass = m.footprint.find("DO-35") != std::string::npos, zener = m.name == "zener";
        const double l = std::min(glass ? 190.0 : 260.0, h), w = glass ? 85 : 120;
        p.setBrush(shade(glass || zener ? QColor(205, 110, 60) : kPlastic, st));
        p.drawRoundedRect(QRectF(-l, -w, 2 * l, 2 * w), 20, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(shade(glass || zener ? QColor(25, 25, 25) : QColor(215, 215, 215), st));
        p.drawRect(QRectF(-l + 40, -w, 55, 2 * w)); // pin 1 is the cathode
    } else if (type == "crystal") { // seen from above: the rim of the can, and the can
        p.setBrush(shade(QColor(150, 154, 160), st));
        p.drawRoundedRect(QRectF(-440, -185, 880, 370), 185, 185);
        p.setBrush(shade(QColor(196, 200, 206), st));
        p.drawRoundedRect(QRectF(-390, -135, 780, 270), 135, 135);
    } else if (type == "inductor") {
        const double l = std::min(350.0, h);
        p.setBrush(shade(QColor(90, 140, 110), st));
        p.drawRoundedRect(QRectF(-l, -130, 2 * l, 260), 120, 120);
    } else if (type == "switch") {
        const bool closed = param_of(x, store, "closed") == "true";
        const double l = h + 100;
        p.setBrush(shade(QColor(60, 62, 68), st));
        p.drawRoundedRect(QRectF(-l, -150, 2 * l, 300), 25, 25);
        p.setBrush(shade(QColor(20, 20, 22), st));
        p.drawRect(QRectF(-l * 0.6, -60, l * 1.2, 120));
        p.setBrush(shade(closed ? QColor(90, 200, 110) : QColor(225, 225, 225), st));
        p.drawRect(QRectF(closed ? 0 : -l * 0.6, -60, l * 0.6, 120));
    } else {
        const double l = std::min(320.0, std::max(h - 40, 60.0));
        p.setBrush(shade(QColor(222, 198, 160), st));
        p.drawRoundedRect(QRectF(-l, -105, 2 * l, 210), 70, 70);
        double ohms = 0;
        if (type == "resistor" && parse_number(param_of(x, store, "ohms"), ohms)) {
            p.setPen(Qt::NoPen);
            const auto list = bands(ohms);
            const double at[] = {-0.62, -0.28, 0.06, 0.58};
            for (std::size_t i = 0; i < list.size(); i++) {
                p.setBrush(shade(list[i], st));
                p.drawRect(QRectF(l * at[i] - 22, -104, 44, 208));
            }
        }
    }
    p.restore();
    p.setBrush(Qt::NoBrush);
    if (!st.texts)
        return;
    const bool upright = std::abs(b.y() - a.y()) > std::abs(b.x() - a.x());
    const double off = lamp || polar ? 330 : 200;
    const QPointF at = (a + b) / 2 + (upright ? QPointF(off - 10, 0) : QPointF(0, -off));
    // On the board the text is dark in every theme.
    p.setPen(shade(QColor(35, 60, 70), st));
    centred(p, at, text, 88, 1e9, upright);
}

} // namespace

QColor wire_colour(const std::string &n) {
    static const std::map<std::string, QColor> k = {
        {"red", {214, 48, 40}},    {"black", {38, 38, 42}},   {"green", {40, 150, 70}},   {"yellow", {236, 196, 40}},
        {"blue", {52, 104, 214}},  {"orange", {238, 128, 34}}, {"white", {240, 240, 240}}, {"purple", {142, 78, 180}},
        {"grey", {140, 144, 150}}, {"brown", {128, 82, 48}}};
    const auto it = k.find(n);
    return it != k.end() ? it->second : QColor(QString::fromStdString(n)).isValid() ? QColor(QString::fromStdString(n)) : k.at("green");
}

void board(QPainter &p, const Board &b, double scale, int number) {
    const Theme &t = Theme::current();
    p.save();
    // From here on it lies, and begins at the first piece it has.
    p.translate(to_qt(b.at));
    if (b.vertical) {
        p.translate(b.height() * kP, 0);
        p.rotate(90);
    }
    const double w = b.length();
    p.setPen(QPen(t["board_edge"], 16));
    p.setBrush(t["board"]);
    p.drawRoundedRect(QRectF(20, 10, w * kP - 40, b.height() * kP - 20), 60, 60);
    const double up = b.first ? 0 : Board::kRail; // rows that are not there
    auto at = [&](double c, double r) { return QPointF(c * kP, (r - up) * kP); };
    QColor edge = t["board_edge"];
    edge.setAlpha(110);
    auto text = [&](double c, double r, const QString &s, double size) { centred(p, at(c, r), s, size, 1e9, b.vertical); };
    if (b.strips) { // the groove in the middle, and where the rails snap on
        p.setPen(Qt::NoPen);
        p.setBrush(edge);
        p.drawRect(QRectF(at(0.1, 10.2), at(w - 0.1, 10.8)));
        if (b.columns == Board::kMini) // for screws
            for (double c : {1.0, w - 1.0})
                p.drawEllipse(at(c, 10.5), 110, 110);
        p.setPen(QPen(edge, 8));
        if (b.first)
            p.drawLine(at(0.1, 3), at(w - 0.1, 3));
        if (b.second)
            p.drawLine(at(0.1, 18), at(w - 0.1, 18));
    }
    p.setBrush(Qt::NoBrush);
    for (int r : {1, 2, 19, 20}) {
        const bool one = r <= 2;
        if (one ? !b.first : !b.second)
            continue;
        const bool plus = r == 1 || r == 19, full = b.columns == Board::kColumns;
        const double line = r + (plus ? -0.45 : 0.45), from = full ? 2.6 : 0.6, to = full ? 61.4 : 29.4;
        const QColor c = plus ? QColor(214, 48, 40) : QColor(52, 104, 214);
        p.setPen(QPen(c, 20));
        if (full && (one ? b.split : b.split_second)) {
            p.drawLine(at(from, line), at(31.4, line));
            p.drawLine(at(32.6, line), at(to, line));
        } else {
            p.drawLine(at(from, line), at(to, line));
        }
        if (scale * kP > 5) {
            p.setPen(c);
            for (double x : {full ? 1.7 : 0.35, full ? 62.3 : 30.3})
                text(x, r, plus ? "+" : QString::fromUtf8("−"), full ? 190 : 130);
        }
    }
    if (b.strips && scale * kP >= 8) {
        p.setPen(t["board_text"]);
        for (int c = 1; c <= b.columns; c++)
            if (c == 1 || c % 5 == 0)
                for (double r : {4.0, 17.0})
                    text(c, r, QString::number(c), 95);
        for (int i = 0; i < 5; i++)
            for (double x : {0.35, w - 0.4}) {
                text(x, Board::kTop + i, QString(QChar('j' - i)), 95);
                text(x, Board::kBottom + i, QString(QChar('e' - i)), 95);
            }
        if (number)
            text(0.4, 10.5, QString::number(number), 120);
    }
    p.restore();
    if (scale * kP < 3)
        return;
    std::vector<QPointF> holes;
    for (Point h : b.holes())
        holes.push_back(to_qt(h));
    p.setPen(QPen(t["hole"], scale * kP > 8 ? 78 : 95, Qt::SolidLine, Qt::SquareCap));
    p.save();
    p.setRenderHint(QPainter::Antialiasing, scale * kP > 8);
    p.drawPoints(holes.data(), static_cast<int>(holes.size()));
    p.restore();
}

Point lamp_at(const BoardPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    if (m && package_of(*m).kind == Package::Leads)
        return {(x.place.at.x + x.second.x) / 2, (x.place.at.y + x.second.y) / 2};
    return x.place.at;
}

void board_screen(QPainter &p, const BoardPart &x, const ModuleInfo &m, const std::string &bytes) {
    const Package &k = package_of(m);
    if (k.kind == Package::Header) {
        const Box w = header_board(k, x).second;
        p.save();
        p.translate(to_qt(x.place.at));
        p.rotate(-90.0 * x.place.rotation);
        screen(p, QRectF(QPointF(w.left + 60, w.top + 60), QPointF(w.right - 60, w.bottom - 60)), x, m, bytes);
        p.restore();
        return;
    }
    if (k.kind != Package::Dip) {
        screen(p, x, m, bytes);
        return;
    }
    p.save();
    p.translate(to_qt(x.place.at));
    p.rotate(-90.0 * x.place.rotation);
    screen(p, QRectF(QPointF(k.body.left + 20, k.body.top + 20), QPointF(k.body.right - 20, k.body.bottom - 20)), x, m, bytes);
    p.restore();
}

void board_part(QPainter &p, const BoardPart &x, const SymbolStore &store, const Style &st, double scale) {
    const ModuleInfo *m = store.module(x.module);
    if (m && is_hardware(*m)) { // a binding post
        const QPointF c = to_qt(x.place.at);
        outline(p, st);
        p.setBrush(shade(wire_colour(param_of(x, store, "colour")), st));
        p.drawEllipse(c, 210, 210);
        p.setBrush(shade(kMetal, st));
        p.drawEllipse(c, 105, 105);
        p.setBrush(shade(QColor(60, 60, 64), st));
        p.drawEllipse(c, 50, 50);
        p.setBrush(Qt::NoBrush);
        p.setPen(shade(Theme::current()["reference"], st));
        if (st.texts)
            centred(p, c + QPointF(0, 320), QString::fromStdString(x.ref), 150);
        return;
    }
    if (!m || package_of(*m).kind == Package::Beside) {
        part(p, x, store, st);
        return;
    }
    const Package &k = package_of(*m);
    const QString ref = QString::fromStdString(x.ref), value = value_text(x, store);
    if (k.kind == Package::Leads) {
        two_leads(p, x, store, st, value.isEmpty() ? ref : ref + " " + value);
        return;
    }
    const Box b = body_of(x, store);
    const QRectF body(QPointF(b.left, b.top), QPointF(b.right, b.bottom));
    const QPointF one = to_qt(x.place.at);
    const bool upright = x.place.rotation & 1;

    if (k.kind == Package::Header) { // a board above the others, held by its pins
        const auto [own_box, window_box] = header_board(k, x);
        const QRectF own(QPointF(own_box.left, own_box.top), QPointF(own_box.right, own_box.bottom));
        const QRectF window(QPointF(window_box.left, window_box.top), QPointF(window_box.right, window_box.bottom));
        p.save();
        p.translate(one);
        p.rotate(-90.0 * x.place.rotation);
        outline(p, st);
        QColor board = shade(QColor(24, 92, 56), st);
        board.setAlpha(225); // wires below it still show a little
        p.setBrush(board);
        p.drawRoundedRect(own, 60, 60);
        if (m->behavior.value("turns", false)) { // an encoder: its case, and the knob on its shaft
            p.setBrush(shade(QColor(176, 180, 186), st));
            p.drawRoundedRect(window, 30, 30);
            const double r = window.width() * 0.45;
            p.setBrush(shade(QColor(45, 47, 52), st));
            p.drawEllipse(window.center(), r, r);
            p.setBrush(shade(QColor(70, 73, 80), st));
            p.drawEllipse(window.center(), r * 0.72, r * 0.72);
        } else {
            p.setBrush(shade(QColor(20, 21, 24), st));
            p.drawRect(window.adjusted(-60, -60, 60, 60));
        }
        p.setPen(Qt::NoPen);
        for (const Package::Lead &q : k.leads) { // the pins come through the board
            p.setBrush(shade(QColor(200, 170, 60), st));
            p.drawEllipse(to_qt(q.at), 70, 70);
            p.setBrush(shade(kMetal, st));
            p.drawRect(QRectF(q.at.x - 32, q.at.y - 32, 64, 64));
        }
        if (st.texts) {
            p.setPen(shade(QColor(220, 230, 225), st));
            const bool over = x.place.rotation == 1 || x.place.rotation == 2;
            p.save();
            p.translate(QPointF(own.center().x(), window.bottom() + std::min(250.0, (own.bottom() - window.bottom()) / 2 + 40)));
            if (over)
                p.rotate(180);
            centred(p, {0, 0}, ref + (value.isEmpty() ? "" : "  " + value), 110, own.width() - 200);
            p.restore();
            if (scale > 0.16) // the names of the pins, printed beside them
                for (const Package::Lead &q : k.leads)
                    if (const int i = m->find_pin_number(q.number); i >= 0) {
                        p.save();
                        const bool down = k.leads.size() > 1 && k.leads[1].at.y != k.leads[0].at.y;
                        p.translate(q.at.x + (down ? 190 : 0), q.at.y + (down ? 0 : 150));
                        if (!down)
                            p.rotate(over ? 90 : -90);
                        centred(p, {0, 0}, QString::fromStdString(m->pins[i].name), 55, 150);
                        p.restore();
                    }
        }
        p.restore();
        return;
    }

    const bool can = m->footprint.starts_with("Oscillator:");
    if (k.kind == Package::Dip) { // drawn as if it lay with pin 1 at the left, and turned
        p.save();
        p.translate(one);
        p.rotate(-90.0 * x.place.rotation);
        const QRectF own(QPointF(k.body.left, k.body.top), QPointF(k.body.right, k.body.bottom));
        // Texts are read from the left or from the top.
        const bool over = x.place.rotation == 1 || x.place.rotation == 2;
        auto write = [&](QPointF at, const QString &s, double size, double room) {
            p.save();
            p.translate(at);
            if (over)
                p.rotate(180);
            centred(p, {0, 0}, s, size, room);
            p.restore();
        };
        p.setPen(Qt::NoPen);
        p.setBrush(shade(kMetal, st));
        for (const Package::Lead &q : k.leads) {
            const double to = q.at.y > own.center().y() ? own.bottom() - 10 : own.top() + 10;
            p.drawRect(QRectF(QPointF(q.at.x - 38, q.at.y + (to > q.at.y ? -30 : 30)), QPointF(q.at.x + 38, to)).normalized());
        }
        outline(p, st);
        p.setBrush(shade(can ? QColor(190, 194, 200) : m->footprint.starts_with("Adapter") ? QColor(28, 84, 52) : kPlastic, st));
        p.drawRoundedRect(own, can ? 70 : 20, can ? 70 : 20);
        p.setPen(Qt::NoPen);
        p.setBrush(shade(QColor(16, 17, 19), st));
        if (can) // a dot marks pin 1
            p.drawEllipse(QPointF(0, 0), 38, 38);
        else
            p.drawPie(QRectF(own.left() - 80, own.center().y() - 80, 160, 160), -90 * 16, 180 * 16);
        const bool names = st.texts && scale > 0.16 && !can;
        p.setBrush(shade(QColor(120, 124, 130), st));
        if (!names && !can) // the mark of pin 1
            p.drawEllipse(QPointF(0, -165), 26, 26);
        p.setBrush(Qt::NoBrush);
        if (st.texts) {
            const double room = own.width() - 260, size = std::min(170.0, own.height() * (names ? 0.17 : 0.28));
            const double off = over ? -size * 0.62 : size * 0.62;
            p.setPen(shade(can ? QColor(30, 32, 36) : QColor(225, 228, 232), st));
            write(own.center() - QPointF(0, off), value.isEmpty() ? QString::fromStdString(m->name).toUpper() : value, size, room);
            p.setPen(shade(can ? QColor(20, 80, 95) : QColor(120, 200, 205), st));
            write(own.center() + QPointF(0, off), ref, size, room);
            if (names) { // what the pins are called, for wiring without the datasheet
                p.setPen(shade(QColor(150, 156, 165), st));
                for (const Package::Lead &q : k.leads)
                    if (const int i = m->find_pin_number(q.number); i >= 0) {
                        p.save();
                        p.translate(q.at.x, q.at.y > own.center().y() ? own.bottom() - 100 : own.top() + 100);
                        p.rotate(x.place.rotation == 1 || x.place.rotation == 2 ? 90 : -90);
                        centred(p, {0, 0}, QString::fromStdString(m->pins[i].name), 62, 150);
                        p.restore();
                    }
            }
        }
        p.restore();
        return;
    }
    if (k.kind == Package::Pins) { // a black strip, with a square gold pin in each hole: one row
        outline(p, st);
        p.setBrush(shade(QColor(28, 28, 30), st));
        p.drawRoundedRect(body, 25, 25);
        p.setPen(Qt::NoPen);
        p.setBrush(shade(QColor(212, 175, 55), st));
        const std::vector<PlugPoint> pins = plug_points(x, store);
        for (const PlugPoint &q : pins)
            p.drawRect(QRectF(to_qt(q.at) - QPointF(32, 32), QSizeF(64, 64)));
        if (is_jumper(*m)) { // a shunt on two pins
            p.setBrush(shade(QColor(30, 70, 160), st));
            for (const auto &[a, b] : shunts_of(x, store)) {
                const auto u = std::find_if(pins.begin(), pins.end(), [&](const PlugPoint &q) { return q.pin == a; }),
                           v = std::find_if(pins.begin(), pins.end(), [&](const PlugPoint &q) { return q.pin == b; });
                if (u != pins.end() && v != pins.end())
                    p.drawRoundedRect(QRectF(to_qt(u->at), to_qt(v->at)).normalized().adjusted(-95, -95, 95, 95), 30, 30);
            }
        }
        p.setBrush(Qt::NoBrush);
        if (st.texts) {
            p.setPen(shade(QColor(35, 60, 70), st));
            centred(p, {body.center().x(), body.top() - 75}, ref, 88);
        }
        return;
    }

    for (const PlugPoint &q : plug_points(x, store)) {
        p.setPen(Qt::NoPen);
        p.setBrush(shade(kMetal, st));
        p.drawEllipse(to_qt(q.at), 45, 45);
    }
    outline(p, st);
    if (k.kind == Package::Tact) {
        p.setBrush(shade(QColor(70, 73, 80), st));
        p.drawRoundedRect(body, 30, 30);
        p.setBrush(shade(st.pressed ? QColor(120, 200, 255) : QColor(25, 26, 29), st));
        p.drawEllipse(body.center(), st.pressed ? 150 : 175, st.pressed ? 150 : 175);
    } else if (k.kind == Package::Trimmer) {
        p.setBrush(shade(QColor(40, 90, 190), st));
        p.drawRoundedRect(body, 30, 30);
        double position = 50;
        parse_number(param_of(x, store, "position"), position);
        p.setBrush(shade(QColor(235, 235, 235), st));
        p.drawEllipse(body.center(), 200, 200);
        const double turn = (position / 100 * 270 - 135) * M_PI / 180;
        p.setPen(QPen(shade(QColor(40, 90, 190), st), 55, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(body.center(), body.center() + QPointF(std::sin(turn), -std::cos(turn)) * 150);
    } else if (k.name == "TO-220") {
        p.setBrush(shade(kPlastic, st));
        p.drawRect(body);
        p.setPen(Qt::NoPen);
        p.setBrush(shade(QColor(165, 168, 174), st)); // the tab is at the back
        const Box tab = [&] {
            const Point c = x.place.apply({k.body.left, k.body.top}), d = x.place.apply({k.body.right, k.body.top + 90});
            return Box{std::min(c.x, d.x), std::min(c.y, d.y), std::max(c.x, d.x), std::max(c.y, d.y)};
        }();
        p.drawRect(QRectF(QPointF(tab.left, tab.top), QPointF(tab.right, tab.bottom)));
    } else {
        const QPointF c = body.center();
        p.setBrush(shade(k.name == "TO-18" ? QColor(175, 178, 184) : kPlastic, st));
        if (k.name == "TO-18") {
            p.drawEllipse(c, 235, 235);
        } else { // the flat side is the one to read, with pin 1 on the left
            p.save();
            p.translate(c);
            p.rotate(-90.0 * x.place.rotation);
            QPainterPath half;
            half.arcMoveTo(QRectF(-250, -250, 500, 500), -35);
            half.arcTo(QRectF(-250, -250, 500, 500), -35, 250);
            half.closeSubpath();
            p.drawPath(half);
            p.restore();
        }
    }
    p.setBrush(Qt::NoBrush);
    if (!st.texts)
        return;
    const QString text = value.isEmpty() || k.kind == Package::Tact ? ref : ref + " " + value;
    if (k.kind == Package::Inline && k.name != "TO-18") {
        p.setPen(shade(QColor(225, 228, 232), st));
        centred(p, body.center() - QPointF(upright ? 45 : 0, upright ? 0 : 20), value, 105, 440, upright);
        p.setPen(shade(QColor(35, 60, 70), st));
        centred(p, upright ? QPointF(body.left() - 80, body.center().y()) : QPointF(body.center().x(), body.top() - 120), ref,
                88, 1e9, upright);
    } else {
        p.setPen(shade(QColor(35, 60, 70), st));
        centred(p, {body.center().x(), body.top() - 75}, text, 88);
    }
}

Lanes wire_lanes(const std::vector<BoardWire> &wires) {
    struct Piece {
        bool lies;
        int line, from, to, lane;
    };
    Lanes out(wires.size());
    std::vector<Piece> all;
    for (std::size_t i = 0; i < wires.size(); i++) {
        const auto &p = wires[i].points;
        if (!wires[i].flat)
            continue;
        const std::size_t before = all.size();
        for (std::size_t k = 1; k < p.size(); k++) {
            const bool lies = p[k].y == p[k - 1].y;
            const int a = lies ? p[k - 1].x : p[k - 1].y, b = lies ? p[k].x : p[k].y;
            Piece q{lies, lies ? p[k].y : p[k].x, std::min(a, b), std::max(a, b), 0};
            std::set<int> taken;
            for (std::size_t j = 0; j < before; j++) // only other wires
                if (const Piece &o = all[j]; o.lies == q.lies && o.line == q.line && o.from < q.to && q.from < o.to)
                    taken.insert(o.lane);
            for (int n = 0; taken.contains(q.lane); n++) // 0, 1, -1, 2, -2...
                q.lane = n % 2 ? -(n + 1) / 2 : n / 2 + 1;
            out[i].push_back(q.lane);
            all.push_back(q);
        }
    }
    return out;
}

QPainterPath wire_path(const BoardWire &w, const std::vector<int> &lanes) {
    QPainterPath path(to_qt(w.points.front()));
    if (w.flat) {
        // Wires on one line lie side by side.
        const std::size_t n = w.points.size() - 1; // segments
        auto aside = [&](std::size_t k) {
            const double d = k < lanes.size() ? lanes[k] * kWireWidth : 0;
            return w.points[k].y == w.points[k + 1].y ? QPointF(0, d) : QPointF(d, 0);
        };
        std::vector<QPointF> p{to_qt(w.points.front())};
        auto along = [&](std::size_t from, std::size_t to) { // a little way from an end
            const QPointF d = to_qt(w.points[to]) - to_qt(w.points[from]);
            const double len = std::hypot(d.x(), d.y());
            return len > 0 ? d / len * std::min(len / 3, 160.0) : QPointF();
        };
        if (const QPointF o = aside(0); !o.isNull())
            p.push_back(p.front() + o + along(0, 1));
        for (std::size_t k = 1; k < n; k++)
            p.push_back(to_qt(w.points[k]) + aside(k - 1) + aside(k));
        if (const QPointF o = aside(n - 1); !o.isNull())
            p.push_back(to_qt(w.points[n]) + o + along(n, n - 1));
        p.push_back(to_qt(w.points[n]));
        for (std::size_t k = 1; k + 1 < p.size(); k++) { // bent, not folded
            const QPointF in = p[k - 1] - p[k], next = p[k + 1] - p[k];
            const double a = std::hypot(in.x(), in.y()), b = std::hypot(next.x(), next.y());
            const double r = std::min({kBend * 100, a / 2, b / 2});
            if (a < 1 || b < 1)
                continue;
            path.lineTo(p[k] + in / a * r);
            path.quadTo(p[k], p[k] + next / b * r);
        }
        path.lineTo(p.back());
        return path;
    }
    // A jumper bows to one side, more if it is long, so that neighbours do not hide each other.
    const QPointF a = to_qt(w.points.front()), b = to_qt(w.points.back()), d = b - a;
    const double length = std::hypot(d.x(), d.y());
    const int vary = static_cast<int>((w.points.front().x / kPitch * 7 + w.points.back().y / kPitch * 3) % 5);
    const double bow = length < 1 ? 0 : std::min(0.1 + vary * 0.02, 500 / length);
    const QPointF side = QPointF(-d.y(), d.x()) * (d.x() < 0 || (d.x() == 0 && d.y() < 0) ? -bow : bow);
    path.cubicTo(a + d * 0.25 - side, b - d * 0.25 - side, b);
    return path;
}

void board_wire(QPainter &p, const BoardWire &w, const Style &st, std::optional<QColor> level, const std::vector<int> &lanes) {
    if (w.points.size() < 2)
        return;
    const QPainterPath path = wire_path(w, lanes);
    const QColor c = shade(level.value_or(wire_colour(w.colour)), st);
    const double width = w.flat ? kWireWidth - 25 : 56;
    p.setBrush(Qt::NoBrush);
    const Qt::PenCapStyle cap = Qt::RoundCap;
    p.setPen(QPen(st.selected ? Theme::current()["selection"] : shade(c.darker(170), st), width + (st.selected ? 44 : 18),
                  Qt::SolidLine, cap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(QPen(c, width, Qt::SolidLine, cap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(Qt::NoPen);
    p.setBrush(shade(w.flat ? kMetal : QColor(45, 46, 50), st)); // bare ends, or the plugs of a jumper
    for (Point q : {w.points.front(), w.points.back()})
        p.drawRect(QRectF(q.x - 38, q.y - 38, 76, 76));
    p.setBrush(Qt::NoBrush);
}

} // namespace render
