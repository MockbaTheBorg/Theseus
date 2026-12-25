// SPDX-License-Identifier: AGPL-3.0-or-later
#include "control_panel.h"

#include <QCloseEvent>
#include <QCollator>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <numeric>

#include "circuit.h"
#include "render.h"

using namespace theseus;

namespace {
// What an element can look like. The first of each kind is the usual one.
using Choices = std::vector<std::pair<const char *, const char *>>; // name in the project file, text of the menu
const Choices kKnobs{{"", "Medium knob"}, {"small", "Small knob"}, {"large", "Large knob"}, {"trimmer", "Trimmer"}, {"slider", "Slider"}},
    kEncoders{{"", "Medium knob"}, {"small", "Small knob"}, {"large", "Large knob"}},
    kSwitches{{"", "Toggle"}, {"slide", "Slide"}, {"rocker", "Rocker"}, {"latch", "Push button that stays in"}},
    kButtons{{"", "Round"}, {"large", "Large round"}, {"square", "Square"}, {"small", "Small"}},
    kColours{{"", "Usual"}, {"#c8372a", "Red"}, {"#2f8f46", "Green"}, {"#2f62b5", "Blue"}, {"#e0b32a", "Yellow"},
             {"#d9731f", "Orange"}, {"#2b2c2e", "Black"}, {"#8a8c8c", "Grey"}, {"#ecebe5", "White"}};

constexpr int kSnap = 5, kGap = 14, kLeft = 14, kTop = 26, kWide = 660, kCorner = 14;
}

// A display, a light or a meter: what it shows comes from the simulation.
class PanelShow : public QWidget {
  public:
    PanelShow(const Part &part, const ModuleInfo &m, QSize size) : part_(part), module_(m) {
        setFixedSize(size);
    }
    void set_part(const Part &p) { part_ = p, update(); }
    void set_bytes(const std::string &b) {
        if (b != bytes_)
            bytes_ = b, update();
    }
    void set_brightness(int b) {
        if (b != brightness_)
            brightness_ = b, update();
    }
    void set_reading(const QString &r) {
        if (r != reading_)
            reading_ = r, update();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const panel::Colours &c = panel::colours();
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (module_.behavior.contains("display")) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.face_dark);
            p.drawRoundedRect(r, 4, 4);
            const Json &a = module_.behavior.at("display").at("area");
            const QRectF area(QPointF(a[0], a[1]), QPointF(a[2], a[3])), inside = r.adjusted(4, 4, -4, -4);
            p.translate(inside.topLeft());
            p.scale(inside.width() / area.width(), inside.height() / area.height());
            p.translate(-area.topLeft());
            render::screen(p, area, part_, module_, bytes_);
        } else if (part_.module == "led") {
            const auto it = part_.params.find("colour");
            const QString colour = it == part_.params.end() ? "red" : QString::fromStdString(it->second);
            const QPointF middle = r.center();
            p.setPen(QPen(c.knob_edge, 1.5));
            p.setBrush(QColor(colour).darker(260));
            p.drawEllipse(middle, 9, 9);
            if (brightness_ > 0) {
                p.setPen(Qt::NoPen);
                QColor lit = QColor(colour).lighter(125);
                lit.setAlpha(brightness_);
                p.setBrush(lit);
                p.drawEllipse(middle, 8, 8);
                p.translate(middle);
                p.scale(r.width() / 660, r.height() / 660);
                render::light(p, {0, 0}, colour, brightness_ / 2);
            }
        } else {
            p.setPen(QPen(c.knob_edge, 1));
            p.setBrush(c.screen);
            p.drawRoundedRect(r, 3, 3);
            QFont f("Monospace");
            f.setPixelSize(18);
            f.setBold(true);
            p.setFont(f);
            p.setPen(c.green);
            p.drawText(r, Qt::AlignCenter, reading_.isEmpty() ? "----" : reading_);
        }
    }

  private:
    Part part_;
    const ModuleInfo &module_;
    std::string bytes_;
    int brightness_ = 0;
    QString reading_;
};

