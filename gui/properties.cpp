// SPDX-License-Identifier: AGPL-3.0-or-later
#include "properties.h"

#include <cmath>
#include <functional>

#include "supplies.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QCompleter>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "board_render.h"
#include "wire_list.h"

using namespace theseus;

namespace {

// Preferred values of IEC 60063 over the decades that are in the shops.
QStringList preferred(const std::string &series, const std::string &unit) {
    static const int kE24[] = {10, 11, 12, 13, 15, 16, 18, 20, 22, 24, 27, 30, 33, 36, 39, 43, 47, 51, 56, 62, 68, 75, 82, 91};
    const int step = series == "E24" ? 1 : series == "E12" ? 2 : 4;
    const int from = unit == "F" ? -12 : 0, to = unit == "F" ? -4 : 6;
    QStringList out;
    for (int decade = from; decade <= to; decade++)
        for (int i = 0; i < 24; i += step) {
            QString s = render::engineering(QString::number(kE24[i] / 10.0 * std::pow(10, decade), 'g', 12).toStdString());
            out << s.replace(QString::fromUtf8("µ"), "u").remove(' ');
        }
    return out;
}

} // namespace

Properties::Properties(Document &doc) : doc_(doc), box_(new QVBoxLayout(this)) {
    box_->setContentsMargins(0, 4, 0, 0);
    // Rebuilding destroys the field that caused the change, so wait until it has finished.
    auto later = [this] { QMetaObject::invokeMethod(this, &Properties::rebuild, Qt::QueuedConnection); };
    connect(&doc_, &Document::selection_changed, this, later);
    connect(&doc_, &Document::state_changed, this, later);
    rebuild();
}

void Properties::set_running(bool on) {
    running_ = on;
    rebuild();
}

void Properties::edit() {
    rebuild();
    if (first_) {
        first_->setFocus();
        if (auto *e = qobject_cast<QLineEdit *>(first_))
            e->selectAll();
        if (auto *c = qobject_cast<QComboBox *>(first_); c && c->lineEdit())
            c->lineEdit()->selectAll();
    }
}

void Properties::rebuild() {
    delete form_;
    first_ = nullptr;
    form_ = new QWidget(this);
    auto *f = new QFormLayout(form_);
    f->setContentsMargins(2, 0, 2, 0);
    f->setRowWrapPolicy(QFormLayout::WrapLongRows);
    box_->insertWidget(0, form_);

    const Selection &sel = doc_.selection();
    const bool board = doc_.view() == View::Board;
    const std::vector<const Part *> parts = doc_.parts();
    std::set<std::string> refs;
    for (const ItemId &id : sel)
        if (id.kind == ItemId::Part)
            refs.insert(parts[id.index]->ref);
    if (refs.size() == 1 && sel.begin()->kind == ItemId::Part && is_pins(parts[sel.begin()->index]->module)) {
        if (sel.size() == 1)
            show_pin(*parts[sel.begin()->index], f);
        else
            f->addRow(new QLabel(QString::number(sel.size()) + " pins selected"));
    } else if (refs.size() == 1 && sel.begin()->kind == ItemId::Part) {
        show_part(*parts[sel.begin()->index], f);
    } else if (board && !sel.empty() && std::all_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Wire; })) {
        show_wires(f);
    } else if (doc_.view() == View::Pcb && !sel.empty() &&
               std::all_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Wire; })) {
        show_tracks(f);
    } else if (board && !sel.empty() && sel.begin()->kind == ItemId::Board) {
        show_boards(f);
    } else if (doc_.view() == View::Pcb && !sel.empty() &&
               std::all_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Hole; })) {
        show_holes(f);
    } else if (doc_.view() == View::Pcb && sel.size() == 1 && sel.begin()->kind == ItemId::Note) {
        show_pcb_text(sel.begin()->index, f);
    } else if (sel.size() == 1 && sel.begin()->kind == ItemId::Plot) {
        show_plot(sel.begin()->index, f);
    } else if (sel.size() == 1 && (sel.begin()->kind == ItemId::Label || sel.begin()->kind == ItemId::Note)) {
        show_text(sel.begin()->kind == ItemId::Label, sel.begin()->index, f);
    } else if (sel.empty()) {
        show_project(f);
    } else {
        f->addRow(new QLabel(QString::number(sel.size()) + (sel.size() == 1 ? " item" : " items") + " selected"));
    }
    form_->setEnabled(!running_);
}

