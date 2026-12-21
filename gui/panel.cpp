// SPDX-License-Identifier: AGPL-3.0-or-later
#include "panel.h"

#include <QInputDialog>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "theseus/module.h"

namespace panel {

namespace {

constexpr double kSweep = 300; // degrees that a knob turns, from its lowest value to its highest

QFont printed(int pixels, bool bold = true) {
    QFont f("Sans");
    f.setPixelSize(pixels);
    f.setBold(bold);
    f.setLetterSpacing(QFont::PercentageSpacing, 104);
    return f;
}

// "10 mV/div", "3.5 V" or "1k" as a number; units and spaces are left out.
bool read_value(QString text, double &out) {
    text = text.trimmed();
    text.remove(QRegularExpression("/div$"));
    text.remove(QRegularExpression("\\s*(V|A|s|Hz|Ω|%|V²)$"));
    text.remove(' ');
    return theseus::parse_number(text.toStdString(), out);
}

} // namespace

const Colours &colours() {
    static const Colours c{
        .face = QColor("#3b3e43"),
        .face_dark = QColor("#25272b"),
        .section = QColor("#d6cfbb"),
        .section_edge = QColor("#a79f89"),
        .print = QColor("#34322c"),
        .print_on_face = QColor("#d6cfbb"),
        .knob = QColor("#2b2d31"),
        .knob_edge = QColor("#101113"),
        .key = QColor("#c4c0b6"),
        .key_pressed = QColor("#a39f95"),
        .screen = QColor("#050807"),
        .graticule = QColor("#3c4b49"),
        .channel = {QColor("#f2d530"), QColor("#39c7e6"), QColor("#e65ccf"), QColor("#55d65f"), QColor("#ff8c3a")},
        .red = QColor("#ff3b2a"),
        .green = QColor("#4cff6a"),
        .amber = QColor("#ffb63a"),
    };
    return c;
}

// ---------------------------------------------------------------- face, sections and print

Face::Face(QString name, QWidget *parent) : QWidget(parent), name_(std::move(name)) {
    setAutoFillBackground(false);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void Face::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0, c.face.lighter(112));
    g.setColorAt(1, c.face);
    p.fillRect(rect(), g);
    p.setPen(QPen(c.face_dark, 3));
    p.drawRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
    for (QPointF at : {QPointF(9, 9), QPointF(width() - 9, 9), QPointF(9, height() - 9), QPointF(width() - 9, height() - 9)}) {
        p.setPen(QPen(c.face_dark, 1));
        p.setBrush(c.face.lighter(135));
        p.drawEllipse(at, 3.5, 3.5);
        p.drawLine(at + QPointF(-2.2, -2.2), at + QPointF(2.2, 2.2));
    }
    if (!name_.isEmpty()) {
        p.setFont(printed(11));
        p.setPen(c.print_on_face);
        p.drawText(QRectF(18, 4, width() - 36, 18), Qt::AlignLeft | Qt::AlignVCenter, name_);
    }
}

Section::Section(QString title, QWidget *parent) : QWidget(parent), title_(std::move(title)) {}

void Section::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(c.section_edge, 1));
    p.setBrush(c.section);
    p.drawRoundedRect(r, 4, 4);
    if (title_.isEmpty())
        return;
    p.setFont(printed(10));
    const QFontMetricsF m(p.font());
    const double w = m.horizontalAdvance(title_) + 14;
    const QRectF band((width() - w) / 2, 3, w, 14);
    p.setPen(Qt::NoPen);
    p.setBrush(c.print);
    p.drawRoundedRect(band, 2, 2);
    p.setPen(c.section);
    p.drawText(band, Qt::AlignCenter, title_);
}

Print::Print(QString text, bool on_section, int pixels, QWidget *parent)
    : QWidget(parent), text_(std::move(text)), on_section_(on_section), pixels_(pixels) {}

QSize Print::sizeHint() const {
    const QFontMetrics m(printed(pixels_));
    return {m.horizontalAdvance(text_) + 4, m.height() + 2};
}

void Print::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setFont(printed(pixels_));
    p.setPen(on_section_ ? colours().print : colours().print_on_face);
    p.drawText(rect(), Qt::AlignCenter, text_);
}

// ---------------------------------------------------------------- knob

Knob::Knob(QString caption, int diameter, QWidget *parent) : QWidget(parent), caption_(std::move(caption)), diameter_(diameter) {
    setCursor(Qt::SizeVerCursor);
    setFocusPolicy(Qt::WheelFocus);
    update_tip();
}

void Knob::set_steps(std::vector<double> steps) {
    steps_ = std::move(steps);
    set_value(value_);
}

