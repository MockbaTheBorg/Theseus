// SPDX-License-Identifier: AGPL-3.0-or-later
#include "edit_view.h"

#include <QDragEnterEvent>
#include <QMimeData>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>

#include "theme.h"

using namespace theseus;

namespace {

constexpr double kMinScale = 0.01, kMaxScale = 2;

} // namespace

EditView::EditView(Document &doc, QWidget *parent) : QWidget(parent), doc_(doc) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    setMinimumSize(300, 200);
    connect(&doc_, &Document::selection_changed, this, qOverload<>(&QWidget::update));
}

void EditView::duplicate() {
    if (doc_.selection().empty())
        return;
    doc_.copy_selected();
    paste();
}

void EditView::copy_drag(QPointF grab) {
    doc_.copy_selected();
    hang_clipboard(grab);
    copying_ = true;
}

void EditView::end_copy_drag(bool hanging, bool moved) {
    copying_ = false;
    if (!hanging)
        return;
    if (moved)
        drop(); // if it does not fit, it keeps hanging until a click
    else
        cancel(); // not a copy on top of the original
}

// ---------------------------------------------------------------- view

QPointF EditView::to_sheet(QPointF p) const { return (p - offset_) / scale_; }

void EditView::fit_selection() {
    if (doc_.selection().empty()) {
        Q_EMIT refused("Select something first");
        return;
    }
    fit_box(selection_box());
}

void EditView::fit() {
    fit_box(content());
}

void EditView::fit_box(const Box &b) {
    fitted_ = true;
    if (b.left == b.right && b.top == b.bottom) {
        scale_ = 0.1;
        offset_ = QRectF(rect()).center();
        update();
        return;
    }
    const double margin = 5 * kGrid, w = b.right - b.left + 2 * margin, h = b.bottom - b.top + 2 * margin;
    scale_ = std::clamp(std::min(width() / w, height() / h), kMinScale, 0.3);
    offset_ = QRectF(rect()).center() - QPointF(b.left + b.right, b.top + b.bottom) / 2 * scale_;
    update();
}

void EditView::zoom(double factor, QPointF about) {
    const double next = std::clamp(scale_ * factor, kMinScale, kMaxScale);
    offset_ = about - (about - offset_) * (next / scale_);
    scale_ = next;
    update();
}

void EditView::resizeEvent(QResizeEvent *e) {
    if (!fitted_)
        fit();
    else if (e->oldSize().isValid()) // keep the middle in the middle
        offset_ += QPointF(width() - e->oldSize().width(), height() - e->oldSize().height()) / 2;
}

void EditView::wheelEvent(QWheelEvent *e) {
    const QPoint pixels = e->pixelDelta(), angle = e->angleDelta();
    if (!pixels.isNull() && !(e->modifiers() & Qt::ControlModifier) && e->source() != Qt::MouseEventNotSynthesized) {
        offset_ += pixels; // two fingers on a touchpad
        update();
    } else if (e->modifiers() & Qt::ShiftModifier) {
        offset_ += QPointF(angle.y() + angle.x(), 0) / 2;
        update();
    } else if (angle.y() && running_ && turn_knob(to_sheet(e->position()), angle.y() / 120.0)) {
    } else if (angle.y()) {
        zoom(std::pow(1.0015, angle.y()), e->position());
    }
    show_hover();
}

// Potentiometers and the like: the wheel changes the parameter that module.json names.
bool EditView::turn_knob(QPointF at, double steps) {
    const Part *hit = part_at(at);
    if (!hit)
        return false;
    const Part &x = *hit;
    const ModuleInfo *m = doc_.store.module(x.module);
    if (m && m->behavior.value("turns", false)) { // an encoder has no position, only clicks
        clicks_ += steps;
        if (const int whole = static_cast<int>(clicks_)) {
            clicks_ -= whole;
            Q_EMIT knob(QString::fromStdString(x.ref), "turn", QString::number(whole));
        }
        return true;
    }
    if (const auto s = selector_of(x, doc_.store)) {
        clicks_ += steps;
        if (const int whole = static_cast<int>(clicks_)) {
            clicks_ -= whole;
            const int to = std::clamp(s->position + whole, 1, static_cast<int>(s->contacts.size()));
            Q_EMIT knob(QString::fromStdString(x.ref), QString::fromStdString(s->param), QString::number(to));
            update();
        }
        return true;
    }
    if (!m || !m->behavior.contains("wheel"))
        return false;
    const auto &w = m->behavior.at("wheel");
    const std::string name = w.at("param");
    const auto it = x.params.find(name);
    const ParamInfo *info = m->find_param(name);
    double v = 0;
    if (!info || !parse_number(it == x.params.end() ? info->value : it->second, v))
        return true;
    v = w.contains("factor") ? v * std::pow(w["factor"].get<double>(), steps) : v + w.value("step", 1.0) * steps;
    v = std::clamp(v, w.at("min").get<double>(), w.at("max").get<double>());
    Q_EMIT knob(QString::fromStdString(x.ref), QString::fromStdString(name), QLocale::c().toString(v, 'g', 4).remove(','));
    update();
    return true;
}