void Properties::show_part(const Part &part, QFormLayout *f) {
    const ModuleInfo *m = doc_.store.module(part.module);
    auto *title = new QLabel("<b>" + QString::fromStdString(m ? m->title : "Unknown module " + part.module).toHtmlEscaped() +
                             "</b>");
    title->setWordWrap(true);
    f->addRow(title);
    if (!m)
        return;
    const bool symbol = part.ref.starts_with("#"); // a supply, which has no reference
    const std::string ref = part.ref;
    auto *name = new QLineEdit(QString::fromStdString(ref), form_);
    if (symbol)
        name->hide();
    else
        f->addRow("Reference", name);
    if (!m->sizes.empty()) {
        auto *size = new QComboBox;
        for (const std::string &s : m->sizes)
            size->addItem(QString::fromStdString(s));
        size->setCurrentText(QString::fromStdString(m->size));
        size->setToolTip("Rows x pins in a row. Wires stay on the pins that remain");
        f->addRow("Size", size);
        connect(size, &QComboBox::activated, this, [this, size, ref](int) {
            doc_.set_size(ref, size->currentText().toStdString());
        });
    }
    if (doc_.view() == View::Pcb && !m->footprints.empty()) {
        auto *package = new QComboBox;
        for (const FootprintOption &o : m->footprints) {
            const QString text = QString::fromStdString(footprint_of(*m, o.footprint).name);
            package->addItem(text + (is_smd(footprint_of(*m, o.footprint)) ? "  (SMD)" : ""),
                             &o == &m->footprints.front() ? QString() : QString::fromStdString(o.footprint));
        }
        package->setCurrentIndex(std::max(0, package->findData(QString::fromStdString(part.footprint))));
        package->setEnabled(m->footprints.size() > 1);
        f->addRow("Package", package);
        connect(package, &QComboBox::activated, this, [this, package, ref](int) {
            Pcb b = doc_.pcb();
            for (PcbPart &x : b.parts)
                if (x.ref == ref)
                    set_footprint(x, doc_.store, package->currentData().toString().toStdString()), suit_side(b, x, doc_.store);
            doc_.commit(std::move(b), doc_.selection());
        });
    }
    if (doc_.view() == View::Pcb) {
        auto *lock = new QCheckBox("Locked in its place");
        lock->setChecked(part.locked);
        lock->setToolTip("It cannot be moved or turned, by hand or when the parts are arranged");
        f->addRow(lock);
        connect(lock, &QCheckBox::toggled, this, [this, ref](bool on) {
            Pcb b = doc_.pcb();
            for (PcbPart &x : b.parts)
                if (x.ref == ref)
                    x.locked = on;
            doc_.commit(std::move(b), doc_.selection());
        });
    }
    connect(name, &QLineEdit::editingFinished, this, [this, name, ref] {
        if (!name->isModified())
            return;
        name->setModified(false);
        try {
            doc_.set_reference(ref, name->text().trimmed().toStdString());
        } catch (const std::exception &e) {
            name->setText(QString::fromStdString(ref));
            Q_EMIT failed(QString::fromUtf8(e.what()));
        }
    });

    for (const ParamInfo &p : m->params) {
        auto it = part.params.find(p.name);
        const QString value = QString::fromStdString(it == part.params.end() ? p.value : it->second);
        const std::string param = p.name;
        QString label = QString::fromStdString(p.name).replace('_', ' ');
        label[0] = label[0].toUpper();
        QWidget *field;
        auto store = [this, ref, param, symbol](const QString &v) {
            const std::string text = v.trimmed().toStdString();
            if (symbol)
                doc_.set_selected_param(param, text);
            else
                doc_.set_param(ref, param, text);
        };
        if (p.value == "true" || p.value == "false") {
            auto *c = new QCheckBox;
            c->setChecked(value == "true" || value == "1");
            connect(c, &QCheckBox::toggled, this, [store](bool on) { store(on ? "true" : "false"); });
            field = c;
        } else if (!p.choices.empty() || !p.series.empty()) {
            auto *c = new QComboBox;
            if (p.choices.empty()) {
                c->setEditable(true);
                c->addItems(preferred(p.series, p.unit));
                c->setInsertPolicy(QComboBox::NoInsert);
                c->completer()->setCompletionMode(QCompleter::PopupCompletion);
                c->setCurrentText(render::engineering(value.toStdString()));
                connect(c->lineEdit(), &QLineEdit::editingFinished, this, [this, c, store, value, info = p] {
                    QString s = c->currentText().trimmed();
                    s.replace(QString::fromUtf8("µ"), "u");
                    if (const std::string why = value_problem(info, s.toStdString()); !why.empty()) {
                        c->setCurrentText(render::engineering(value.toStdString()));
                        Q_EMIT failed(QString::fromStdString(why));
                    } else if (s != render::engineering(value.toStdString()).replace(QString::fromUtf8("µ"), "u")) {
                        store(s);
                    }
                });
                connect(c, &QComboBox::activated, this, [c, store](int i) { store(c->itemText(i)); });
            } else {
                for (const std::string &x : p.choices)
                    c->addItem(QString::fromStdString(x));
                c->setCurrentText(value);
                connect(c, &QComboBox::activated, this, [c, store](int i) { store(c->itemText(i)); });
            }
            field = c;
        } else if (p.file) {
            field = new QWidget;
            auto *row = new QHBoxLayout(field);
            row->setContentsMargins(0, 0, 0, 0);
            auto *shown = new QLabel(value.isEmpty() ? "none" : value);
            shown->setTextInteractionFlags(Qt::TextSelectableByMouse);
            auto *choose = new QPushButton("Load...");
            row->addWidget(shown, 1);
            row->addWidget(choose);
            connect(choose, &QPushButton::clicked, this, [this, ref, param] {
                Q_EMIT choose_file(QString::fromStdString(ref), QString::fromStdString(param));
            });
            if (m->writes_back == param && !value.isEmpty()) {
                auto *restore = new QPushButton("Restore original");
                restore->setToolTip("Put back the contents that were first loaded into this chip");
                f->addRow(restore);
                connect(restore, &QPushButton::clicked, this, [this, ref, param] {
                    Q_EMIT restore_file(QString::fromStdString(ref), QString::fromStdString(param));
                });
            }
        } else {
            auto *e = new QLineEdit(value);
            connect(e, &QLineEdit::editingFinished, this, [this, e, store, value, symbol, info = p] {
                if (!e->isModified())
                    return;
                e->setModified(false);
                std::string why = value_problem(info, e->text().trimmed().toStdString());
                if (symbol && info.name == "net" && std::abs(volts_of_name(e->text().toStdString())) > SupplyNetwork::kMostVolts)
                    why = "supplies go up to 100 V";
                if (!why.empty()) {
                    Q_EMIT failed(QString::fromStdString(why));
                    e->setText(value);
                    return;
                }
                store(e->text());
            });
            if (!p.unit.empty())
                label += " (" + QString::fromStdString(p.unit) + ")";
            field = e;
        }
        field->setToolTip(QString::fromStdString(
            p.min.empty() ? p.help : p.help + (p.help.empty() ? "" : ". ") + "From " + p.min + " to " + p.max +
                                         (p.unit.empty() ? "" : " " + p.unit)));
        f->addRow(label, field);
        if (!first_)
            first_ = field;
    }
    if (is_subcircuit(part.module))
        show_subcircuit(part, f);
    if (!first_)
        first_ = name;
}