void Knob::set_endless() {
    steps_.clear();
    endless_ = true;
    min_ = -1e15, max_ = 1e15, step_ = fine_ = 1;
    update_tip();
}

void Knob::set_range(double min, double max, double step, double fine) {
    steps_.clear();
    endless_ = false;
    min_ = min, max_ = max, step_ = step, fine_ = fine;
    set_value(value_);
}

void Knob::set_value(double v) {
    if (!steps_.empty()) { // the nearest step, by ratio when all are above zero
        const bool ratio = steps_.front() > 0 && v > 0;
        auto distance = [&](double s) { return ratio ? std::abs(std::log(s / v)) : std::abs(s - v); };
        v = *std::min_element(steps_.begin(), steps_.end(), [&](double a, double b) { return distance(a) < distance(b); });
    } else {
        v = std::clamp(v, min_, max_);
    }
    if (v == value_)
        return;
    value_ = v;
    update_tip();
    update();
    Q_EMIT value_changed(v);
}

void Knob::turn(int clicks, bool fine) {
    if (!steps_.empty()) {
        const auto it = std::find(steps_.begin(), steps_.end(), value_);
        const int i = it == steps_.end() ? 0 : int(it - steps_.begin());
        set_value(steps_[std::size_t(std::clamp(i + clicks, 0, int(steps_.size()) - 1))]);
    } else {
        const double s = fine ? fine_ : step_;
        set_value(std::round((value_ + clicks * s) / s) * s); // no drift from adding steps
    }
}

double Knob::angle() const {
    if (endless_)
        return std::fmod(value_ * 18, 360);
    double part = 0;
    if (!steps_.empty()) {
        const auto it = std::find(steps_.begin(), steps_.end(), value_);
        part = steps_.size() < 2 || it == steps_.end() ? 0 : double(it - steps_.begin()) / double(steps_.size() - 1);
    } else if (max_ > min_) {
        part = (value_ - min_) / (max_ - min_);
    }
    return -kSweep / 2 + part * kSweep;
}

void Knob::update_tip() {
    if (endless_) {
        setToolTip(caption_ + (push_ ? ": turn with the wheel or drag its rim up and down. Click its cap to press it"
                                     : ": turn with the wheel or drag up and down"));
        return;
    }
    const QString v = text_ ? text_(value_) : QString::number(value_);
    setToolTip(caption_ + ": " + v + "\nTurn with the wheel or drag up and down" + (steps_.empty() ? ", Ctrl for fine steps" : "") +
               ". Double click to type a value");
}

QSize Knob::sizeHint() const {
    const QFontMetrics m(printed(9));
    return {std::max(diameter_ + 16, m.horizontalAdvance(caption_) + 6), tall() + 12 + (caption_.isEmpty() ? 0 : m.height() + 2)};
}

int Knob::tall() const { return look_ == Slider ? 100 : diameter_; }

// A small blue box with a brass screw.
void Knob::paint_trimmer(QPainter &p) const {
    const Colours &c = colours();
    const double r = diameter_ / 2.0;
    const QPointF centre(width() / 2.0, 6 + r);
    p.setPen(QPen(hasFocus() ? c.amber : c.knob_edge, 1));
    p.setBrush(colour_.isValid() ? colour_ : QColor("#2f62b5"));
    p.drawRoundedRect(QRectF(centre - QPointF(r, r), QSizeF(2 * r, 2 * r)), 2, 2);
    QRadialGradient screw(centre - QPointF(r / 4, r / 4), r);
    screw.setColorAt(0, QColor("#f0dc9c"));
    screw.setColorAt(1, QColor("#a58a3c"));
    p.setPen(QPen(c.knob_edge, 1));
    p.setBrush(screw);
    p.drawEllipse(centre, r * 0.68, r * 0.68);
    p.save();
    p.translate(centre);
    p.rotate(angle());
    p.setPen(QPen(QColor("#4b3c12"), 2.6));
    p.drawLine(QPointF(0, -r * 0.6), QPointF(0, r * 0.4)); // one end of the slot is longer, so it points
    p.drawLine(QPointF(-r * 0.3, 0), QPointF(r * 0.3, 0));
    p.restore();
}

