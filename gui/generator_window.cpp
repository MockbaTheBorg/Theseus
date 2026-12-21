// SPDX-License-Identifier: AGPL-3.0-or-later
#include "generator_window.h"

#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <cmath>

#include "theseus/module.h"

using namespace panel;

namespace {

// The display, in its own units: waves and the setting that the knob changes at the top, the frequency
// in big digits, the amplitude and the offset below it.
constexpr QSizeF kGlass{124, 42};
constexpr double kMaxHertz = 20e6;

QString value_text(double v) { return QString::number(v, 'g', 10); }

Section *section(const QString &title, QLayout *inside) {
    auto *s = new Section(title);
    inside->setContentsMargins(8, 22, 8, 6);
    s->setLayout(inside);
    return s;
}

} // namespace

GeneratorWindow::GeneratorWindow() : Face("THESEUS   FG-20   FUNCTION GENERATOR   0.001 Hz TO 20 MHz") {
    glass_ = new Glass(Glass::Lcd, kGlass);
    glass_->set_pixels_per_unit(3.6);
    glass_->installEventFilter(this);
    glass_->setToolTip("Double click to type the value that the knob changes");
    int x = 2;
    for (const char *s : {"~sine", "~triangle", "~square"}) {
        shape_marks_[QString(s).mid(1)] = glass_->add_mark(s, {double(x), 2, 9, 5});
        x += 13;
    }
    setting_marks_["hertz"] = glass_->add_mark("FREQ", {56, 1.5, 16, 6});
    setting_marks_["amplitude"] = glass_->add_mark("AMPL", {76, 1.5, 16, 6});
    setting_marks_["offset"] = glass_->add_mark("OFFSET", {96, 1.5, 24, 6});
    const int hertz = glass_->add_digits(8, {2, 10, 96, 18});
    unit_marks_["MHz"] = glass_->add_mark("MHz", {101, 10, 20, 5.5});
    unit_marks_["kHz"] = glass_->add_mark("kHz", {101, 16.5, 20, 5.5});
    unit_marks_["Hz"] = glass_->add_mark("Hz", {101, 23, 20, 5.5});
    const int amplitude = glass_->add_digits(5, {2, 32, 36, 8});
    glass_->set_mark(glass_->add_mark("Vpk", {39, 34, 13, 5}), true);
    const int offset = glass_->add_digits(6, {62, 32, 43, 8});
    glass_->set_mark(glass_->add_mark("V", {106, 34, 6, 5}), true);
    glass_->set_mark(glass_->add_mark("AMP", {39, 29, 13, 4}), true);
    glass_->set_mark(glass_->add_mark("OFS", {106, 29, 13, 4}), true);

    settings_ = {{"hertz", "FREQ", 0.001, kMaxHertz, -3, 7, hertz, nullptr, 1000, 2},
                 {"amplitude", "AMPL", 0, 100, -3, 1, amplitude, nullptr, 1, -1},
                 {"offset", "OFFSET", -100, 100, -3, 1, offset, nullptr, 0, -1}};

    auto *waves = new QVBoxLayout;
    for (const auto &[label, value] : {std::pair{"SINE", "sine"}, {"TRIANGLE", "triangle"}, {"SQUARE", "square"}}) {
        auto *k = new Key(label, colours().green);
        k->setToolTip(QString("A ") + value + " wave");
        shapes_[value] = k;
        waves->addWidget(k);
        connect(k, &Key::clicked, this, [this, v = QString(value)] {
            set_shape(v);
            Q_EMIT changed("shape", v);
        });
    }
    auto *choices = new QVBoxLayout;
    for (std::size_t i = 0; i < settings_.size(); i++) {
        Setting &s = settings_[i];
        s.key = new Key(s.name, colours().amber);
        s.key->setToolTip("The knob changes the " + QString(s.param == "hertz" ? "frequency" : s.param));
        choices->addWidget(s.key);
        connect(s.key, &Key::clicked, this, [this, p = s.param] { choose(p); });
    }
    knob_ = new Knob("ADJUST", 64);
    knob_->set_endless();
    connect(knob_, &Knob::value_changed, this, [this](double v) {
        const int clicks = int(std::lround(v - clicks_));
        clicks_ = v;
        turn(clicks);
    });
    auto *left = new Key("◀"), *right = new Key("▶");
    left->setToolTip("Bigger steps (Left)");
    right->setToolTip("Smaller steps (Right)");
    connect(left, &Key::clicked, this, [this] { move_digit(1); });
    connect(right, &Key::clicked, this, [this] { move_digit(-1); });
    auto *adjust = new QGridLayout;
    adjust->addWidget(knob_, 0, 0, 1, 2, Qt::AlignHCenter);
    adjust->addWidget(left, 1, 0);
    adjust->addWidget(right, 1, 1);
    auto *out = new QVBoxLayout;
    output_ = new Jack(Jack::Bnc, {}, "50 Ω");
    out->addWidget(output_, 0, Qt::AlignHCenter);
    out->addStretch();

    auto *top = new QHBoxLayout;
    top->addWidget(glass_, 0, Qt::AlignVCenter);
    top->addWidget(section("WAVEFORM", waves));
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(section("PARAMETER", choices));
    bottom->addWidget(section("ADJUST", adjust));
    bottom->addWidget(section("OUTPUT", out));
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(14, 26, 14, 14);
    box->setSpacing(10);
    box->addLayout(top);
    box->addLayout(bottom);
    setFocusPolicy(Qt::StrongFocus);
    choose("hertz");
    set_shape("sine");
}