void Properties::show_subcircuit(const Part &part, QFormLayout *f) {
    const std::string key = inside_key(part.module), ref = part.ref;
    const auto it = doc_.project().insides.find(key);
    if (it == doc_.project().insides.end())
        return;
    const std::string &footprint = it->second.footprint;
    if (!footprint.empty()) {
        QString package = QString::fromStdString(footprint).section(':', -1).section('_', 0, 0);
        f->addRow("Package", new QLabel(package));
    }
    auto *open = new QPushButton("Open contents"), *pins = new QPushButton("Pins...");
    f->addRow(open);
    f->addRow(pins);
    connect(open, &QPushButton::clicked, this, [this, ref] { Q_EMIT open_contents(QString::fromStdString(ref)); });
    connect(pins, &QPushButton::clicked, this, [this, key] { Q_EMIT edit_pins(QString::fromStdString(key)); });
    if (const int others = doc_.uses(key) - 1; others > 0) {
        auto *note = new QLabel(others == 1 ? "Another part has the same contents. A change in one changes both."
                                            : QString::number(others) + " other parts have the same contents. A change in one changes all.");
        note->setWordWrap(true);
        f->addRow(note);
        auto *own = new QPushButton("Make independent");
        own->setToolTip("Gives this part its own copy of the contents");
        f->addRow(own);
        connect(own, &QPushButton::clicked, this, [this, ref] { doc_.make_independent(ref); }, Qt::QueuedConnection);
    }
}