ControlPanel::ControlPanel(Document &doc)
    : Face("THESEUS   CONTROL PANEL"), doc_(doc), board_(new panel::Section({})), cover_(new QWidget(board_)),
      edit_(new panel::Key("EDIT", panel::colours().amber)), arrange_(new panel::Key("ARRANGE")),
      hint_(new panel::Print({}, false)) {
    edit_->setCheckable(true);
    edit_->setToolTip("Move, rename and hide what is on the panel");
    arrange_->setToolTip("Puts everything in rows again");
    arrange_->hide();
    cover_->hide();
    cover_->installEventFilter(this);
    board_->installEventFilter(this);
    cover_->setMouseTracking(true);
    auto *foot = new QHBoxLayout;
    foot->addWidget(hint_, 1);
    foot->addWidget(arrange_);
    foot->addWidget(edit_);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(14, 26, 14, 10);
    box->setSpacing(8);
    box->addWidget(board_, 1);
    box->addLayout(foot);
    connect(edit_, &panel::Key::toggled, this, [this](bool on) {
        chosen_ = -1;
        arrange_->setVisible(on);
        cover_->setVisible(on);
        cover_->raise();
        hint_->set_text(on ? "Drag to move, right click for more" : "");
    });
    connect(arrange_, &panel::Key::clicked, this, &ControlPanel::arrange);
    const auto check = [this] {
        if (signature() != signature_)
            rebuild();
        else
            refresh();
    };
    connect(&doc_, &Document::changed, this, check);
    connect(&doc_, &Document::view_changed, this, check);
    connect(&doc_, &Document::state_changed, this, &ControlPanel::refresh);
    rebuild();
}

ControlPanel::Kind ControlPanel::kind_of(const ModuleInfo &m) {
    if (m.behavior.contains("display"))
        return Display;
    if (m.behavior.value("instrument", "") == "meter" || m.name == "logic-probe")
        return Meter;
    if (m.behavior.value("turns", false))
        return Encoder;
    if (m.behavior.contains("selector"))
        return m.behavior.at("selector").at("contacts").size() == 2 ? Switch : Selector;
    return m.name == "led"             ? Light
           : m.name == "potentiometer" ? Knob
           : m.name == "switch"        ? Switch
           : m.name == "button"        ? Button
                                       : None;
}

std::vector<std::pair<std::string, const Part *>> ControlPanel::parts(const Document &doc) {
    std::vector<std::pair<std::string, const Part *>> out;
    std::set<std::string> seen;
    for (const Instance &x : doc.everything())
        if (const ModuleInfo *m = doc.store.module(x.part->module); m && kind_of(*m) != None && seen.insert(x.ref).second)
            out.push_back({x.ref, x.part});
    QCollator order(QLocale::c()); // SW2 before SW10
    order.setNumericMode(true);
    std::sort(out.begin(), out.end(), [&](const auto &a, const auto &b) {
        const Kind ka = kind_of(*doc.store.module(a.second->module)), kb = kind_of(*doc.store.module(b.second->module));
        return ka != kb ? ka < kb : order.compare(QString::fromStdString(a.first), QString::fromStdString(b.first)) < 0;
    });
    return out;
}

bool ControlPanel::useful(const Document &doc) {
    const auto all = parts(doc);
    return std::any_of(all.begin(), all.end(), [&](const auto &p) {
        const Kind k = kind_of(*doc.store.module(p.second->module));
        return k != Light && k != Meter;
    });
}

QString ControlPanel::signature() const {
    QString s = QString::fromStdString(doc_.project().name);
    for (const auto &[ref, part] : parts(doc_)) {
        s += '\n' + QString::fromStdString(ref + ' ' + part->module);
        if (const auto it = part->params.find("size"); it != part->params.end())
            s += ' ' + QString::fromStdString(it->second);
        if (const auto chosen = selector_of(*part, doc_.store))
            s += QString(" %1").arg(chosen->contacts.size());
    }
    for (const PanelItem &i : doc_.project().panel)
        s += '\n' + QString::fromStdString(i.ref + ' ' + i.name + ' ' + i.look + ' ' + i.colour) + (i.hidden ? " hidden " : " ") + QString::number(i.scale) +
             (i.placed ? QString(" %1 %2").arg(i.at.x).arg(i.at.y) : "");
    return s;
}

PanelItem ControlPanel::item(const std::string &ref) const {
    for (const PanelItem &i : doc_.project().panel)
        if (i.ref == ref)
            return i;
    PanelItem i;
    i.ref = ref;
    return i;
}

