// SPDX-License-Identifier: AGPL-3.0-or-later
#include "control_panel.h"

#include <QCloseEvent>
#include <QCollator>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QHBoxLayout>
#include <QApplication>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <fstream>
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

// A drive for removable disks, seen from the front: a slot with a disk in it or not, its light and its
// eject button. A click on the button takes the disk out; anywhere else, or with the right button, a menu.
class PanelDrive : public QWidget {
  public:
    explicit PanelDrive(std::function<void(bool button, QPoint global)> clicked) : clicked_(std::move(clicked)) {
        setFixedSize(220, 60);
        setCursor(Qt::PointingHandCursor);
    }
    void set_disk(const QString &name, bool in, bool protect) {
        if (name != name_ || in != in_ || protect != protect_)
            name_ = name, in_ = in, protect_ = protect, update();
        setToolTip(in ? name : "No disk");
    }
    void set_lit(bool lit) {
        if (lit != lit_)
            lit_ = lit, update();
    }

  protected:
    QRectF button() const { return {width() - 50.0, height() - 17.0, 34, 9}; }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        // The bezel, a little lighter at the top.
        QLinearGradient face(r.topLeft(), r.bottomLeft());
        face.setColorAt(0, QColor(0x4a, 0x4b, 0x4e));
        face.setColorAt(1, QColor(0x2c, 0x2d, 0x30));
        p.setPen(QPen(QColor(0x1a, 0x1a, 0x1c), 1.2));
        p.setBrush(face);
        p.drawRoundedRect(r, 3, 3);
        // The slot, with its flap closed or the back edge of a disk in it.
        const QRectF slot(r.left() + 22, r.top() + 12, r.width() - 44, 11);
        p.setPen(QPen(QColor(0x15, 0x15, 0x17), 1));
        p.setBrush(QColor(0x0e, 0x0e, 0x10));
        p.drawRoundedRect(slot.adjusted(-2, -2, 2, 2), 2, 2);
        if (in_) {
            const QRectF disk = slot.adjusted(1, 1.5, -1, -1);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x2f, 0x52, 0x9a));
            p.drawRect(disk);
            p.setBrush(QColor(0xec, 0xeb, 0xe5)); // the label, folded over the edge
            p.drawRect(QRectF(disk.left() + disk.width() * 0.22, disk.top(), disk.width() * 0.56, disk.height() * 0.55));
            if (protect_) { // the write protect window is open
                p.setBrush(QColor(0x0e, 0x0e, 0x10));
                p.drawRect(QRectF(disk.right() - 12, disk.top() + 1.5, 7, disk.height() - 3));
            }
        } else {
            QLinearGradient flap(slot.topLeft(), slot.bottomLeft());
            flap.setColorAt(0, QColor(0x22, 0x22, 0x25));
            flap.setColorAt(1, QColor(0x36, 0x37, 0x3a));
            p.setPen(Qt::NoPen);
            p.setBrush(flap);
            p.drawRect(slot.adjusted(1, 1, -1, -1));
        }
        // The light, bottom left.
        const QRectF light(r.left() + 16, r.bottom() - 15, 12, 5);
        p.setPen(QPen(QColor(0x15, 0x15, 0x17), 1));
        p.setBrush(lit_ ? QColor(0x5c, 0xf0, 0x6a) : QColor(0x1f, 0x3a, 0x22));
        p.drawRoundedRect(light, 1.5, 1.5);
        if (lit_) {
            QRadialGradient glow(light.center(), 12);
            glow.setColorAt(0, QColor(0x5c, 0xf0, 0x6a, 110));
            glow.setColorAt(1, QColor(0x5c, 0xf0, 0x6a, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(glow);
            p.drawEllipse(light.center(), 12, 12);
        }
        // The eject button, bottom right.
        const QRectF b = button().translated(0, pressed_ ? 0.8 : 0);
        p.setPen(QPen(QColor(0x18, 0x18, 0x1a), 1));
        p.setBrush(pressed_ ? QColor(0x3a, 0x3b, 0x3e) : QColor(0x5a, 0x5b, 0x5f));
        p.drawRoundedRect(b, 2.5, 2.5);
        // What is in it.
        QFont f = font();
        f.setPixelSize(9);
        p.setFont(f);
        p.setPen(QColor(0x9a, 0x9b, 0x9e));
        const QRectF text(light.right() + 10, r.bottom() - 19, b.left() - light.right() - 20, 13);
        p.drawText(text, Qt::AlignCenter, p.fontMetrics().elidedText(in_ ? name_ : QString(), Qt::ElideMiddle, int(text.width())));
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && button().adjusted(-3, -3, 3, 3).contains(e->position()))
            pressed_ = true, update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        const bool on_button = pressed_;
        pressed_ = false;
        update();
        if (e->button() == Qt::LeftButton || e->button() == Qt::RightButton)
            clicked_(on_button && e->button() == Qt::LeftButton, e->globalPosition().toPoint());
    }

  private:
    std::function<void(bool, QPoint)> clicked_;
    QString name_;
    bool in_ = false, protect_ = false, lit_ = false, pressed_ = false;
};