void Knob::paint_slider(QPainter &p) const {
    const Colours &c = colours();
    const double x = width() / 2.0, top = 16, bottom = 6 + tall() - 10;
    p.setPen(QPen(c.print, 1));
    for (int i = 0; i <= 10; i++) {
        const double y = top + (bottom - top) * i / 10, l = i % 5 ? 4 : 7;
        p.drawLine(QPointF(x - 13 - l, y), QPointF(x - 13, y));
        p.drawLine(QPointF(x + 13, y), QPointF(x + 13 + l, y));
    }
    p.setPen(QPen(c.section_edge, 1));
    p.setBrush(c.knob_edge);
    p.drawRoundedRect(QRectF(x - 2.5, top - 6, 5, bottom - top + 12), 2, 2);
    const double y = bottom - (bottom - top) * (angle() + kSweep / 2) / kSweep;
    const QRectF cap(x - 11, y - 9, 22, 18);
    const QColor body = colour_.isValid() ? colour_ : c.knob.lighter(130);
    QLinearGradient g(cap.topLeft(), cap.bottomLeft());
    g.setColorAt(0, body.lighter(150));
    g.setColorAt(0.5, body.darker(115));
    g.setColorAt(1, body.lighter(115));
    p.setPen(QPen(hasFocus() ? c.amber : c.knob_edge, 1));
    p.setBrush(g);
    p.drawRoundedRect(cap, 2, 2);
    p.setPen(QPen(body.lightnessF() > 0.6 ? c.print : c.section, 1.6));
    p.drawLine(QPointF(cap.left() + 2, y), QPointF(cap.right() - 2, y));
}

void Knob::slide_to(double y) {
    const double top = 16, bottom = 6 + tall() - 10, v = min_ + (max_ - min_) * (bottom - y) / (bottom - top);
    set_value(std::round(v / fine_) * fine_);
}