void ControlPanel::rebuild() {
    signature_ = signature();
    dragging_ = false;
    for (const Element &e : elements_) {
        e.box->hide();
        e.box->deleteLater();
    }
    elements_.clear();
    chosen_ = -1;
    set_name("THESEUS   " + QString::fromStdString(doc_.project().name).toUpper());

    for (const auto &[ref, part] : parts(doc_)) {
        const PanelItem i = item(ref);
        if (i.hidden)
            continue;
        const ModuleInfo &m = *doc_.store.module(part->module);
        const QString name = QString::fromStdString(i.name.empty() ? ref : i.name), full = QString::fromStdString(ref);
        const QColor colour(QString::fromStdString(i.colour)); // not valid: the usual one
        Element e{ref, kind_of(m), new QWidget(board_), nullptr, {}};
        switch (e.kind) {
        case Display: {
            const Json &a = m.behavior.at("display").at("area");
            const double w = a[2].get<double>() - a[0].get<double>(), h = a[3].get<double>() - a[1].get<double>();
            const double size = m.behavior.at("display").at("type") == "dots" ? 0.115 : 0.08; // pixels for a hundredth of a mm
            e.natural = QSizeF(w, h) * size;
            e.control = new PanelShow(*part, m, (e.natural * i.scale).toSize() + QSize(10, 10));
            break;
        }
        case Meter:
            e.control = new PanelShow(*part, m, {120, 36});
            break;
        case Light:
            e.control = new PanelShow(*part, m, {34, 34});
            break;
        case Knob:
        case Selector:
        case Encoder: {
            const bool trimmer = i.look == "trimmer";
            auto *k = new panel::Knob(name, trimmer ? 28 : i.look == "small" ? 32 : i.look == "large" ? 78 : 50);
            k->set_colour(colour);
            if (e.kind == Encoder) {
                k->set_endless();
                k->set_push(m.behavior.value("press", false));
                connect(k, &panel::Knob::value_changed, this, [this, full, last = 0.0](double v) mutable {
                    Q_EMIT knob(full, "turn", QString::number(int(v - std::exchange(last, v))));
                });
                connect(k, &panel::Knob::pressed, this, [this, full] { Q_EMIT button(full, true); });
                connect(k, &panel::Knob::released, this, [this, full] { Q_EMIT button(full, false); });
            } else if (const auto chosen = selector_of(*part, doc_.store)) {
                std::vector<double> steps(chosen->contacts.size());
                std::iota(steps.begin(), steps.end(), 1);
                k->set_steps(steps);
                k->set_text([](double v) { return "position " + QString::number(v); });
                connect(k, &panel::Knob::value_changed, this, [this, full, param = QString::fromStdString(chosen->param)](double v) {
                    Q_EMIT knob(full, param, QString::number(v));
                });
            } else {
                k->set_look(trimmer ? panel::Knob::Trimmer : i.look == "slider" ? panel::Knob::Slider : panel::Knob::Round);
                const auto &w = m.behavior.at("wheel");
                k->set_range(w.at("min"), w.at("max"), w.value("step", 1.0), w.value("step", 1.0) / 10);
                k->set_text([](double v) { return QString::number(v, 'f', 1) + " %"; });
                connect(k, &panel::Knob::value_changed, this, [this, full, param = QString::fromStdString(w.at("param"))](double v) {
                    Q_EMIT knob(full, param, QLocale::c().toString(v, 'g', 4).remove(','));
                });
            }
            e.control = k;
            break;
        }
        case Switch: {
            QAbstractButton *t;
            if (i.look == "latch") {
                t = new panel::Push(panel::Push::Square, colour);
                t->setCheckable(true);
            } else {
                t = new panel::Toggle(i.look == "slide" ? panel::Toggle::Slide : i.look == "rocker" ? panel::Toggle::Rocker : panel::Toggle::Lever, colour);
            }
            if (const auto chosen = selector_of(*part, doc_.store))
                connect(t, &QAbstractButton::toggled, this, [this, full, param = QString::fromStdString(chosen->param)](bool on) {
                    Q_EMIT knob(full, param, on ? "2" : "1");
                });
            else
                connect(t, &QAbstractButton::toggled, this, [this, full](bool on) { Q_EMIT knob(full, "closed", on ? "true" : "false"); });
            e.control = t;
            break;
        }
        default: {
            auto *b = new panel::Push(i.look == "large" ? panel::Push::Large : i.look == "square" ? panel::Push::Square : i.look == "small" ? panel::Push::Small : panel::Push::Round, colour);
            connect(b, &QAbstractButton::pressed, this, [this, full] { Q_EMIT button(full, true); });
            connect(b, &QAbstractButton::released, this, [this, full] { Q_EMIT button(full, false); });
            e.control = b;
        }
        }
        const bool named = e.kind == Knob || e.kind == Selector || e.kind == Encoder; // it shows its name itself
        if (!named)
            e.control->setToolTip(full);
        auto *column = new QVBoxLayout(e.box);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(2);
        column->addWidget(e.control, 0, Qt::AlignHCenter);
        if (!named)
            column->addWidget(new panel::Print(name), 0, Qt::AlignHCenter);
        e.box->resize(column->sizeHint());
        elements_.push_back(e);
    }

    // What has no place yet stands in rows below the rest: displays, meters, lights, and what is operated.
    int y = kTop;
    for (const Element &e : elements_)
        if (const PanelItem i = item(e.ref); i.placed) {
            e.box->move(i.at.x, i.at.y);
            y = std::max(y, e.box->geometry().bottom() + kGap);
        }
    int x = kLeft, below = y;
    Kind last = None;
    for (const Element &e : elements_) {
        if (item(e.ref).placed)
            continue;
        if (x > kLeft && (std::min(e.kind, Knob) != last || x + e.box->width() > kWide)) {
            x = kLeft;
            y = below;
        }
        last = std::min(e.kind, Knob);
        e.box->move(x, y);
        x += (e.box->width() + kGap + kSnap - 1) / kSnap * kSnap;
        below = std::max(below, (y + e.box->height() + kGap + kSnap - 1) / kSnap * kSnap);
    }
    for (const Element &e : elements_)
        e.box->show();
    if (elements_.empty())
        hint_->set_text("The project has no switch, potentiometer or display");
    else if (!editing())
        hint_->set_text({});
    cover_->raise();
    refresh();
    fit();
}