ControlPanel::ControlPanel(Document &doc)
    : Face("THESEUS   CONTROL PANEL"), doc_(doc), board_(new panel::Section({})), cover_(new QWidget(board_)),
      edit_(new panel::Key("EDIT", panel::colours().amber)), arrange_(new panel::Key("ARRANGE")),
      presets_(new panel::Key("PRESETS")),
      hint_(new panel::Print({}, false)) {
    edit_->setCheckable(true);
    edit_->setToolTip("Move, rename and hide what is on the panel");
    arrange_->setToolTip("Puts everything in rows again");
    arrange_->hide();
    cover_->hide();
    cover_->installEventFilter(this);
    board_->installEventFilter(this);
    qApp->installEventFilter(this); // keys that work push buttons, whichever control has the focus
    cover_->setMouseTracking(true);
    auto *foot = new QHBoxLayout;
    presets_->setToolTip("Keeps the positions of the switches and knobs, and brings them back");
    connect(presets_, &panel::Key::clicked, this, &ControlPanel::preset_menu);
    foot->addWidget(presets_);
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
        print_foot();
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
    if (m.behavior.contains("media"))
        return Media;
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
        case Media:
            e.control = new PanelDrive([this, ref](bool button, QPoint global) {
                const Part *p = doc_.find(ref);
                const auto it = p ? p->params.find("inserted") : decltype(p->params.find("")){};
                if (button && p && (it == p->params.end() || it->second == "true"))
                    Q_EMIT media(QString::fromStdString(ref), {});
                else
                    media_menu(ref, global);
            });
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
    presets_->setVisible(!positions().empty());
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
        } else if (e.kind == Media) {
            const std::string image = value("image", "");
            const std::filesystem::path file = doc_.project().folder() / image;
            const bool in = !image.empty() && value("inserted", "true") == "true" && std::filesystem::exists(file);
            static_cast<PanelDrive *>(e.control)
                ->set_disk(QString::fromStdString(file.filename().string()), in, value("protect", "false") == "true");
        } else if (e.kind < Knob) {
            static_cast<PanelShow *>(e.control)->set_part(*p);
        }
    }
    print_foot();
}

void ControlPanel::print_foot() {
    hint_->set_text(elements_.empty() ? "The project has no switch, potentiometer or display"
                    : editing()       ? "Drag to move, right click for more"
                                      : preset());
}

void ControlPanel::set_running(bool on) {
    running_ = on;
    turns_.clear();
    if (!on)
        show_news({}, {}, {});
    print_foot();
}