void Knob::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    Colours c = colours();
    if (!caption_.isEmpty()) {
        p.setFont(printed(9));
        p.setPen(c.print);
        p.drawText(QRectF(0, 6 + tall() + 8, width(), height() - tall() - 14), Qt::AlignHCenter | Qt::AlignTop, caption_);
    }
    if (look_ != Round) {
        look_ == Trimmer ? paint_trimmer(p) : paint_slider(p);
        return;
    }
    if (colour_.isValid())
        c.knob = colour_;
    const double r = diameter_ / 2.0;
    const QPointF centre(width() / 2.0, 6 + r);
    // Marks around it: the ends of its turn, and each step of a switch.
    p.setPen(QPen(c.print, 1.2));
    const int ticks = endless_ ? 20 : steps_.empty() ? 11 : int(std::min<std::size_t>(steps_.size(), 25));
    for (int i = 0; i < ticks; i++) {
        const double sweep = endless_ ? 360 - 360.0 / ticks : kSweep;
        const double a = (-sweep / 2 + sweep * i / std::max(1, ticks - 1) - 90) * M_PI / 180;
        const QPointF d(std::cos(a), std::sin(a));
        p.drawLine(centre + d * (r + 2), centre + d * (r + (!endless_ && (i == 0 || i == ticks - 1) ? 6 : 4)));
    }
    if (mark_.isValid()) {
        p.setPen(QPen(mark_, 3));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(centre, r + 0.5, r + 0.5);
    }
    // The skirt, and the cap with its grip.
    QRadialGradient skirt(centre - QPointF(r / 3, r / 3), r * 1.4);
    skirt.setColorAt(0, c.knob.lighter(170));
    skirt.setColorAt(1, c.knob);
    p.setPen(QPen(c.knob_edge, 1));
    p.setBrush(skirt);
    p.drawEllipse(centre, r - 1, r - 1);
    QRadialGradient cap(centre - QPointF(r / 4, r / 4), r);
    cap.setColorAt(0, down_ ? c.knob.lighter(110) : colour_.isValid() ? c.knob.lighter(140) : c.knob.lighter(210));
    cap.setColorAt(1, down_ ? c.knob.darker(120) : c.knob.lighter(120));
    p.setBrush(cap);
    p.drawEllipse(centre, r * (down_ ? 0.66 : 0.72), r * (down_ ? 0.66 : 0.72));
    const double a = (angle() - 90) * M_PI / 180;
    const QPointF d(std::cos(a), std::sin(a));
    p.setPen(QPen(colour_.isValid() && colour_.lightnessF() > 0.6 ? c.print : c.section, 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(centre + d * r * 0.28, centre + d * (r - 3));
    if (hasFocus()) {
        p.setPen(QPen(c.amber, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(centre, r + 7, r + 7);
    }
}

void Knob::wheelEvent(QWheelEvent *e) {
    wheel_ += e->angleDelta().y() / 120.0;
    const int clicks = int(wheel_);
    wheel_ -= clicks;
    if (clicks)
        turn(clicks, e->modifiers() & Qt::ControlModifier);
    e->accept();
}

void Knob::mousePressEvent(QMouseEvent *e) {
    drag_y_ = e->position().y();
    setFocus();
    if (look_ == Slider && e->button() == Qt::LeftButton)
        slide_to(e->position().y());
    const QPointF from = e->position() - QPointF(width() / 2.0, 6 + diameter_ / 2.0);
    if (push_ && e->button() == Qt::LeftButton && std::hypot(from.x(), from.y()) < diameter_ * 0.36) {
        down_ = true;
        update();
        Q_EMIT pressed();
    }
}

void Knob::mouseReleaseEvent(QMouseEvent *e) {
    if (!down_ || e->button() != Qt::LeftButton)
        return;
    down_ = false;
    update();
    Q_EMIT released();
}

void Knob::mouseMoveEvent(QMouseEvent *e) {
    if (!(e->buttons() & Qt::LeftButton) || down_)
        return;
    if (look_ == Slider) {
        slide_to(e->position().y());
        return;
    }
    const double px = steps_.empty() ? 4 : 14; // per click
    const int clicks = int((drag_y_ - e->position().y()) / px);
    if (clicks) {
        drag_y_ -= clicks * px;
        turn(clicks, e->modifiers() & Qt::ControlModifier);
    }
}

void Knob::mouseDoubleClickEvent(QMouseEvent *) {
    if (endless_)
        return;
    bool ok = false;
    const QString now = text_ ? text_(value_) : QString::number(value_);
    const QString typed = QInputDialog::getText(this, caption_, caption_ + ":", QLineEdit::Normal, now, &ok);
    if (double v = 0; ok && read_value(typed, v))
        set_value(v);
}

// ---------------------------------------------------------------- keys and lamps

Key::Key(QString text, QColor lamp, QWidget *parent) : QAbstractButton(parent), lamp_(lamp) {
    setText(std::move(text));
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
}

void Key::set_lamp(QColor colour, bool lit) {
    lamp_ = colour;
    lit_ = lit;
    own_lamp_ = true;
    update();
}

QSize Key::sizeHint() const {
    const QFontMetrics m(printed(9));
    int wide = 0;
    const QStringList lines = text().split('\n');
    for (const QString &l : lines)
        wide = std::max(wide, m.horizontalAdvance(l));
    return {std::max(44, wide + 14), (lamp_.isValid() || own_lamp_ ? 22 : 16) + m.height() * int(lines.size())};
}

void Key::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    const bool down = isDown();
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1).translated(0, down ? 1 : 0);
    p.setPen(QPen(c.knob_edge, 1));
    p.setBrush(c.knob_edge);
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 2, -1, 0), 3, 3); // its shadow
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    const QColor body = down ? c.key_pressed : c.key;
    g.setColorAt(0, body.lighter(112));
    g.setColorAt(1, body);
    p.setBrush(g);
    p.drawRoundedRect(r.adjusted(0, 0, 0, -1), 3, 3);
    QRectF text_area = r;
    if (lamp_.isValid()) {
        const bool lit = own_lamp_ ? lit_ : isChecked();
        const QRectF bar(r.left() + 7, r.top() + 4, r.width() - 14, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(lit ? lamp_ : lamp_.darker(330));
        p.drawRoundedRect(bar, 1.5, 1.5);
        if (lit) {
            QColor glow = lamp_;
            glow.setAlpha(70);
            p.setBrush(glow);
            p.drawRoundedRect(bar.adjusted(-2, -2, 2, 2), 3, 3);
        }
        text_area.setTop(bar.bottom());
    }
    p.setFont(printed(9));
    p.setPen(isEnabled() ? c.print : c.section_edge);
    p.drawText(text_area, Qt::AlignCenter, text());
    if (hasFocus()) {
        p.setPen(QPen(c.amber, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(2, 2, -2, -3), 2, 2);
    }
}

Push::Push(Look look, QColor cap, QWidget *parent) : QAbstractButton(parent), look_(look), cap_(cap) {
    setCursor(Qt::PointingHandCursor);
    if (!cap_.isValid())
        cap_ = look == Small ? QColor("#3a3b3d") : look == Square ? QColor("#d8d6cf") : QColor("#c8372a");
}

QSize Push::sizeHint() const {
    const int side = look_ == Large ? 68 : look_ == Small ? 28 : 42;
    return {side, side};
}

void Push::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    const bool in = isDown() || isChecked();
    const QPointF middle = QRectF(rect()).center();
    const double r = width() / 2.0 - 2;
    const QRectF outer(middle - QPointF(r, r), QSizeF(2 * r, 2 * r));
    const bool square = look_ == Square, small = look_ == Small;
    auto shape = [&](double by, double corner) {
        const QRectF at = outer.adjusted(by, by, -by, -by);
        square || (by == 0 && small) ? p.drawRoundedRect(at, corner, corner) : p.drawEllipse(at);
    };
    QRadialGradient ring(middle - QPointF(r / 4, r / 3), r * 1.8);
    ring.setColorAt(0, square ? c.knob.lighter(130) : QColor("#d9d9d6"));
    ring.setColorAt(1, square ? c.knob : QColor("#6d6e6c"));
    p.setPen(QPen(c.knob_edge, 1));
    p.setBrush(ring);
    shape(0, 4);
    QRadialGradient cap(middle - QPointF(r / 5, r / 4), r * 1.3);
    const QColor body = in ? cap_.darker(130) : cap_;
    cap.setColorAt(0, body.lighter(in ? 108 : 135));
    cap.setColorAt(1, body.darker(125));
    p.setBrush(cap);
    shape((small ? r * 0.4 : square ? 4 : r * 0.24) + (in ? 1.5 : 0), 3);
    if (isCheckable()) { // the light in it tells that it is in
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked() ? c.amber : c.amber.darker(330));
        p.drawRoundedRect(QRectF(middle.x() - 8, middle.y() - 2.5, 16, 5), 2, 2);
    }
    if (hasFocus()) {
        p.setPen(QPen(c.amber, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        shape(2, 3);
    }
}

Toggle::Toggle(Look look, QColor colour, QWidget *parent) : QAbstractButton(parent), look_(look), colour_(colour) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    if (!colour_.isValid())
        colour_ = look == Slide ? QColor("#e4e2da") : colours().knob;
}