void GeneratorWindow::load(const std::map<std::string, std::string> &params) {
    auto value = [&](const char *key, const char *otherwise) {
        const auto it = params.find(key);
        return it == params.end() ? std::string(otherwise) : it->second;
    };
    for (Setting &s : settings_)
        if (double v = 0; theseus::parse_number(value(s.param.toUtf8().constData(), s.param == "hertz" ? "1k" : s.param == "amplitude" ? "1" : "0"), v))
            s.value = std::clamp(v, s.min, s.max);
    set_shape(QString::fromStdString(value("shape", "sine")));
    double ohms = 50;
    theseus::parse_number(value("ohms", "50"), ohms);
    output_->setToolTip(QString("The output, through %1 Ω").arg(ohms));
    show_values();
}

void GeneratorWindow::choose(const QString &param) {
    for (int i = 0; i < int(settings_.size()); i++)
        if (settings_[std::size_t(i)].param == param)
            chosen_ = i;
    for (Setting &s : settings_) {
        s.key->set_lamp(colours().amber, &s == &chosen());
        glass_->set_mark(setting_marks_.at(s.param), &s == &chosen());
    }
    show_values();
}

void GeneratorWindow::set_shape(const QString &shape) {
    if (!shapes_.contains(shape))
        return;
    shape_ = shape;
    for (const auto &[name, key] : shapes_) {
        key->set_lamp(colours().green, name == shape);
        glass_->set_mark(shape_marks_.at(name), name == shape);
    }
}

void GeneratorWindow::move_digit(int by) {
    Setting &s = chosen();
    s.digit = std::clamp(s.digit + by, s.lowest, s.highest);
    show_values();
}

void GeneratorWindow::turn(int clicks) {
    Setting &s = chosen();
    const double step = std::pow(10, s.digit);
    const double v = std::clamp(std::round((s.value + clicks * step) / 1e-3) * 1e-3, s.min, s.max);
    if (v == s.value)
        return;
    s.value = v;
    show_values();
    Q_EMIT changed(s.param, value_text(v));
}

// Digits as a generator shows them: the frequency with as many decimals as fit, in Hz, kHz or MHz.
void GeneratorWindow::show_values() {
    for (Setting &s : settings_) {
        int unit = 0, decimals = 3;
        if (s.param == "hertz") {
            unit = s.value >= 1e6 ? 6 : s.value >= 1e3 ? 3 : 0;
            const double mantissa = s.value / std::pow(10, unit);
            const int before = std::max(1, int(std::floor(std::log10(std::max(mantissa, 1.0)))) + 1);
            decimals = std::min(8 - before, unit + 3);
            for (const auto &[name, mark] : unit_marks_)
                glass_->set_mark(mark, name == (unit == 6 ? "MHz" : unit == 3 ? "kHz" : "Hz"));
        } else {
            const double size = std::abs(s.value);
            decimals = size < 10 ? 3 : size < 100 ? 2 : 1;
        }
        glass_->set_digits(s.field, QString::number(s.value / std::pow(10, unit), 'f', decimals));
        glass_->set_cursor(s.field, &s == &chosen() ? s.digit - (unit - decimals) : -1);
    }
}

void GeneratorWindow::ask_value() {
    Setting &s = chosen();
    bool ok = false;
    const QString text = QInputDialog::getText(this, s.name, s.name + ":", QLineEdit::Normal, value_text(s.value), &ok);
    QString t = text.trimmed();
    t.remove(QRegularExpression("\\s*(Hz|V|Vpk)$")).remove(' ');
    if (double v = 0; ok && theseus::parse_number(t.toStdString(), v)) {
        s.value = std::clamp(v, s.min, s.max);
        show_values();
        Q_EMIT changed(s.param, value_text(s.value));
    }
}

bool GeneratorWindow::eventFilter(QObject *o, QEvent *e) {
    if (o == glass_ && e->type() == QEvent::MouseButtonDblClick) {
        ask_value();
        return true;
    }
    return Face::eventFilter(o, e);
}

void GeneratorWindow::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
    case Qt::Key_Left: move_digit(1); break;
    case Qt::Key_Right: move_digit(-1); break;
    case Qt::Key_Up: turn(1); break;
    case Qt::Key_Down: turn(-1); break;
    default: Face::keyPressEvent(e);
    }
}