// A pin of the chip, seen from inside of it.
void Properties::show_pin(const Part &part, QFormLayout *f) {
    const std::string key = inside_key(part.module);
    const auto it = doc_.project().insides.find(key);
    const ModuleInfo *m = doc_.store.module(part.module);
    if (it == doc_.project().insides.end() || !m || part.unit < 1 || part.unit > static_cast<int>(m->pins.size()))
        return;
    const PinInfo pin = m->pins[static_cast<std::size_t>(part.unit - 1)];
    f->addRow(new QLabel("<b>Pin " + QString::fromStdString(pin.number).toHtmlEscaped() + "</b>"));
    auto *name = new QLineEdit(QString::fromStdString(pin.name));
    f->addRow("Name", name);
    first_ = name;
    if (const ModuleInfo *base = doc_.store.module(it->second.base))
        if (const int i = base->find_pin_number(pin.number); i >= 0)
            f->addRow("Data sheet", new QLabel(QString::fromStdString(base->pins[static_cast<std::size_t>(i)].name)));
    connect(name, &QLineEdit::editingFinished, this, [this, name, pin, key] {
        if (!name->isModified())
            return;
        name->setModified(false);
        const auto found = doc_.project().insides.find(key);
        if (found == doc_.project().insides.end())
            return;
        Inside x = found->second;
        std::string wanted = name->text().trimmed().toStdString();
        const ModuleInfo *base = doc_.store.module(x.base);
        if (const int i = base ? base->find_pin_number(pin.number) : -1; i >= 0 && wanted.empty())
            wanted = base->pins[static_cast<std::size_t>(i)].name;
        for (PinInfo &p : x.pins)
            if (p.number == pin.number)
                p.name = wanted;
        try {
            doc_.set_pins(key, x);
        } catch (const std::exception &e) {
            name->setText(QString::fromStdString(pin.name));
            Q_EMIT failed(QString::fromUtf8(e.what()));
        }
    });
}