QSize Toggle::sizeHint() const { return look_ == Slide ? QSize(34, 58) : look_ == Rocker ? QSize(38, 60) : QSize(42, 58); }

void Toggle::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    const bool on = isChecked();
    const double x = width() / 2.0;
    const QPen edge(hasFocus() ? c.amber : c.knob_edge, 1);
    if (look_ == Rocker) {
        const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1), body = frame.adjusted(4, 4, -4, -4);
        p.setPen(edge);
        p.setBrush(c.knob.darker(130));
        p.drawRoundedRect(frame, 4, 4);
        // The half that is pushed in is dark, the other one stands out and catches the light.
        QLinearGradient g(body.topLeft(), body.bottomLeft());
        const QColor in = colour_.darker(150), out = colour_.lighter(145);
        g.setColorAt(0, on ? in : out);
        g.setColorAt(0.49, on ? colour_.darker(120) : colour_);
        g.setColorAt(0.51, on ? colour_ : colour_.darker(120));
        g.setColorAt(1, on ? out : in);
        p.setPen(QPen(c.knob_edge, 1));
        p.setBrush(g);
        p.drawRoundedRect(body, 2, 2);
        p.setPen(QPen(colour_.lightnessF() > 0.6 ? c.print : c.section, 2));
        p.drawLine(QPointF(x, body.top() + 8), QPointF(x, body.top() + 17));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(x, body.bottom() - 12), 4.5, 4.5);
        return;
    }
    p.setFont(printed(8));
    p.setPen(on ? c.print : c.section_edge);
    p.drawText(QRectF(0, 0, width(), 10), Qt::AlignCenter, "ON");
    if (look_ == Slide) {
        const QRectF frame(x - 11, 13, 22, 43);
        p.setPen(edge);
        p.setBrush(QColor("#a9aaa7"));
        p.drawRoundedRect(frame, 2, 2);
        const QRectF slot = frame.adjusted(4, 5, -4, -5);
        p.setPen(QPen(c.knob_edge, 1));
        p.setBrush(c.knob_edge);
        p.drawRect(slot);
        const QRectF handle(slot.left() + 0.5, on ? slot.top() + 0.5 : slot.bottom() - 17.5, slot.width() - 1, 17);
        p.setBrush(colour_);
        p.drawRoundedRect(handle, 1.5, 1.5);
        p.setPen(QPen(colour_.darker(150), 1));
        for (int i = -1; i <= 1; i++)
            p.drawLine(QPointF(handle.left() + 2, handle.center().y() + 4 * i), QPointF(handle.right() - 2, handle.center().y() + 4 * i));
        return;
    }
    const QPointF middle(x, 35);
    QRadialGradient nut(middle - QPointF(4, 5), 26);
    nut.setColorAt(0, QColor("#dededb"));
    nut.setColorAt(1, QColor("#6d6e6c"));
    p.setPen(edge);
    p.setBrush(nut);
    p.drawEllipse(middle, 13, 13);
    p.setBrush(c.knob);
    p.drawEllipse(middle, 7, 7);
    const double end = on ? -18 : 16;
    const QPointF lever[] = {middle + QPointF(-3, 0), middle + QPointF(3, 0), middle + QPointF(5, end), middle + QPointF(-5, end)};
    QLinearGradient metal(middle - QPointF(5, 0), middle + QPointF(5, 0));
    metal.setColorAt(0, QColor("#8b8c8a"));
    metal.setColorAt(0.4, QColor("#f4f4f1"));
    metal.setColorAt(1, QColor("#777876"));
    p.setPen(QPen(c.knob_edge, 0.8));
    p.setBrush(metal);
    p.drawPolygon(lever, 4);
    p.drawEllipse(middle + QPointF(0, end), 5.5, 4.5);
}