void ControlPanel::fit() {
    QRect all(0, 0, 300, 60);
    for (const Element &e : elements_)
        all |= e.box->geometry();
    board_->setMinimumSize(all.right() + kGap, all.bottom() + kGap);
    layout()->activate(); // the window grows now if it must
}

void ControlPanel::refresh() {
    for (const Element &e : elements_) {
        const Part *p = doc_.find(e.ref);
        if (!p)
            continue;
        const QSignalBlocker quiet(e.control);
        const auto value = [&](const char *name, const char *otherwise) {
            const auto it = p->params.find(name);
            return it == p->params.end() ? std::string(otherwise) : it->second;
        };
        if (const auto chosen = selector_of(*p, doc_.store); chosen && e.kind == Switch) {
            static_cast<QAbstractButton *>(e.control)->setChecked(chosen->position == 2);
        } else if (chosen) {
            static_cast<panel::Knob *>(e.control)->set_value(chosen->position);
        } else if (e.kind == Switch) {
            static_cast<QAbstractButton *>(e.control)->setChecked(value("closed", "false") == "true");
        } else if (e.kind == Knob) {
            if (double v = 0; parse_number(value("position", "50"), v))
                static_cast<panel::Knob *>(e.control)->set_value(v);
        } else if (e.kind < Knob) {
            static_cast<PanelShow *>(e.control)->set_part(*p);
        }
    }
}

void ControlPanel::set_running(bool on) {
    if (!on)
        show_news({}, {}, {});
}

void ControlPanel::show_news(const std::map<std::string, int> &lights, const std::map<std::string, std::string> &displays,
                             const std::map<std::string, QString> &readings) {
    for (const Element &e : elements_) {
        if (e.kind >= Knob)
            continue;
        auto *s = static_cast<PanelShow *>(e.control);
        if (e.kind == Light) {
            const auto it = lights.find(e.ref);
            s->set_brightness(it == lights.end() ? 0 : it->second);
        } else if (e.kind == Display) {
            const auto it = displays.find(e.ref);
            s->set_bytes(it == displays.end() ? std::string() : it->second);
        } else if (e.kind == Meter) {
            const auto it = readings.find(e.ref);
            s->set_reading(it == readings.end() ? QString() : it->second);
        }
    }
}

std::vector<std::string> ControlPanel::elements() const {
    std::vector<std::string> out;
    for (const Element &e : elements_)
        out.push_back(e.ref);
    return out;
}