void Properties::show_text(bool label, int index, QFormLayout *f) {
    const Schematic &s = doc_.sheet();
    const bool board = doc_.view() == View::Board;
    auto *e = new QLineEdit(
        QString::fromStdString(label ? s.labels[index].text : board ? doc_.board().notes[index].text : s.notes[index].text)
            .replace('\n', "\\n"));
    f->addRow(label ? "Net name" : "Text", e);
    first_ = e;
    connect(e, &QLineEdit::editingFinished, this, [this, e, label, board, index] {
        if (!e->isModified() || e->text().trimmed().isEmpty())
            return;
        e->setModified(false);
        if (board) {
            Protoboard c = doc_.board();
            c.notes.at(index).text = e->text().trimmed().replace("\\n", "\n").toStdString();
            doc_.commit(std::move(c), doc_.selection());
            return;
        }
        Schematic c = doc_.sheet();
        auto &list_text = label ? c.labels.at(index).text : c.notes.at(index).text;
        list_text = e->text().trimmed().replace("\\n", "\n").toStdString();
        doc_.commit(std::move(c), doc_.selection());
    });
}

void Properties::show_plot(int index, QFormLayout *f) {
    const Plot &plot = doc_.sheet().plots.at(static_cast<std::size_t>(index));
    auto change = [this, index](const std::function<void(Plot &)> &how) {
        Schematic s = doc_.sheet();
        how(s.plots.at(static_cast<std::size_t>(index)));
        doc_.commit(std::move(s), doc_.selection());
    };
    f->addRow(new QLabel("<b>Plot</b>"));
    auto *kind = new QComboBox;
    static const std::map<std::string, QString> names = {
        {"ac", "Frequency response"}, {"dc", "DC sweep"}, {"point", "At rest"}, {"curves", "Curves of a part"}};
    for (const std::string &k : plot_kinds())
        kind->addItem(names.at(k), QString::fromStdString(k));
    kind->setCurrentIndex(kind->findData(QString::fromStdString(plot.kind)));
    f->addRow("Shows", kind);
    first_ = kind;
    connect(kind, &QComboBox::activated, this, [change, kind](int) {
        change([kind](Plot &p) {
            p.kind = kind->currentData().toString().toStdString();
            std::erase_if(p.settings, [&](const auto &s) { // only what means the same in every kind
                return s.first != "source" && s.first != "output" && s.first != "title";
            });
            p.result = {};
        });
    });
    for (const PlotSetting &s : plot_settings(plot.kind)) {
        const auto now = plot.settings.find(s.name);
        auto *e = new QLineEdit(now == plot.settings.end() ? QString() : QString::fromStdString(now->second));
        e->setPlaceholderText(QString::fromStdString(s.value));
        e->setToolTip(QString::fromStdString(s.help));
        QString title = QString::fromStdString(s.name);
        title[0] = title[0].toUpper();
        f->addRow(title, e);
        connect(e, &QLineEdit::editingFinished, this, [change, e, name = s.name] {
            if (!e->isModified())
                return;
            e->setModified(false);
            change([&](Plot &p) {
                if (const std::string v = e->text().trimmed().toStdString(); v.empty())
                    p.settings.erase(name);
                else
                    p.settings[name] = v;
            });
        });
    }
    for (const auto &[label, member] : {std::pair{"Width", &Plot::width}, {"Height", &Plot::height}}) {
        auto *size = new QDoubleSpinBox;
        size->setRange(20, 400);
        size->setSingleStep(kGrid / 100.0);
        size->setDecimals(2);
        size->setSuffix(" mm");
        size->setValue(plot.*member / 100.0);
        f->addRow(label, size);
        connect(size, &QDoubleSpinBox::editingFinished, this, [change, size, member] {
            const int v = static_cast<int>(std::lround(size->value() * 100 / kGrid)) * kGrid;
            change([&](Plot &p) { p.*member = v; });
        });
    }
    auto *compute = new QPushButton("Compute (F9)");
    f->addRow(compute);
    connect(compute, &QPushButton::clicked, this, [this] {
        if (doc_.compute_plots(true))
            Q_EMIT failed("The plot could not be computed: see what it says");
    });
}