void EditView::leaveEvent(QEvent *) {
    inside_ = false;
    update();
    Q_EMIT hover({});
}

// ---------------------------------------------------------------- drag and drop from the drawers

void EditView::dragEnterEvent(QDragEnterEvent *e) {
    if (running_ || !e->mimeData()->hasFormat("application/x-theseus-module"))
        return;
    place_module(e->mimeData()->data("application/x-theseus-module").toStdString());
    e->acceptProposedAction();
}

void EditView::dragMoveEvent(QDragMoveEvent *e) {
    mouse_ = e->position();
    inside_ = true;
    update();
    e->acceptProposedAction();
}

void EditView::dragLeaveEvent(QDragLeaveEvent *) { stop_tools(); }

void EditView::dropEvent(QDropEvent *e) {
    mouse_ = e->position();
    drop();
    e->acceptProposedAction();
    setFocus();
}

// ---------------------------------------------------------------- simulation

void EditView::press_part(const Part &x, int pin) {
    const ModuleInfo *m = doc_.store.module(x.module);
    if (m && is_jumper(*m)) {
        Q_EMIT knob(QString::fromStdString(x.ref), "shunts",
                    QString::fromStdString(next_shunts(*m, param_of(x, doc_.store, "shunts"), pin)));
    } else if (x.module == "switch") {
        const auto closed = x.params.find("closed");
        Q_EMIT knob(QString::fromStdString(x.ref), "closed",
                    closed != x.params.end() && closed->second == "true" ? "false" : "true");
    } else if (const auto s = selector_of(x, doc_.store)) { // the next contact, and the first after the last
        const int to = s->position % static_cast<int>(s->contacts.size()) + 1;
        Q_EMIT knob(QString::fromStdString(x.ref), QString::fromStdString(s->param), QString::number(to));
    } else if (x.module == "button" || (m && m->behavior.value("press", false))) {
        pressed_ = x.ref;
        Q_EMIT button(QString::fromStdString(x.ref), true);
    }
    update();
}

void EditView::release_part() {
    if (pressed_.empty())
        return;
    Q_EMIT button(QString::fromStdString(pressed_), false);
    pressed_.clear();
    update();
}

std::optional<QColor> EditView::level_colour(const std::string &net) const {
    const Theme &t = Theme::current();
    const auto sheet = inner_.find(doc_.path());
    const auto known = sheet == inner_.end() ? decltype(sheet->second.find(net)){} : sheet->second.find(net);
    const auto it = levels_.find(sheet == inner_.end() || known == sheet->second.end() ? net : known->second);
    if (it == levels_.end())
        return {};
    switch (it->second) {
    case Level::Low:
    case Level::SettlingLow:
        return t["level_low"];
    case Level::High:
    case Level::SettlingHigh:
        return t["level_high"];
    case Level::Z:
        return t["level_floating"];
    default:
        return t["level_unknown"];
    }
}

void EditView::set_running(bool on) {
    if (on)
        stop_tools();
    running_ = on;
    pressed_.clear();
    levels_.clear();
    readings_.clear();
    lights_.clear();
    displays_.clear();
    update();
}

void EditView::set_lights(std::map<std::string, int> l) {
    if (l == lights_)
        return;
    lights_ = std::move(l);
    update();
}

void EditView::set_displays(std::map<std::string, std::string> d) {
    if (d == displays_)
        return;
    displays_ = std::move(d);
    update();
}

void EditView::set_readings(std::map<std::string, QString> r) {
    if (r == readings_)
        return;
    readings_ = std::move(r);
    update();
}

void EditView::set_levels(std::map<std::string, Level> l) {
    levels_ = std::move(l);
    update();
}

void EditView::draw_band(QPainter &p) const {
    if (!banding_)
        return;
    QColor c = Theme::current()["accent"];
    p.setPen(c);
    c.setAlpha(40);
    p.setBrush(c);
    p.drawRect(QRectF(press_, mouse_).normalized());
}