Choice::Choice(QString caption, std::vector<Option> options, QColor lamp, QWidget *parent)
    : Key({}, lamp, parent), caption_(std::move(caption)), options_(std::move(options)) {
    show_choice();
    connect(this, &QAbstractButton::clicked, this, [this] {
        index_ = (index_ + 1) % int(options_.size());
        show_choice();
        Q_EMIT chosen(value());
    });
}

void Choice::set_value(const QString &v) {
    for (int i = 0; i < int(options_.size()); i++)
        if (options_[std::size_t(i)].value == v && i != index_) {
            index_ = i;
            show_choice();
            Q_EMIT chosen(value());
        }
}

void Choice::set_options(std::vector<Option> options) {
    const QString was = value();
    options_ = std::move(options);
    index_ = 0;
    for (int i = 0; i < int(options_.size()); i++)
        if (options_[std::size_t(i)].value == was)
            index_ = i;
    show_choice();
}

void Choice::show_choice() {
    setText(caption_.isEmpty() ? options_[std::size_t(index_)].label : caption_ + "\n" + options_[std::size_t(index_)].label);
    updateGeometry();
    update();
}

Lamp::Lamp(QString caption, QColor colour, QWidget *parent) : QWidget(parent), caption_(std::move(caption)), colour_(colour) {}

void Lamp::set_on(bool on) {
    if (on != on_)
        on_ = on, update();
}

QSize Lamp::sizeHint() const { return {QFontMetrics(printed(9)).horizontalAdvance(caption_) + 20, 16}; }

void Lamp::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF at(7, height() / 2.0);
    if (on_) {
        QRadialGradient glow(at, 8);
        glow.setColorAt(0, colour_);
        glow.setColorAt(1, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(at, 8, 8);
    }
    p.setPen(QPen(colours().knob_edge, 1));
    p.setBrush(on_ ? colour_.lighter(130) : colour_.darker(350));
    p.drawEllipse(at, 4, 4);
    p.setFont(printed(9));
    p.setPen(colours().print);
    p.drawText(QRectF(15, 0, width() - 15, height()), Qt::AlignLeft | Qt::AlignVCenter, caption_);
}

// ---------------------------------------------------------------- segments

unsigned segments_of(QChar ch) {
    // Bits a to g are 0 to 6: a at the top, then clockwise, g in the middle.
    switch (ch.toLatin1()) {
    case '0': case 'O': case 'D': return 0x3f;
    case '1': case 'I': return 0x06;
    case '2': case 'Z': return 0x5b;
    case '3': return 0x4f;
    case '4': return 0x66;
    case '5': case 'S': case 's': return 0x6d;
    case '6': case 'G': return 0x7d;
    case '7': return 0x07;
    case '8': case 'B': return 0x7f;
    case '9': case 'g': return 0x6f;
    case 'A': case 'a': return 0x77;
    case 'b': return 0x7c;
    case 'C': return 0x39;
    case 'c': return 0x58;
    case 'd': return 0x5e;
    case 'E': case 'e': return 0x79;
    case 'F': case 'f': return 0x71;
    case 'H': return 0x76;
    case 'h': return 0x74;
    case 'i': return 0x04;
    case 'J': case 'j': return 0x1e;
    case 'L': case 'l': return 0x38;
    case 'n': case 'N': return 0x54;
    case 'o': return 0x5c;
    case 'P': case 'p': return 0x73;
    case 'r': case 'R': return 0x50;
    case 't': case 'T': return 0x78;
    case 'U': case 'V': return 0x3e;
    case 'u': case 'v': return 0x1c;
    case 'y': case 'Y': return 0x6e;
    case '-': return 0x40;
    case '_': return 0x08;
    default: return 0;
    }
}