void Properties::show_tracks(QFormLayout *f) {
    const Selection sel = doc_.selection();
    const Track &first = doc_.pcb().tracks.at(static_cast<std::size_t>(sel.begin()->index));
    f->addRow(new QLabel(sel.size() == 1 ? "<b>Segment</b>" : "<b>" + QString::number(sel.size()) + " segments</b>"));
    auto *width = new QDoubleSpinBox;
    width->setRange(0.1, 5);
    width->setSingleStep(0.05);
    width->setDecimals(2);
    width->setSuffix(" mm");
    width->setValue(first.width / 100.0);
    f->addRow("Width", width);
    auto *side = new QComboBox;
    side->addItems({"Front", "Back"});
    side->setCurrentIndex(first.layer == Front ? 0 : 1);
    f->addRow("Side", side);
    first_ = width;
    auto change = [this, sel](auto what) {
        Pcb b = doc_.pcb();
        for (const ItemId &i : sel)
            what(b.tracks.at(static_cast<std::size_t>(i.index)));
        doc_.commit(std::move(b), sel);
    };
    connect(width, &QDoubleSpinBox::editingFinished, this, [change, width] {
        change([&](Track &x) { x.width = static_cast<int>(std::lround(width->value() * 100)); });
    });
    connect(side, &QComboBox::activated, this, [change](int i) {
        change([&](Track &x) { x.layer = i == 0 ? Front : Back; });
    });
}

void Properties::show_pcb_text(int index, QFormLayout *f) {
    const PcbText &x = doc_.pcb().texts.at(static_cast<std::size_t>(index));
    f->addRow(new QLabel("<b>Text on the silkscreen</b>"));
    auto *text = new QLineEdit(QString::fromStdString(x.text), form_);
    f->addRow("Text", text);
    auto *size = new QDoubleSpinBox;
    size->setRange(0.5, 10);
    size->setSingleStep(0.1);
    size->setDecimals(2);
    size->setSuffix(" mm");
    size->setValue(x.size / 100.0);
    f->addRow("Height", size);
    auto *side = new QComboBox;
    side->addItems({"Front", "Back"});
    side->setCurrentIndex(x.layer == Front ? 0 : 1);
    f->addRow("Side", side);
    first_ = text;
    auto change = [this, index](auto what) {
        Pcb b = doc_.pcb();
        what(b.texts.at(static_cast<std::size_t>(index)));
        doc_.commit(std::move(b), doc_.selection());
    };
    connect(text, &QLineEdit::editingFinished, this, [change, text] {
        if (text->isModified() && !text->text().trimmed().isEmpty())
            change([&](PcbText &x) { x.text = text->text().trimmed().toStdString(); });
    });
    connect(size, &QDoubleSpinBox::editingFinished, this, [change, size] {
        change([&](PcbText &x) { x.size = static_cast<int>(std::lround(size->value() * 100)); });
    });
    connect(side, &QComboBox::activated, this, [change](int i) { change([&](PcbText &x) { x.layer = i == 0 ? Front : Back; }); });
}

void Properties::show_holes(QFormLayout *f) {
    const Selection sel = doc_.selection();
    const Hole &first = doc_.pcb().holes.at(static_cast<std::size_t>(sel.begin()->index));
    f->addRow(new QLabel(sel.size() == 1 ? "<b>Mounting hole</b>" : "<b>" + QString::number(sel.size()) + " mounting holes</b>"));
    auto *screw = new QComboBox;
    for (const Screw &s : kScrews)
        screw->addItem(s.name);
    screw->addItem("Other");
    screw->setCurrentIndex(static_cast<int>(std::size(kScrews)));
    for (std::size_t i = 0; i < std::size(kScrews); i++)
        if (kScrews[i].drill == first.drill && kScrews[i].clear == first.clear)
            screw->setCurrentIndex(static_cast<int>(i));
    f->addRow("Screw", screw);
    auto size = [&](const char *label, int value, const char *tip) {
        auto *box = new QDoubleSpinBox;
        box->setRange(0.5, 20);
        box->setSingleStep(0.1);
        box->setDecimals(2);
        box->setSuffix(" mm");
        box->setValue(value / 100.0);
        box->setToolTip(tip);
        f->addRow(label, box);
        return box;
    };
    auto *drill = size("Hole", first.drill, "The hole that is drilled, without copper");
    auto *clear = size("Head", first.clear, "What the head of the screw covers: copper and parts keep away from it");
    auto change = [this, sel](auto what) {
        Pcb b = doc_.pcb();
        for (const ItemId &i : sel)
            what(b.holes.at(static_cast<std::size_t>(i.index)));
        doc_.commit(std::move(b), sel);
    };
    connect(screw, &QComboBox::activated, this, [change](int i) {
        if (i < static_cast<int>(std::size(kScrews)))
            change([&](Hole &h) { h.drill = kScrews[i].drill, h.clear = kScrews[i].clear; });
    });
    connect(drill, &QDoubleSpinBox::editingFinished, this, [change, drill] {
        change([&](Hole &h) {
            h.drill = static_cast<int>(std::lround(drill->value() * 100));
            h.clear = std::max(h.clear, h.drill);
        });
    });
    connect(clear, &QDoubleSpinBox::editingFinished, this, [change, clear] {
        change([&](Hole &h) { h.clear = std::max(h.drill, static_cast<int>(std::lround(clear->value() * 100))); });
    });
}

