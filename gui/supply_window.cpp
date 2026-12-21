// SPDX-License-Identifier: AGPL-3.0-or-later
#include "supply_window.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <cmath>

#include "theseus/module.h"

using namespace panel;

namespace {

QString number_text(double v, int decimals) { // without zeros at the end
    QString s = QString::number(v, 'f', decimals);
    if (s.contains('.'))
        s.remove(QRegularExpression("\\.?0+$"));
    return s;
}

} // namespace

SupplyWindow::SupplyWindow() : Face("THESEUS   PS-3   TRIPLE OUTPUT DC POWER SUPPLY") {
    auto *row = new QHBoxLayout;
    row->setSpacing(10);
    const struct {
        const char *title, *volts, *power, *limit;
    } kOutputs[] = {{"OUTPUT 1", "volts_1", "output_1", "limit_1"},
                    {"OUTPUT 2", "volts_2", "output_2", "limit_2"},
                    {"5 V FIXED", "", "output_5v", ""}};
    for (const auto &o : kOutputs) {
        Output x{o.volts, o.power, o.limit};
        auto *section = new Section(o.title);
        auto *grid = new QGridLayout(section);
        grid->setContentsMargins(10, 24, 10, 8);
        grid->setVerticalSpacing(4);
        x.volts_display = new Glass(Glass::Red, {46, 14});
        x.volts_display->add_digits(4, {1, 1, 36, 12});
        x.volts_display->add_mark("V", {38, 4, 7, 9});
        grid->addWidget(x.volts_display, 0, 0, 1, 2, Qt::AlignHCenter);
        if (*o.limit) {
            x.amperes_display = new Glass(Glass::Green, {46, 14});
            x.amperes_display->add_digits(4, {1, 1, 36, 12});
            x.amperes_display->add_mark("A", {38, 4, 7, 9});
            grid->addWidget(x.amperes_display, 1, 0, 1, 2, Qt::AlignHCenter);
            auto *lamps = new QHBoxLayout;
            x.cv = new Lamp("C.V.", colours().green);
            x.cc = new Lamp("C.C.", colours().red);
            lamps->addStretch();
            lamps->addWidget(x.cv);
            lamps->addWidget(x.cc);
            lamps->addStretch();
            grid->addLayout(lamps, 2, 0, 1, 2);
        }
        if (*o.volts) {
            x.knob = new Knob("VOLTAGE");
            x.knob->set_range(0, 30, 0.1, 0.01);
            x.knob->set_text([](double v) { return QString::number(v, 'f', 2) + " V"; });
            grid->addWidget(x.knob, 3, 0, Qt::AlignHCenter);
            connect(x.knob, &Knob::value_changed, this, [this, param = x.volts](double v) {
                update_displays();
                Q_EMIT changed(param, number_text(v, 2));
            });
        }
        if (*o.limit) {
            x.limit_knob = new Knob("CURRENT");
            x.limit_knob->set_range(0, 5, 0.01, 0.001);
            x.limit_knob->set_text([](double a) { return a > 0 ? QString::number(a, 'f', 3) + " A" : QString("no limit"); });
            grid->addWidget(x.limit_knob, 3, 1, Qt::AlignHCenter);
            connect(x.limit_knob, &Knob::value_changed, this, [this, param = x.limit](double a) {
                update_displays();
                Q_EMIT changed(param, number_text(a, 3));
            });
        }
        x.key = new Key("OUTPUT", colours().green);
        x.key->setCheckable(true);
        x.key->setToolTip("Switches the output on and off");
        grid->addWidget(x.key, 4, 0, 1, 2, Qt::AlignHCenter);
        connect(x.key, &Key::toggled, this, [this, param = x.power](bool on) {
            update_displays();
            Q_EMIT changed(param, on ? "true" : "false");
        });
        auto *posts = new QHBoxLayout;
        posts->addStretch();
        posts->addWidget(new Jack(Jack::Post, QColor("#c8251c"), "+"));
        posts->addWidget(new Jack(Jack::Post, QColor("#1c1c1c"), "−"));
        posts->addStretch();
        grid->addLayout(posts, 5, 0, 1, 2);
        grid->setRowStretch(3, 1); // the keys and the posts of all outputs in one line
        row->addWidget(section);
        outputs_.push_back(x);
    }
    auto *note = new QLabel("The outputs are isolated from each other. Connect + of one to − of the other for a "
                            "positive and a negative supply. Without a current limit an output is ideal and shows "
                            "no current; a limit set or removed while the circuit runs takes effect at the next start.");
    note->setWordWrap(true);
    QPalette p = note->palette();
    p.setColor(QPalette::WindowText, colours().print_on_face);
    note->setPalette(p);
    QFont f = note->font();
    f.setPixelSize(10);
    note->setFont(f);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(14, 26, 14, 12);
    box->addLayout(row);
    box->addWidget(note);
    update_displays();
}

void SupplyWindow::load(const std::map<std::string, std::string> &params) {
    for (Output &o : outputs_) {
        const QSignalBlocker a(o.key), b(o.knob), c(o.limit_knob);
        auto value = [&](const QString &key, const char *otherwise) {
            const auto it = params.find(key.toStdString());
            return it == params.end() ? std::string(otherwise) : it->second;
        };
        const std::string on = value(o.power, "true");
        o.key->setChecked(on == "true" || on == "1");
        if (double v = 12; o.knob) {
            theseus::parse_number(value(o.volts, "12"), v);
            o.knob->set_value(v);
        }
        if (double a = 0; o.limit_knob) {
            theseus::parse_number(value(o.limit, "0"), a);
            o.limit_knob->set_value(a);
        }
    }
    update_displays();
}

void SupplyWindow::set_running(bool on) {
    running_ = on;
    for (Output &o : outputs_)
        o.measured = false;
    update_displays();
}

void SupplyWindow::show_reading(const theseus::SupplyReading &r) {
    for (std::size_t i = 0; i < outputs_.size() && i < 3; i++) {
        Output &o = outputs_[i];
        o.measured = r.limited[i] && o.key->isChecked() && running_ && o.amperes_display;
        o.got_volts = std::max(r.volts[i], 0.0);
        o.amperes = std::abs(r.amperes[i]);
        o.limited = r.limited[i] == 2;
    }
    update_displays();
}

QString SupplyWindow::meter(int output) const {
    const Output &o = outputs_[std::size_t(output)];
    return o.measured ? QString::number(o.amperes, 'f', 3) + " A " + (o.limited ? "CC" : "CV") : QString();
}

void SupplyWindow::update_displays() {
    for (Output &o : outputs_) {
        const bool on = o.key->isChecked(), live = on && running_ && o.measured;
        const double set = o.knob ? o.knob->value() : 5;
        // Off, the display says so; on, it shows what was set, or what the circuit gets.
        o.volts_display->set_digits(0, on ? QString::number(live ? o.got_volts : set, 'f', 2) : "OFF");
        if (o.amperes_display) {
            const double limit = o.limit_knob->value();
            o.amperes_display->set_digits(0, live ? QString::number(o.amperes, 'f', 3)
                                             : limit > 0 ? QString::number(limit, 'f', 3)
                                                         : "----");
            o.cv->set_on(live && !o.limited);
            o.cc->set_on(live && o.limited);
        }
        o.key->setToolTip(on ? "The output is on; click to switch it off" : "The output is off; click to switch it on");
    }
}