namespace {

// One digit of seven segments and a point, in a box `r`, a little slanted.
void draw_digit(QPainter &p, QRectF r, unsigned bits, bool point, const QColor &on, const QColor &off) {
    const double w = r.width() * 0.78, h = r.height(), t = std::max(1.0, h * 0.11), slant = h * 0.08;
    auto at = [&](double x, double y) { return QPointF(r.left() + x + slant * (1 - y / h), r.top() + y); };
    // Each segment as a hexagon from one end to the other.
    auto segment = [&](QPointF a, QPointF b, bool lit) {
        const QPointF d = (b - a) / std::hypot(b.x() - a.x(), b.y() - a.y());
        const QPointF n(-d.y(), d.x());
        const double g = t * 0.6;
        QPainterPath path;
        path.moveTo(a + d * g * 0.3);
        path.lineTo(a + d * g + n * t / 2);
        path.lineTo(b - d * g + n * t / 2);
        path.lineTo(b - d * g * 0.3);
        path.lineTo(b - d * g - n * t / 2);
        path.lineTo(a + d * g - n * t / 2);
        path.closeSubpath();
        p.fillPath(path, lit ? on : off);
    };
    const QPointF tl = at(t / 2, t / 2), tr = at(w - t / 2, t / 2), ml = at(t / 2, h / 2), mr = at(w - t / 2, h / 2),
                  bl = at(t / 2, h - t / 2), br = at(w - t / 2, h - t / 2);
    segment(tl, tr, bits & 1);
    segment(tr, mr, bits & 2);
    segment(mr, br, bits & 4);
    segment(bl, br, bits & 8);
    segment(ml, bl, bits & 16);
    segment(tl, ml, bits & 32);
    segment(ml, mr, bits & 64);
    const QPointF dot = at(w + t * 0.9, h - t / 2);
    p.setPen(Qt::NoPen);
    p.setBrush(point ? on : off);
    p.drawEllipse(dot, t * 0.6, t * 0.6);
}

void draw_wave(QPainter &p, QRectF r, const QString &kind, const QColor &colour) {
    QPainterPath path;
    const double l = r.left(), w = r.width(), mid = r.center().y(), a = r.height() / 2;
    if (kind == "~sine") {
        path.moveTo(l, mid);
        for (int i = 1; i <= 32; i++)
            path.lineTo(l + w * i / 32, mid - a * std::sin(2 * M_PI * i / 32));
    } else if (kind == "~triangle") {
        path.moveTo(l, mid);
        path.lineTo(l + w / 4, mid - a);
        path.lineTo(l + 3 * w / 4, mid + a);
        path.lineTo(l + w, mid);
    } else {
        path.moveTo(l, mid + a);
        path.lineTo(l, mid - a);
        path.lineTo(l + w / 2, mid - a);
        path.lineTo(l + w / 2, mid + a);
        path.lineTo(l + w, mid + a);
        path.lineTo(l + w, mid - a);
    }
    p.setPen(QPen(colour, std::max(1.2, r.height() * 0.14), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

} // namespace

Glass::Glass(Style style, QSizeF units, QWidget *parent) : QWidget(parent), style_(style), units_(units) {
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

int Glass::add_digits(int count, QRectF where) {
    fields_.push_back({count, where, {}});
    update();
    return int(fields_.size()) - 1;
}

int Glass::add_mark(QString text, QRectF where) {
    marks_.push_back({std::move(text), where});
    update();
    return int(marks_.size()) - 1;
}

void Glass::set_digits(int field, QString text) {
    Field &f = fields_[std::size_t(field)];
    if (f.text != text)
        f.text = std::move(text), update();
}

void Glass::set_cursor(int field, int digit) {
    Field &f = fields_[std::size_t(field)];
    if (f.cursor != digit)
        f.cursor = digit, update();
}

void Glass::set_mark(int m, bool on) {
    Mark &x = marks_[std::size_t(m)];
    if (x.on != on)
        x.on = on, update();
}

QSize Glass::sizeHint() const { return (units_ * scale_).toSize() + QSize(8, 8); }

void Glass::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    const bool lcd = style_ == Lcd;
    const QColor glass = lcd ? QColor("#a9b59a") : QColor("#140909");
    const QColor on = lcd ? QColor("#1b2216") : style_ == Red ? c.red : c.green;
    QColor off = on;
    off.setAlphaF(lcd ? 0.07 : 0.09);
    // The bezel around the glass, then the glass.
    p.setPen(Qt::NoPen);
    p.setBrush(c.face_dark);
    p.drawRoundedRect(rect(), 4, 4);
    const QRectF inner = QRectF(rect()).adjusted(4, 4, -4, -4);
    QLinearGradient g(inner.topLeft(), inner.bottomLeft());
    g.setColorAt(0, glass.lighter(lcd ? 106 : 140));
    g.setColorAt(1, glass);
    p.setBrush(g);
    p.drawRoundedRect(inner, 2, 2);
    const double s = std::min(inner.width() / units_.width(), inner.height() / units_.height());
    p.translate(inner.topLeft() + QPointF(inner.width() - units_.width() * s, inner.height() - units_.height() * s) / 2);
    auto box = [&](QRectF u) { return QRectF(u.topLeft() * s, u.size() * s); };
    for (const Field &f : fields_) {
        // Characters with their points, right aligned.
        std::vector<std::pair<unsigned, bool>> chars;
        for (QChar ch : f.text) {
            if ((ch == '.' || ch == ',') && !chars.empty() && !chars.back().second)
                chars.back().second = true;
            else
                chars.push_back({segments_of(ch), ch == '.'});
        }
        while (int(chars.size()) > f.count)
            chars.erase(chars.begin());
        chars.insert(chars.begin(), std::size_t(f.count) - chars.size(), {0, false});
        const QRectF r = box(f.where);
        const double w = r.width() / f.count;
        for (int i = 0; i < f.count; i++) {
            const QRectF cell(r.left() + i * w + w * 0.08, r.top(), w * 0.84, r.height());
            if (!lcd && chars[std::size_t(i)].first) { // the glow
                p.save();
                QColor halo = on;
                halo.setAlpha(28);
                p.setPen(Qt::NoPen);
                p.setBrush(halo);
                p.drawRoundedRect(cell.adjusted(-1, -1, 1, 1), 3, 3);
                p.restore();
            }
            draw_digit(p, cell, chars[std::size_t(i)].first, chars[std::size_t(i)].second, on, off);
            if (f.count - 1 - i == f.cursor)
                p.fillRect(QRectF(cell.left(), cell.bottom() + r.height() * 0.06, cell.width() * 0.78, std::max(1.5, r.height() * 0.07)), on);
        }
    }
    for (const Mark &m : marks_) {
        const QRectF r = box(m.where);
        const QColor colour = m.on ? on : off;
        if (m.text.startsWith('~')) {
            draw_wave(p, r, m.text, colour);
            continue;
        }
        QFont f = printed(std::max(6, int(r.height() * 0.85)));
        p.setFont(f);
        p.setPen(colour);
        p.drawText(r, Qt::AlignCenter, m.text);
    }
}

// ---------------------------------------------------------------- jacks

Jack::Jack(Kind kind, QColor colour, QString caption, QWidget *parent)
    : QWidget(parent), kind_(kind), colour_(colour), caption_(std::move(caption)) {}

QSize Jack::sizeHint() const { return {std::max(34, QFontMetrics(printed(9)).horizontalAdvance(caption_) + 6), 46}; }

void Jack::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    const QPointF at(width() / 2.0, 15);
    if (kind_ == Post) {
        QRadialGradient g(at - QPointF(3, 3), 14);
        g.setColorAt(0, colour_.lighter(160));
        g.setColorAt(1, colour_.darker(140));
        p.setPen(QPen(c.knob_edge, 1));
        p.setBrush(g);
        p.drawEllipse(at, 11, 11);
        p.setBrush(QColor("#c9a640")); // the brass in the middle
        p.drawEllipse(at, 3.5, 3.5);
        p.setBrush(c.knob_edge);
        p.drawEllipse(at, 1.5, 1.5);
    } else {
        QRadialGradient g(at - QPointF(3, 3), 14);
        g.setColorAt(0, QColor("#e9e9e6"));
        g.setColorAt(1, QColor("#8a8b87"));
        p.setPen(QPen(c.knob_edge, 1));
        p.setBrush(g);
        p.drawEllipse(at, 11, 11);
        p.setBrush(c.knob_edge);
        p.drawEllipse(at, 6, 6);
        p.setBrush(QColor("#d9d9d4"));
        p.drawEllipse(at, 1.6, 1.6);
        p.setPen(QPen(QColor("#8a8b87"), 2));
        p.drawLine(at + QPointF(-13, 0), at + QPointF(-10.5, 0)); // the bayonet pins
        p.drawLine(at + QPointF(10.5, 0), at + QPointF(13, 0));
    }
    p.setFont(printed(9));
    p.setPen(c.print);
    p.drawText(QRectF(0, 30, width(), 14), Qt::AlignHCenter | Qt::AlignTop, caption_);
}

} // namespace panel