void Properties::show_wires(QFormLayout *f) {
    const std::set<int> wires = doc_.selected_items().wires;
    const BoardWire &first = doc_.board().wires[*wires.begin()];
    f->addRow(new QLabel(wires.size() == 1 ? "<b>Wire</b>" : "<b>" + QString::number(wires.size()) + " wires</b>"));
    auto *colour = new QComboBox;
    for (const std::string &c : kWireColours) {
        QPixmap m(16, 16);
        m.fill(render::wire_colour(c));
        colour->addItem(m, QString::fromStdString(c));
    }
    colour->setCurrentText(QString::fromStdString(first.colour));
    f->addRow("Colour", colour);
    auto *flat = new QCheckBox("Cut to length, lying on the board");
    flat->setChecked(first.flat);
    flat->setToolTip("Otherwise it is a flexible jumper");
    f->addRow(flat);
    if (wires.size() == 1) {
        auto *length = new QLabel(wire_text(first));
        length->setWordWrap(true);
        f->addRow("Length", length);
    }
    first_ = colour;
    auto change = [this, wires](auto what) {
        Protoboard b = doc_.board();
        for (int i : wires)
            what(b.wires[i]);
        doc_.commit(std::move(b), doc_.selection());
    };
    connect(colour, &QComboBox::activated, this, [change, colour](int i) {
        change([&](BoardWire &w) { w.colour = colour->itemText(i).toStdString(); });
    });
    connect(flat, &QCheckBox::toggled, this, [change](bool on) {
        change([&](BoardWire &w) {
            const Point a = w.points.front(), b = w.points.back();
            w.flat = on;
            w.points = {a, b};
            if (on && a.x != b.x && a.y != b.y)
                w.points.insert(w.points.begin() + 1, {b.x, a.y});
        });
    });
}

void Properties::show_boards(QFormLayout *f) {
    const std::set<int> boards = doc_.selected_items().boards;
    f->addRow(new QLabel(boards.size() == 1 ? "<b>Protoboard, " + QString::number(doc_.board().boards[*boards.begin()].holes().size()) + " points</b>"
                                             : "<b>" + QString::number(boards.size()) + " protoboards</b>"));
    auto *split = new QCheckBox("Long supply rails interrupted in the middle");
    split->setChecked(doc_.board().boards[*boards.begin()].split);
    split->setToolTip("Many boards have rails in two halves. The coloured lines on them show the gap. "
                      "Right click a rail to change only that one.");
    f->addRow(split);
    first_ = split;
    connect(split, &QCheckBox::toggled, this, [this, boards](bool on) {
        Protoboard b = doc_.board();
        for (int i : boards)
            b.boards[i].split = b.boards[i].split_second = on;
        doc_.commit(std::move(b), doc_.selection());
    });
}