QWidget *ControlPanel::control(const std::string &ref) const {
    for (const Element &e : elements_)
        if (e.ref == ref)
            return e.control;
    return nullptr;
}

QRect ControlPanel::place(const std::string &ref) const {
    for (const Element &e : elements_)
        if (e.ref == ref)
            return e.box->geometry();
    return {};
}

// ---------------------------------------------------------------- editing

void ControlPanel::store(const PanelItem &changed) {
    std::vector<PanelItem> all = doc_.project().panel;
    const auto put = [&](const PanelItem &i) {
        const auto it = std::find_if(all.begin(), all.end(), [&](const PanelItem &o) { return o.ref == i.ref; });
        it == all.end() ? all.push_back(i) : void(*it = i);
    };
    for (const Element &e : elements_) {
        PanelItem i = e.ref == changed.ref ? changed : item(e.ref);
        i.at = {e.box->x(), e.box->y()};
        i.placed = true;
        put(i);
    }
    if (std::none_of(elements_.begin(), elements_.end(), [&](const Element &e) { return e.ref == changed.ref; }))
        put(changed);
    doc_.set_panel(std::move(all));
    rebuild();
}

void ControlPanel::rename(const std::string &ref, const QString &name) {
    PanelItem i = item(ref);
    i.name = name.trimmed().toStdString();
    if (i.name == ref)
        i.name.clear();
    store(i);
}

void ControlPanel::set_look(const std::string &ref, const QString &look) {
    PanelItem i = item(ref);
    i.look = look.toStdString();
    store(i);
}

void ControlPanel::set_colour(const std::string &ref, const QString &colour) {
    PanelItem i = item(ref);
    i.colour = colour.toStdString();
    store(i);
}

void ControlPanel::hide_element(const std::string &ref, bool hidden) {
    PanelItem i = item(ref);
    i.hidden = hidden;
    if (!hidden) // where it was may be taken by now
        i.placed = false;
    store(i);
}

void ControlPanel::arrange() {
    std::vector<PanelItem> all = doc_.project().panel;
    for (PanelItem &i : all)
        i.placed = false;
    doc_.set_panel(std::move(all));
    rebuild();
}

int ControlPanel::at(QPoint p) const {
    for (int i = static_cast<int>(elements_.size()) - 1; i >= 0; i--)
        if (elements_[static_cast<std::size_t>(i)].box->geometry().contains(p))
            return i;
    return -1;
}

void ControlPanel::ask_name(const std::string &ref) {
    const PanelItem i = item(ref);
    bool ok;
    const QString name = QInputDialog::getText(this, QString::fromStdString(ref), "Name on the panel:", QLineEdit::Normal,
                                               QString::fromStdString(i.name.empty() ? ref : i.name), &ok);
    if (ok)
        rename(ref, name);
}

void ControlPanel::menu(int element, QPoint global) {
    QMenu menu(this);
    if (element >= 0) {
        const std::string ref = elements_[static_cast<std::size_t>(element)].ref;
        menu.addAction("Name...", this, [this, ref] { ask_name(ref); });
        const Kind kind = elements_[static_cast<std::size_t>(element)].kind;
        const PanelItem now = item(ref);
        const auto choose = [&](const QString &title, const Choices &all, const std::string &current, auto set) {
            QMenu *sub = menu.addMenu(title);
            for (const auto &[value, text] : all) {
                QAction *a = sub->addAction(text, this, [this, ref, value = value, set] { (this->*set)(ref, value); });
                a->setCheckable(true);
                a->setChecked(current == value);
            }
        };
        if (kind >= Knob)
            choose("Look", kind == Knob ? kKnobs : kind == Encoder || kind == Selector ? kEncoders : kind == Switch ? kSwitches : kButtons, now.look,
                   &ControlPanel::set_look);
        if (kind >= Knob && !(kind == Switch && now.look.empty())) // a lever is of metal
            choose("Colour", kColours, now.colour, &ControlPanel::set_colour);
        if (now.scale != 1)
            menu.addAction("Usual size", this, [this, ref] {
                PanelItem i = item(ref);
                i.scale = 1;
                store(i);
            });
        menu.addAction("Hide", this, [this, ref] { hide_element(ref); });
        menu.addSeparator();
    }
    QMenu *hidden = menu.addMenu("Show");
    for (const auto &[ref, part] : parts(doc_))
        if (item(ref).hidden)
            hidden->addAction(QString::fromStdString(ref), this, [this, ref = ref] { hide_element(ref, false); });
    hidden->setEnabled(!hidden->isEmpty());
    menu.addAction("Arrange everything in rows", this, &ControlPanel::arrange);
    menu.exec(global);
}