void ControlPanel::show_news(const std::map<std::string, int> &lights, const std::map<std::string, std::string> &displays,
                             const std::map<std::string, QString> &readings) {
    for (const Element &e : elements_) {
        if (e.kind == Media) {
            const auto it = lights.find(e.ref);
            static_cast<PanelDrive *>(e.control)->set_lit(it != lights.end() && it->second > 0);
        }
        if (e.kind >= Knob || e.kind == Media)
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

// ---------------------------------------------------------------- presets

std::map<std::string, std::string> ControlPanel::positions() const {
    std::map<std::string, std::string> out;
    for (const auto &[ref, part] : parts(doc_)) {
        const ModuleInfo &m = *doc_.store.module(part->module);
        const Kind kind = kind_of(m);
        if (kind == Encoder) {
            const auto it = turns_.find(ref);
            out[ref] = std::to_string(it == turns_.end() ? 0 : it->second);
        } else if (const auto chosen = selector_of(*part, doc_.store)) {
            out[ref] = std::to_string(chosen->position);
        } else if (kind == Switch) {
            out[ref] = param_of(*part, doc_.store, "closed") == "true" ? "true" : "false";
        } else if (kind == Knob) {
            out[ref] = param_of(*part, doc_.store, m.behavior.at("wheel").at("param").get<std::string>());
        }
    }
    return out;
}

bool ControlPanel::matches(const Preset &p) const {
    const auto now = positions();
    return !p.positions.empty() && std::all_of(p.positions.begin(), p.positions.end(), [&](const auto &x) {
        const auto it = now.find(x.first);
        if (it == now.end() || it->second == x.second)
            return true; // the part may be gone
        const Part *part = doc_.find(x.first);
        return !running_ && part && kind_of(*doc_.store.module(part->module)) == Encoder; // it stands nowhere
    });
}

QString ControlPanel::preset() const {
    const auto &all = doc_.project().presets;
    auto it = std::find_if(all.begin(), all.end(), [&](const Preset &p) { return p.name == preset_; });
    const bool same = it != all.end() && matches(*it);
    if (it == all.end())
        it = std::find_if(all.begin(), all.end(), [&](const Preset &p) { return matches(p); });
    if (it == all.end())
        return {};
    return QString::fromStdString(it->name) + (same || it->name != preset_ ? "" : " (changed)");
}

void ControlPanel::record(const QString &name) {
    Preset p{name.trimmed().toStdString(), positions()};
    if (p.name.empty() || p.positions.empty())
        return;
    if (!running_) // an encoder has a position only while the circuit runs
        std::erase_if(p.positions, [&](const auto &x) { return kind_of(*doc_.store.module(doc_.find(x.first)->module)) == Encoder; });
    preset_ = p.name;
    std::vector<Preset> all = doc_.project().presets;
    const auto it = std::find_if(all.begin(), all.end(), [&](const Preset &o) { return o.name == p.name; });
    it == all.end() ? all.push_back(std::move(p)) : void(*it = std::move(p));
    doc_.set_presets(std::move(all));
    print_foot();
}

bool ControlPanel::recall(const QString &name) {
    const auto &all = doc_.project().presets;
    const auto it = std::find_if(all.begin(), all.end(), [&](const Preset &p) { return p.name == name.toStdString(); });
    if (it == all.end())
        return false;
    preset_ = it->name;
    const auto wanted = it->positions, now = positions();
    for (const auto &[ref, position] : wanted) {
        const auto is = now.find(ref);
        if (is == now.end() || is->second == position)
            continue;
        const Part &part = *doc_.find(ref);
        const ModuleInfo &m = *doc_.store.module(part.module);
        const QString full = QString::fromStdString(ref), value = QString::fromStdString(position);
        bool number;
        const double v = value.toDouble(&number); // the part may be another one by now, so that it does not fit
        if (kind_of(m) == Encoder) {
            if (running_ && number)
                Q_EMIT knob(full, "turn", QString::number(int(v) - std::stoi(is->second)));
        } else if (const auto chosen = selector_of(part, doc_.store)) {
            if (number && v == std::floor(v) && v >= 1 && v <= double(chosen->contacts.size()))
                Q_EMIT knob(full, QString::fromStdString(chosen->param), value);
        } else if (kind_of(m) == Switch) {
            if (position == "true" || position == "false")
                Q_EMIT knob(full, "closed", value);
        } else if (const auto &w = m.behavior.at("wheel"); number && v >= w.at("min").get<double>() && v <= w.at("max").get<double>()) {
            Q_EMIT knob(full, QString::fromStdString(w.at("param")), value);
        }
    }
    print_foot();
    return true;
}

void ControlPanel::rename_preset(const QString &from, const QString &to) {
    const std::string name = to.trimmed().toStdString();
    std::vector<Preset> all = doc_.project().presets;
    const auto named = [&](const std::string &n) { return std::find_if(all.begin(), all.end(), [&](const Preset &p) { return p.name == n; }); };
    const auto it = named(from.toStdString());
    if (it == all.end() || name.empty() || named(name) != all.end())
        return;
    if (preset_ == it->name)
        preset_ = name;
    it->name = name;
    doc_.set_presets(std::move(all));
}

void ControlPanel::remove_preset(const QString &name) {
    std::vector<Preset> all = doc_.project().presets;
    std::erase_if(all, [&](const Preset &p) { return p.name == name.toStdString(); });
    doc_.set_presets(std::move(all));
}

void ControlPanel::turned(const std::string &ref, int clicks) {
    if (running_)
        turns_[ref] += clicks;
    print_foot();
}

void ControlPanel::preset_menu() {
    QMenu menu(this);
    std::vector<QString> names;
    for (const Preset &p : doc_.project().presets)
        names.push_back(QString::fromStdString(p.name));
    const auto exists = [&](const QString &n) { return std::find(names.begin(), names.end(), n.trimmed()) != names.end(); };
    const auto list = [&](QMenu *in, auto act) {
        for (const QString &n : names)
            in->addAction(QString(n).replace("&", "&&"), this, [n, act] { act(n); });
        in->setEnabled(!names.empty());
    };
    const auto sure = [this](const QString &question) { return QMessageBox::question(this, "Presets", question) == QMessageBox::Yes; };
    list(&menu, [this](const QString &n) { recall(n); });
    const QString now = preset();
    for (std::size_t i = 0; i < names.size(); i++) {
        QAction *a = menu.actions()[static_cast<qsizetype>(i)];
        a->setCheckable(true);
        a->setChecked(names[i] == now);
    }
    menu.setEnabled(true);
    menu.addSeparator();
    menu.addAction("Record...", this, [&] {
        int n = 1;
        while (exists(QString("Preset %1").arg(n)))
            n++;
        bool ok;
        const QString name = QInputDialog::getText(this, "Presets", "Name of the preset:", QLineEdit::Normal, QString("Preset %1").arg(n), &ok);
        if (ok && (!exists(name) || sure("Replace the preset \"" + name.trimmed() + "\"?")))
            record(name);
    });
    list(menu.addMenu("Replace"), [&](const QString &n) {
        if (sure("Replace the preset \"" + n + "\" with the positions of now?"))
            record(n);
    });
    list(menu.addMenu("Rename"), [&](const QString &n) {
        bool ok;
        const QString name = QInputDialog::getText(this, "Presets", "Name of the preset:", QLineEdit::Normal, n, &ok);
        if (ok && name.trimmed() != n && exists(name))
            QMessageBox::information(this, "Presets", "There is a preset \"" + name.trimmed() + "\" already.");
        else if (ok)
            rename_preset(n, name);
    });
    list(menu.addMenu("Delete"), [&](const QString &n) {
        if (sure("Delete the preset \"" + n + "\"?"))
            remove_preset(n);
    });
    menu.exec(presets_->mapToGlobal(QPoint(0, presets_->height())));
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

void ControlPanel::set_key(const std::string &ref, const QString &key) {
    PanelItem i = item(ref);
    i.key = key.trimmed().toStdString();
    store(i);
}

void ControlPanel::ask_key(const std::string &ref) {
    bool ok;
    const QString key = QInputDialog::getText(this, QString::fromStdString(ref),
                                              "Key of the keyboard that works it, such as A, 1, Return, Space or Shift;\n"
                                              "empty for none:",
                                              QLineEdit::Normal, QString::fromStdString(item(ref).key), &ok);
    if (ok)
        set_key(ref, key);
}

bool ControlPanel::key(const QKeyEvent &e, bool down) {
    if (edit_->isChecked())
        return false;
    const int k = e.key();
    const QString name = k == Qt::Key_Shift     ? "Shift"
                         : k == Qt::Key_Control ? "Ctrl"
                         : k == Qt::Key_Alt     ? "Alt"
                         : k == Qt::Key_Meta    ? "Meta"
                                                : QKeySequence(k).toString();
    if (name.isEmpty())
        return false;
    bool found = false;
    for (const Element &x : elements_) {
        if (x.kind != Button || QString::fromStdString(item(x.ref).key).compare(name, Qt::CaseInsensitive) != 0)
            continue;
        found = true;
        if (e.isAutoRepeat())
            continue;
        if (auto *b = qobject_cast<QAbstractButton *>(x.control))
            b->setDown(down);
        Q_EMIT button(QString::fromStdString(x.ref), down);
    }
    return found;
}

void ControlPanel::media_menu(const std::string &ref, QPoint global) {
    const Part *p = doc_.find(ref);
    if (!p)
        return;
    const auto value = [&](const char *name, const char *otherwise) {
        const auto it = p->params.find(name);
        return it == p->params.end() ? std::string(otherwise) : it->second;
    };
    const QString full = QString::fromStdString(ref);
    const std::string image = value("image", "");
    const bool in = !image.empty() && value("inserted", "true") == "true";
    const QString folder = QString::fromStdString(doc_.project().folder().string());
    QMenu menu(this);
    menu.addAction("Insert image...", this, [this, full, folder, image, files = doc_.store.module(p->module)->behavior.at("media").value("files", "")] {
        const QString start = image.empty() ? QSettings().value("files/disks", folder).toString()
                                            : QFileInfo(QDir(folder), QString::fromStdString(image)).path();
        const QString file = QFileDialog::getOpenFileName(this, "Image for " + full, start, QString::fromStdString(files) + ";;All files (*)");
        if (file.isEmpty())
            return;
        QSettings().setValue("files/disks", QFileInfo(file).path());
        Q_EMIT media(full, file);
    });
    const ModuleInfo &m = *doc_.store.module(p->module);
    if (m.behavior.at("media").contains("sizes"))
        menu.addAction("New image...", this, [this, ref] { new_media(ref); });
    menu.addSeparator();
    menu.addAction("Eject", this, [this, full] { Q_EMIT media(full, {}); })->setEnabled(in);
    if (std::any_of(m.params.begin(), m.params.end(), [](const ParamInfo &i) { return i.name == "protect"; })) {
        QAction *protect = menu.addAction("Write protect", this, [this, full](bool on) { Q_EMIT knob(full, "protect", on ? "true" : "false"); });
        protect->setCheckable(true);
        protect->setChecked(value("protect", "false") == "true");
    }
    menu.exec(global);
}

// An empty disk of one of the sizes of the drive, filled as its module says, which then goes into the drive.
void ControlPanel::new_media(const std::string &ref) {
    const Part *p = doc_.find(ref);
    if (!p)
        return;
    const Json &m = doc_.store.module(p->module)->behavior.at("media");
    QStringList sizes;
    for (const auto &n : m.at("names"))
        sizes << QString::fromStdString(n.get<std::string>());
    bool ok = false;
    const QString size = QInputDialog::getItem(this, "New disk", "Size", sizes, sizes.size() - 1, false, &ok);
    if (!ok)
        return;
    const QString folder = QString::fromStdString(doc_.project().folder().string());
    const QString file = QFileDialog::getSaveFileName(this, "New disk for " + QString::fromStdString(ref),
                                                      QSettings().value("files/disks", folder).toString() + "/disk.img",
                                                      QString::fromStdString(m.value("files", "")));
    if (file.isEmpty())
        return;
    QSettings().setValue("files/disks", QFileInfo(file).path());
    const auto bytes = m.at("sizes")[sizes.indexOf(size)].get<std::size_t>();
    std::ofstream out(file.toStdString(), std::ios::binary | std::ios::trunc);
    const std::string blank(bytes, char(m.value("fill", 0)));
    out.write(blank.data(), static_cast<std::streamsize>(blank.size()));
    if (!out) {
        QMessageBox::warning(this, "New disk", "Cannot write " + file);
        return;
    }
    out.close();
    Q_EMIT media(QString::fromStdString(ref), file);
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
        if (kind == Button)
            menu.addAction("Key...", this, [this, ref] { ask_key(ref); });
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
    if ((e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) && isActiveWindow())
        return key(*static_cast<QKeyEvent *>(e), e->type() == QEvent::KeyPress);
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