void Properties::show_project(QFormLayout *f) {
    f->addRow(new QLabel("<b>" + QString::fromStdString(doc_.project().name).toHtmlEscaped() + "</b>"));
    auto *corner = new QComboBox;
    corner->addItem("Minimum", "min");
    corner->addItem("Typical", "typ");
    corner->addItem("Maximum", "max");
    corner->setCurrentIndex(corner->findData(QString::fromStdString(doc_.project().corner)));
    corner->setToolTip("Which delays of the datasheets to use");
    f->addRow("Delays", corner);
    auto *strict = new QCheckBox("Corrupt data on timing violations");
    strict->setChecked(doc_.project().strict);
    strict->setToolTip("Otherwise violations are only reported");
    f->addRow(strict);
    auto store = [this, corner, strict] {
        doc_.set_options(corner->currentData().toString().toStdString(), strict->isChecked());
    };
    connect(corner, &QComboBox::activated, this, store);
    connect(strict, &QCheckBox::toggled, this, store);
    if (doc_.view() == View::Pcb) {
        auto *packages = new QComboBox;
        packages->addItems({"Through-hole", "Surface mount"});
        packages->setCurrentIndex(doc_.pcb().smd ? 1 : 0);
        packages->setToolTip("Gives every part that comes in such a package its first one, and new parts too");
        f->addRow("Packages", packages);
        auto *layers = new QComboBox;
        layers->addItems({"Two", "One, with wire jumpers", "One, without jumpers"});
        layers->setCurrentIndex(!doc_.pcb().single() ? 0 : doc_.pcb().jumpers ? 1 : 2);
        layers->setToolTip("One layer has all its copper on the back, and the tracks go when the number of layers changes");
        f->addRow("Copper layers", layers);
        first_ = layers;
        connect(layers, &QComboBox::activated, this, [this](int i) {
            Pcb b = doc_.pcb();
            set_layers(b, doc_.store, i == 0 ? 2 : 1, i != 2);
            doc_.commit(std::move(b), {});
        });
        auto *made = new QComboBox;
        auto same = [&](auto set) {
            Rules r = doc_.pcb().rules;
            set(r);
            return r.track == doc_.pcb().rules.track && r.clearance == doc_.pcb().rules.clearance;
        };
        made->addItems({"In a factory", "Etched at home"});
        made->setCurrentIndex(same(set_home_rules) ? 1 : same(set_factory_rules) ? 0 : -1);
        made->setToolTip("Tracks of 0.25 mm with gaps of 0.2 mm, or of 0.5 mm with gaps of 0.4 mm. Tracks on the board keep their width");
        f->addRow("Made", made);
        connect(made, &QComboBox::activated, this, [this](int i) {
            Pcb b = doc_.pcb();
            i == 1 ? set_home_rules(b.rules) : set_factory_rules(b.rules);
            b.teardrops = i == 1; // they hold pads that are drilled a little off
            if (b.single() && i == 0)
                b.rules.via = 180, b.rules.via_drill = 80;
            doc_.commit(std::move(b), doc_.selection());
        });
        auto setting = [&](const char *title, const char *tip, bool Pcb::*member) {
            auto *box = new QCheckBox(title);
            box->setChecked(doc_.pcb().*member);
            box->setToolTip(tip);
            f->addRow(box);
            connect(box, &QCheckBox::toggled, this, [this, member](bool on) {
                Pcb b = doc_.pcb();
                b.*member = on;
                doc_.commit(std::move(b), doc_.selection());
            });
        };
        setting("Round corners", "The copper is made with round corners, where there is room", &Pcb::rounded);
        setting("Teardrops", "Tracks widen where they meet pads, vias and each other, where there is room", &Pcb::teardrops);
        setting("Names of the parts on the silkscreen", "What each part is, such as Z80 or 4.7K, besides its reference", &Pcb::names);
        connect(packages, &QComboBox::activated, this, [this](int i) {
            Pcb b = doc_.pcb();
            prefer_packages(b, doc_.store, i == 1);
            doc_.commit(std::move(b), doc_.selection());
        });
    }
}