bool ControlPanel::eventFilter(QObject *o, QEvent *e) {
    if (o == board_) {
        if (e->type() == QEvent::Resize)
            cover_->setGeometry(board_->rect());
        return false;
    }
    if (o != cover_)
        return Face::eventFilter(o, e);
    const auto element = [this](int i) -> Element & { return elements_[static_cast<std::size_t>(i)]; };
    const auto in_corner = [&](int i, QPoint p) {
        const QRect r = element(i).box->geometry();
        return element(i).kind == Display && p.x() > r.right() - kCorner && p.y() > r.bottom() - kCorner;
    };
    const auto snapped = [](int v) { return int(std::lround(double(v) / kSnap)) * kSnap; };
    switch (e->type()) {
    case QEvent::Paint: {
        QPainter p(cover_);
        const panel::Colours &c = panel::colours();
        for (int i = 0; i < static_cast<int>(elements_.size()); i++) {
            const QRect r = element(i).box->geometry().adjusted(-3, -3, 2, 2);
            p.setPen(QPen(i == chosen_ ? c.red : c.print, i == chosen_ ? 2 : 1, i == chosen_ ? Qt::SolidLine : Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(r);
            if (element(i).kind == Display) {
                p.setPen(Qt::NoPen);
                p.setBrush(i == chosen_ ? c.red : c.print);
                const QPoint corner[] = {r.bottomRight(), r.bottomRight() - QPoint(kCorner, 0), r.bottomRight() - QPoint(0, kCorner)};
                p.drawPolygon(corner, 3);
            }
        }
        return true;
    }
    case QEvent::MouseButtonPress: {
        auto *m = static_cast<QMouseEvent *>(e);
        const QPoint p = m->position().toPoint();
        chosen_ = at(p);
        dragging_ = false;
        if (chosen_ >= 0) {
            element(chosen_).box->raise();
            cover_->raise();
            resizing_ = in_corner(chosen_, p);
            grab_ = p - element(chosen_).box->pos();
        }
        cover_->update();
        if (m->button() == Qt::RightButton)
            menu(chosen_, m->globalPosition().toPoint());
        return true;
    }
    case QEvent::MouseMove: {
        auto *m = static_cast<QMouseEvent *>(e);
        const QPoint p = m->position().toPoint();
        if (!(m->buttons() & Qt::LeftButton) || chosen_ < 0) {
            const int i = at(p);
            cover_->setCursor(i < 0 ? Qt::ArrowCursor : in_corner(i, p) ? Qt::SizeFDiagCursor : Qt::SizeAllCursor);
            return true;
        }
        Element &x = element(chosen_);
        if (!dragging_ && (p - grab_ - x.box->pos()).manhattanLength() < 4)
            return true;
        dragging_ = true;
        if (resizing_) {
            const double scale = std::clamp((p.x() - x.box->x() - 10) / x.natural.width(), 0.4, 4.0);
            x.control->setFixedSize((x.natural * scale).toSize() + QSize(10, 10));
            x.box->layout()->activate();
            x.box->resize(x.box->layout()->sizeHint());
        } else {
            const QPoint to = p - grab_;
            x.box->move(std::clamp(snapped(to.x()), 0, std::max(0, board_->width() - x.box->width())),
                        std::clamp(snapped(to.y()), kTop - 20, std::max(kTop - 20, board_->height() - x.box->height())));
        }
        cover_->update();
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (std::exchange(dragging_, false) && chosen_ >= 0) {
            const std::string ref = element(chosen_).ref;
            PanelItem i = item(ref);
            if (resizing_)
                i.scale = std::round((element(chosen_).control->width() - 10) / element(chosen_).natural.width() * 100) / 100;
            store(i);
        }
        return true;
    case QEvent::MouseButtonDblClick:
        if (const int i = at(static_cast<QMouseEvent *>(e)->position().toPoint()); i >= 0)
            ask_name(std::string(element(i).ref));
        return true;
    default:
        return false;
    }
}

void ControlPanel::closeEvent(QCloseEvent *e) {
    Q_EMIT closed();
    e->accept();
}
