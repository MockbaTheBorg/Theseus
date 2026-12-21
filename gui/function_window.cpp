// SPDX-License-Identifier: AGPL-3.0-or-later
#include "function_window.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "render.h"
#include "theseus/module.h"

using namespace panel;
using theseus::Function;
using S = theseus::FunctionSettings;

namespace {

constexpr int kSoftKeys = 6, kHead = 24, kFoot = 28, kPlot = 118, kRow = 25;

QFont screen_font(int pixels, bool bold = false) {
    QFont f("Sans");
    f.setPixelSize(pixels);
    f.setBold(bold);
    f.setStyleHint(QFont::SansSerif);
    return f;
}

QString number_text(double v) { return QLocale::c().toString(v, 'g', 10).remove(','); }
QString volts(double v) { return render::engineering(number_text(v).toStdString(), "V"); }

Section *section(const QString &title, QLayout *inside) {
    auto *s = new Section(title);
    inside->setContentsMargins(8, 22, 8, 6);
    s->setLayout(inside);
    return s;
}

const std::pair<S::Shape, const char *> kShapes[] = {{S::Sine, "SINE"}, {S::Square, "SQUARE"}, {S::Ramp, "RAMP"}, {S::Pulse, "PULSE"},
                                                     {S::Noise, "NOISE"}, {S::Prbs, "PRBS"}, {S::Dc, "DC"}, {S::Arb, "ARB"}};
QString shape_name(S::Shape s) {
    for (const auto &[shape, name] : kShapes)
        if (shape == s)
            return name;
    return {};
}
const char *const kTriggers[] = {"INTERNAL", "EXTERNAL", "MANUAL", "GATE"};
const char *const kModulating[] = {"SINE", "SQUARE", "TRIANGLE", "RAMP"};
const char *const kModes[] = {"", "AM", "FM", "PM", "PWM", "FSK", "SWEEP", "BURST"};

bool modulates(S::Mode m) { return m == S::Am || m == S::Fm || m == S::Pm || m == S::Pwm || m == S::Fsk; }

} // namespace

// ---------------------------------------------------------------- screen

FunctionScreen::FunctionScreen(QWidget *parent) : QWidget(parent) { setCursor(Qt::PointingHandCursor); }

void FunctionScreen::show_channel(int channel, View v) {
    views_[channel] = std::move(v);
    update();
}

QRectF FunctionScreen::area(int channel) const {
    const double w = (width() - 18) / 2.0;
    return {6 + channel * (w + 6), kHead + 2.0, w, height() - kHead - kFoot - 6.0};
}

int FunctionScreen::line_at(int channel, QPointF p) const {
    const double y = p.y() - (area(channel).top() + 46 + kPlot);
    const int i = int(std::floor(y / kRow));
    return y >= 0 && i < int(views_[channel].lines.size()) ? i : -1;
}

void FunctionScreen::mousePressEvent(QMouseEvent *e) {
    for (int c = 0; c < 2; c++)
        if (area(c).contains(e->position()))
            Q_EMIT picked(c, line_at(c, e->position()));
}

void FunctionScreen::mouseDoubleClickEvent(QMouseEvent *e) {
    for (int c = 0; c < 2; c++)
        if (area(c).contains(e->position()))
            Q_EMIT typed(c, line_at(c, e->position()));
}

void FunctionScreen::draw_wave(QPainter &p, const QRectF &whole, const S &given, QColor colour) const {
    const QRectF r = whole.adjusted(44, 0, 0, -12); // the scales are beside it
    S s = given;
    double span = 2 / s.hertz;
    if (s.shape == S::Noise || s.shape == S::Prbs)
        span = 40 / s.hertz;
    if (modulates(s.mode))
        span = 2 / s.rate;
    if (s.mode == S::Sweep)
        span = s.seconds;
    if (s.mode == S::Burst) { // one of them, also when it waits for a trigger
        if (s.trigger != S::Internal)
            s.period = s.cycles / s.hertz * 1.5;
        span = std::max(s.period, s.cycles / s.hertz) * 1.02;
    }
    s.trigger = S::Internal;
    const Function f(s);
    const double load = s.matched ? 0.5 : 1;
    // Each column shows from the lowest to the highest voltage in it, so that a fast carrier becomes an area.
    const int columns = int(r.width());
    std::vector<std::pair<double, double>> seen(static_cast<std::size_t>(columns), {1e9, -1e9});
    double low = 1e9, high = -1e9;
    constexpr int kPoints = 25;
    for (int i = 0; i < columns * kPoints; i++) {
        const double v = load * f.volts((i + 0.37) * span / (columns * kPoints));
        auto &[a, b] = seen[std::size_t(i / kPoints)];
        a = std::min(a, v), b = std::max(b, v);
        low = std::min(low, v), high = std::max(high, v);
    }
    const double top = std::max(high, 0.0), bottom = std::min(low, 0.0), range = std::max(top - bottom, 1e-9);
    const auto y = [&](double v) { return r.bottom() - 8 - (v - bottom) / range * (r.height() - 16); };
    p.setPen(QPen(colours().graticule, 1, Qt::DotLine));
    for (int i = 1; i < 8; i++)
        p.drawLine(QPointF(r.left() + r.width() * i / 8, r.top()), QPointF(r.left() + r.width() * i / 8, r.bottom()));
    p.setPen(QPen(colours().graticule.lighter(150), 1));
    p.drawLine(QPointF(r.left(), y(0)), QPointF(r.right(), y(0)));
    if (!given.output)
        colour = colour.darker(260);
    p.setPen(QPen(colour, 1.4));
    for (int i = 0; i < columns; i++) {
        auto [a, b] = seen[std::size_t(i)];
        if (i > 0) { // joined to the one before it
            a = std::min(a, seen[std::size_t(i - 1)].second);
            b = std::max(b, seen[std::size_t(i - 1)].first);
        }
        p.drawLine(QPointF(r.left() + i, y(b)), QPointF(r.left() + i, y(a) + 0.6));
    }
    p.setFont(screen_font(10));
    p.setPen(QColor("#aab4b2"));
    const auto label = [&](double v) {
        p.drawText(QRectF(whole.left(), y(v) - 7, 40, 14), Qt::AlignVCenter | Qt::AlignRight, volts(QString::number(v, 'g', 3).toDouble()));
    };
    label(high);
    if (y(low) - y(high) > 14)
        label(low);
    p.drawText(QRectF(r.left(), r.bottom(), r.width(), 13), Qt::AlignVCenter | Qt::AlignRight,
               render::engineering(QLocale::c().toString(span, 'g', 3).toStdString(), "s"));
}

void FunctionScreen::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colours &c = colours();
    p.setPen(QPen(c.knob_edge, 2));
    p.setBrush(QColor("#0b1012"));
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 4, 4);
    p.setFont(screen_font(11));
    p.setPen(QColor("#aab4b2"));
    p.drawText(QRectF(10, 2, width() - 20, kHead - 2), Qt::AlignVCenter | Qt::AlignLeft, status_);
    for (int i = 0; i < 2; i++) {
        const View &v = views_[i];
        const QRectF r = area(i);
        const QColor colour = c.channel[i];
        p.setPen(QPen(v.active ? colour : c.graticule, v.active ? 1.6 : 1));
        p.setBrush(QColor("#101719"));
        p.drawRoundedRect(r, 3, 3);
        const QRectF head(r.left(), r.top(), r.width(), 22);
        p.setPen(Qt::NoPen);
        p.setBrush(v.active ? colour : colour.darker(300));
        p.drawRoundedRect(QRectF(head.left() + 4, head.top() + 4, 38, 16), 2, 2);
        p.setPen(v.active ? QColor("#0b1012") : colour);
        p.setFont(screen_font(11, true));
        p.drawText(QRectF(head.left() + 4, head.top() + 4, 38, 16), Qt::AlignCenter, QString("CH%1").arg(i + 1));
        p.setPen(QColor("#e8eeec"));
        p.drawText(head.adjusted(50, 4, -6, 2), Qt::AlignVCenter | Qt::AlignLeft, v.title);
        p.setPen(v.settings.output ? c.green : QColor("#7c8886"));
        p.drawText(head.adjusted(50, 4, -6, 2), Qt::AlignVCenter | Qt::AlignRight, v.settings.output ? "ON" : "OFF");
        draw_wave(p, QRectF(r.left() + 5, r.top() + 25, r.width() - 10, kPlot), v.settings, colour);
        p.setFont(screen_font(11));
        p.setPen(QColor("#aab4b2"));
        p.drawText(QRectF(r.left() + 8, r.top() + 26 + kPlot, r.width() - 16, 18), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(p.font()).elidedText(v.state, Qt::ElideRight, r.width() - 16));
        double y = r.top() + 46 + kPlot;
        for (const Line &l : v.lines) {
            const QRectF row(r.left() + 5, y, r.width() - 10, kRow - 3);
            y += kRow;
            if (l.chosen) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor("#1f3337"));
                p.drawRoundedRect(row, 2, 2);
            }
            p.setFont(screen_font(11));
            p.setPen(l.chosen ? colour : QColor("#8f9b99"));
            p.drawText(row.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, l.name);
            QFont f("Monospace");
            f.setStyleHint(QFont::Monospace);
            f.setPixelSize(l.chosen ? 17 : 14);
            f.setBold(l.chosen);
            p.setFont(f);
            p.setPen(v.active ? QColor("#f2f7f5") : QColor("#a9b3b1"));
            p.drawText(row.adjusted(6, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight, l.value);
            if (l.cursor >= 0) {
                const QFontMetricsF m(f);
                const double left = row.right() - 8 - m.horizontalAdvance(l.value) + m.horizontalAdvance(l.value.left(l.cursor));
                p.fillRect(QRectF(left, row.bottom() - 2, m.horizontalAdvance(l.value.at(l.cursor)), 2), colour);
            }
        }
    }
    // The names of the keys below the screen.
    p.setFont(screen_font(11, true));
    const double w = double(width()) / kSoftKeys;
    for (int i = 0; i < kSoftKeys; i++) {
        const QRectF r(i * w + 3, height() - kFoot, w - 6, kFoot - 5);
        const bool used = i < int(keys_.size()) && !keys_[std::size_t(i)].isEmpty();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(used ? "#2a3a3e" : "#141b1d"));
        p.drawRoundedRect(r, 2, 2);
        p.setPen(QColor("#e8eeec"));
        if (used)
            p.drawText(r, Qt::AlignCenter, keys_[std::size_t(i)]);
    }
}

// ---------------------------------------------------------------- drawing a wave

WaveEditor::WaveEditor(std::vector<double> points, QWidget *parent) : QWidget(parent) {
    set_points(std::move(points));
    setCursor(Qt::CrossCursor);
    setMinimumSize(320, 140);
}

// Always as many as can be drawn well; a wave with fewer is filled in.
void WaveEditor::set_points(std::vector<double> given) {
    constexpr std::size_t kPoints = 128;
    if (given.size() < 2)
        given = {0, 0};
    points_.resize(kPoints);
    for (std::size_t i = 0; i < kPoints; i++) {
        const double at = double(i) * double(given.size()) / kPoints;
        const auto k = std::size_t(at);
        const double f = at - double(k);
        points_[i] = given[k] * (1 - f) + given[(k + 1) % given.size()] * f;
    }
    update();
}

void WaveEditor::smooth() {
    const std::vector<double> was = points_;
    const std::size_t n = was.size();
    for (std::size_t i = 0; i < n; i++)
        points_[i] = (was[(i + n - 1) % n] + 2 * was[i] + was[(i + 1) % n]) / 4;
    update();
}

void WaveEditor::draw_to(QPointF to) {
    const auto index = [&](double x) { return std::clamp(int(x / width() * double(points_.size())), 0, int(points_.size()) - 1); };
    const int a = index(last_.x()), b = index(to.x());
    const auto value = [&](double y) { return std::clamp(1 - 2 * (y - 8) / (height() - 16), -1.0, 1.0); };
    for (int i = std::min(a, b); i <= std::max(a, b); i++) {
        const double part = a == b ? 1 : double(i - a) / (b - a);
        points_[std::size_t(i)] = value(last_.y() + (to.y() - last_.y()) * part);
    }
    last_ = to;
    update();
}

void WaveEditor::mousePressEvent(QMouseEvent *e) {
    last_ = e->position();
    draw_to(last_);
}

void WaveEditor::mouseMoveEvent(QMouseEvent *e) {
    if (e->buttons() & Qt::LeftButton)
        draw_to(e->position());
}

void WaveEditor::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor("#0b1012"));
    p.setPen(QPen(colours().graticule, 1, Qt::DotLine));
    for (int i = 1; i < 10; i++)
        p.drawLine(width() * i / 10, 0, width() * i / 10, height());
    for (int i = 0; i <= 4; i++)
        p.drawLine(0, 8 + (height() - 16) * i / 4, width(), 8 + (height() - 16) * i / 4);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colours().channel[0], 1.6));
    QPolygonF line;
    for (std::size_t i = 0; i <= points_.size(); i++)
        line << QPointF(double(i) / double(points_.size()) * width(), 8 + (1 - points_[i % points_.size()]) / 2 * (height() - 16));
    p.drawPolyline(line);
}

// ---------------------------------------------------------------- window

FunctionWindow::FunctionWindow() : Face("THESEUS   FG-25   TWO CHANNEL FUNCTION GENERATOR   1 µHz TO 25 MHz") {
    const Colours &c = colours();
    screen_ = new FunctionScreen;
    connect(screen_, &FunctionScreen::picked, this, [this](int channel, int line) {
        choose_channel(channel);
        const auto all = items();
        if (line >= 0 && line < int(all.size()) && all[std::size_t(line)].number)
            choose_item(all[std::size_t(line)].name);
    });
    connect(screen_, &FunctionScreen::typed, this, [this](int, int line) {
        const auto all = items();
        if (line >= 0 && line < int(all.size()) && all[std::size_t(line)].press)
            choose_item(all[std::size_t(line)].name);
    });
    auto *soft = new QHBoxLayout;
    soft->setSpacing(0);
    for (int i = 0; i < kSoftKeys; i++) {
        auto *k = new Key("▲");
        k->setToolTip("What the screen shows above it");
        connect(k, &Key::clicked, this, [this, i] { press_soft(i); });
        soft->addWidget(k, 1, Qt::AlignHCenter);
    }
    auto *left = new QVBoxLayout;
    left->setSpacing(4);
    left->addWidget(screen_);
    left->addLayout(soft);

    auto *waves = new QGridLayout;
    int n = 0;
    for (const auto &[shape, name] : kShapes) {
        auto *k = new Key(name, c.green);
        shapes_[shape] = k;
        waves->addWidget(k, n / 4, n % 4);
        n++;
        connect(k, &Key::clicked, this, [this, shape = shape] {
            now().shape = shape;
            send("shape");
            if (page_ != Wave)
                choose_page(Wave);
            item_ = shape == S::Dc ? "OFFSET" : item_;
            show_all();
        });
    }
    auto *functions = new QGridLayout;
    n = 0;
    for (const auto &[page, name, tip] : {std::tuple{Wave, "WAVE", "Frequency, amplitude and the like"},
                                          {Modulate, "MOD", "AM, FM, PM, PWM and FSK"},
                                          {Sweep, "SWEEP", "From one frequency to another"},
                                          {Burst, "BURST", "Some cycles, and a pause"},
                                          {Setup, "SETUP", "Load, sync output, alignment of the channels"}}) {
        auto *k = new Key(name, c.amber);
        k->setToolTip(tip);
        pages_[page] = k;
        functions->addWidget(k, n / 3, n % 3);
        n++;
        connect(k, &Key::clicked, this, [this, page = page] { choose_page(page); });
    }
    trigger_ = new Key("TRIGGER", c.red);
    trigger_->setToolTip("Starts a burst or a sweep whose trigger is MANUAL");
    functions->addWidget(trigger_, 1, 2);
    connect(trigger_, &Key::clicked, this, [this] { Q_EMIT action("fire", QString::number(channel_ + 1)); });

    auto *pad = new QGridLayout;
    pad->setSpacing(4);
    const char *const digits[] = {"7", "8", "9", "4", "5", "6", "1", "2", "3", "0", ".", "±"};
    for (int i = 0; i < 12; i++) {
        auto *k = new Key(digits[i]);
        connect(k, &Key::clicked, this, [this, d = QString(digits[i]).at(0)] { type(d); });
        pad->addWidget(k, i / 3, i % 3);
    }
    knob_ = new Knob({}, 66);
    knob_->set_endless();
    connect(knob_, &Knob::value_changed, this, [this](double v) {
        const int clicks = int(std::lround(v - std::exchange(clicks_, v)));
        turn(clicks);
    });
    auto *bigger = new Key("◀"), *smaller = new Key("▶");
    bigger->setToolTip("Bigger steps (Left)");
    smaller->setToolTip("Smaller steps (Right)");
    connect(bigger, &Key::clicked, this, [this] { move_digit(1); });
    connect(smaller, &Key::clicked, this, [this] { move_digit(-1); });
    auto *adjust = new QGridLayout;
    adjust->addWidget(knob_, 0, 0, 1, 2, Qt::AlignCenter);
    adjust->addWidget(bigger, 1, 0);
    adjust->addWidget(smaller, 1, 1);
    auto *entry = new QHBoxLayout;
    entry->addLayout(pad);
    entry->addSpacing(8);
    entry->addLayout(adjust);

    auto *outs = new QHBoxLayout;
    for (int i = 0; i < 2; i++) {
        channel_keys_[i] = new Key(QString("CH%1").arg(i + 1), c.channel[i]);
        channel_keys_[i]->setToolTip("Shows and sets this channel");
        connect(channel_keys_[i], &Key::clicked, this, [this, i] { choose_channel(i); });
        outputs_[i] = new Key("OUTPUT", c.green);
        connect(outputs_[i], &Key::clicked, this, [this, i] {
            const int was = std::exchange(channel_, i);
            now().output = !now().output;
            send("output");
            channel_ = was;
            show_all();
        });
        outs->addWidget(channel_keys_[i], 0, Qt::AlignVCenter);
        outs->addWidget(outputs_[i], 0, Qt::AlignVCenter);
        outs->addWidget(new Jack(Jack::Bnc, c.channel[i], "50 Ω"), 0, Qt::AlignVCenter);
        outs->addStretch();
    }
    outs->addWidget(new Jack(Jack::Bnc, {}, "SYNC"), 0, Qt::AlignVCenter);
    outs->addSpacing(12);
    outs->addWidget(new Jack(Jack::Bnc, {}, "TRIG IN"), 0, Qt::AlignVCenter);
    left->addSpacing(4);
    left->addWidget(section("CHANNELS", outs));
    left->addStretch();

    auto *right = new QVBoxLayout;
    right->setSpacing(8);
    right->addWidget(section("WAVEFORM", waves));
    right->addWidget(section("FUNCTION", functions));
    right->addWidget(section("ENTRY", entry), 1);
    auto *box = new QHBoxLayout(this);
    box->setContentsMargins(14, 26, 14, 14);
    box->setSpacing(10);
    box->addLayout(left, 1);
    box->addLayout(right);
    setFocusPolicy(Qt::StrongFocus);
    show_all();
}

void FunctionWindow::load(const std::map<std::string, std::string> &params) {
    for (int i = 0; i < 2; i++) {
        // The numbers of a mode that is off are not stored. They stay as long as the window does.
        S s = channels_[i];
        const S usual;
        s.output = usual.output, s.matched = usual.matched, s.shape = usual.shape, s.hertz = usual.hertz, s.amplitude = usual.amplitude;
        s.offset = usual.offset, s.duty = usual.duty, s.degrees = usual.degrees, s.edge = usual.edge, s.wave = usual.wave, s.mode = usual.mode;
        for (const auto &[name, value] : params)
            if (name.ends_with(i ? "_2" : "_1"))
                s.set(name.substr(0, name.size() - 2), value);
        channels_[i] = s;
    }
    const auto it = params.find("sync");
    sync_ = it == params.end() ? "ch1" : it->second;
    if (!std::exchange(loaded_, true)) { // it opens where it was left
        const S::Mode m = now().mode;
        page_ = m == S::Sweep ? Sweep : m == S::Burst ? Burst : modulates(m) ? Modulate : Wave;
    }
    show_all();
}

// ---------------------------------------------------------------- items

FunctionWindow::Page FunctionWindow::page_of(int channel) const {
    if (channel == channel_)
        return page_;
    const S::Mode m = channels_[channel].mode;
    return m == S::Sweep ? Sweep : m == S::Burst ? Burst : modulates(m) ? Modulate : Wave;
}

std::vector<FunctionWindow::Item> FunctionWindow::items() const { return items(channel_, page_); }

std::vector<FunctionWindow::Item> FunctionWindow::items(int channel, Page page) const {
    auto *self = const_cast<FunctionWindow *>(this);
    const S &s = channels_[channel];
    static const std::vector<Unit> hertz{{"MHz", 1e6}, {"kHz", 1e3}, {"Hz", 1}, {"mHz", 1e-3}}, volt{{"V", 1}, {"mV", 1e-3}},
        second{{"s", 1}, {"ms", 1e-3}, {"µs", 1e-6}, {"ns", 1e-9}}, percent{{"%", 1}}, degree{{"°", 1}}, count{{"", 1}};
    static const std::vector<Unit> peak{{"Vpp", 1}, {"mVpp", 1e-3}};
    std::vector<Item> all;
    const auto number = [&](const char *name, double S::*what, double min, double max, const std::vector<Unit> &units, double finest) {
        all.push_back({name, what, min, max, units, finest, {}, {}});
    };
    const auto choice = [&](const char *name, std::function<QString()> text, std::function<void()> press) {
        all.push_back({name, nullptr, 0, 0, {}, 0, std::move(text), std::move(press)});
    };
    const auto trigger = [&](int kinds) {
        choice("TRIGGER", [&s] { return QString(kTriggers[s.trigger]); }, [self, kinds] {
            self->now().trigger = static_cast<S::Trigger>((self->now().trigger + 1) % kinds);
            self->send_modulation();
        });
    };
    const auto off = [&] { choice("OFF", {}, [self] { self->set_mode(S::Plain); self->choose_page(Wave); }); };
    switch (page) {
    case Wave:
        if (s.shape != S::Dc) {
            number("FREQ", &S::hertz, 1e-6, 25e6, hertz, 1e-6);
            number("AMPL", &S::amplitude, 0, s.matched ? 10 : 20, peak, 1e-3);
        }
        number("OFFSET", &S::offset, s.matched ? -5 : -10, s.matched ? 5 : 10, volt, 1e-3);
        if (s.shape == S::Square || s.shape == S::Pulse)
            number("DUTY", &S::duty, 0.01, 99.99, percent, 0.01);
        if (s.shape == S::Ramp)
            number("SYMMETRY", &S::duty, 0, 100, percent, 0.01);
        if (s.shape == S::Pulse)
            number("EDGE", &S::edge, 1e-9, 1, second, 1e-9);
        if (s.shape == S::Arb) {
            choice("WAVE", [&s] {
                const auto &names = theseus::kWaveNames;
                return std::find(names.begin(), names.end(), s.wave) == names.end() ? QString("DRAWN") : QString::fromStdString(s.wave).toUpper();
            }, [self] {
                const auto &names = theseus::kWaveNames;
                const auto it = std::find(names.begin(), names.end(), self->now().wave);
                self->now().wave = it == names.end() || it + 1 == names.end() ? names.front() : *(it + 1);
                self->send("wave");
            });
            choice("DRAW...", {}, [self] { self->ask_wave(); });
        }
        if (s.shape != S::Dc && s.shape != S::Noise && s.shape != S::Prbs)
            number("PHASE", &S::degrees, -360, 360, degree, 0.1);
        break;
    case Modulate:
        choice("TYPE", [&s] { return QString(kModes[s.mode]); }, [self] {
            self->set_mode(self->now().mode == S::Fsk ? S::Am : static_cast<S::Mode>(self->now().mode + 1));
        });
        if (s.mode != S::Fsk)
            choice("SHAPE", [&s] { return QString(kModulating[s.by]); }, [self] {
                self->now().by = static_cast<S::By>((self->now().by + 1) % 4);
                self->send_modulation();
            });
        number("RATE", &S::rate, 1e-3, 1e6, hertz, 1e-3);
        if (s.mode == S::Am)
            number("DEPTH", &S::depth, 0, 120, percent, 0.1);
        if (s.mode == S::Fm)
            number("DEVIATION", &S::deviation, 0, std::max(s.hertz, 1e-3), hertz, 1e-3);
        if (s.mode == S::Pm)
            number("SHIFT", &S::shift, 0, 360, degree, 0.1);
        if (s.mode == S::Pwm)
            number("SWING", &S::swing, 0, 50, percent, 0.01);
        if (s.mode == S::Fsk)
            number("HOP", &S::hop, 1e-6, 25e6, hertz, 1e-6);
        off();
        break;
    case Sweep:
        number("FROM", &S::from, 1e-3, 25e6, hertz, 1e-3);
        number("TO", &S::to, 1e-3, 25e6, hertz, 1e-3);
        number("TIME", &S::seconds, 1e-6, 500, second, 1e-6);
        choice("SPACING", [&s] { return QString(s.logarithmic ? "LOG" : "LINEAR"); }, [self] {
            self->now().logarithmic = !self->now().logarithmic;
            self->send_modulation();
        });
        trigger(3);
        off();
        break;
    case Burst:
        number("CYCLES", &S::cycles, 1, 1e6, count, 1);
        number("PERIOD", &S::period, 1e-7, 500, second, 1e-7);
        trigger(4);
        off();
        break;
    case Setup:
        choice("LOAD", [&s] { return QString::fromUtf8(s.matched ? "50 Ω" : "HIGH-Z"); }, [self] {
            S &x = self->now();
            x.matched = !x.matched;
            self->send("load");
            if (x.matched) { // what 50 ohms leave of 20 volts
                x.amplitude = std::min(x.amplitude, 10.0), x.offset = std::clamp(x.offset, -5.0, 5.0);
                self->send("amplitude");
                self->send("offset");
            }
        });
        choice("SYNC", [self] { return QString::fromStdString(self->sync_).toUpper(); }, [self] {
            self->sync_ = self->sync_ == "ch1" ? "ch2" : self->sync_ == "ch2" ? "off" : "ch1";
            Q_EMIT self->changed("sync", QString::fromStdString(self->sync_));
        });
        choice("ALIGN", {}, [self] { Q_EMIT self->action("align", "1"); });
        choice(channel == 0 ? "COPY TO 2" : "COPY TO 1", {}, [self] {
            const S from = self->now();
            const int was = self->channel_;
            self->channel_ = 1 - was;
            self->now() = from;
            for (const char *name : {"shape", "hertz", "load", "amplitude", "offset", "duty", "phase", "edge", "wave", "modulation", "output"})
                self->send(name);
            self->channel_ = was;
        });
        break;
    }
    return all;
}

void FunctionWindow::send(const char *name) {
    const S &s = now();
    static const char *const shapes[] = {"sine", "square", "ramp", "pulse", "noise", "prbs", "dc", "arb"};
    const std::string n = name;
    const QString value = n == "output"      ? QString(s.output ? "true" : "false")
                          : n == "shape"     ? QString(shapes[s.shape])
                          : n == "load"      ? QString(s.matched ? "50" : "high-z")
                          : n == "wave"      ? QString::fromStdString(s.wave)
                          : n == "modulation" ? QString::fromStdString(s.modulation())
                                              : number_text(n == "hertz"       ? s.hertz
                                                            : n == "amplitude" ? s.amplitude
                                                            : n == "offset"    ? s.offset
                                                            : n == "duty"      ? s.duty
                                                            : n == "phase"     ? s.degrees
                                                                               : s.edge);
    Q_EMIT changed(QString(name) + (channel_ ? "_2" : "_1"), value);
}

void FunctionWindow::send_item(const Item &i) {
    const std::pair<double S::*, const char *> own[] = {{&S::hertz, "hertz"}, {&S::amplitude, "amplitude"}, {&S::offset, "offset"},
                                                       {&S::duty, "duty"},   {&S::degrees, "phase"},       {&S::edge, "edge"}};
    for (const auto &[what, name] : own)
        if (what == i.number) {
            send(name);
            return;
        }
    send_modulation();
}

// ---------------------------------------------------------------- numbers

std::pair<double, QString> FunctionWindow::scaled(const Item &i, double value) {
    for (const Unit &u : i.units)
        if (std::abs(value) >= u.factor * (1 - 1e-12))
            return {u.factor, QString::fromUtf8(u.name)};
    const Unit &u = value == 0 ? *std::find_if(i.units.begin(), i.units.end(), [](const Unit &x) { return x.factor == 1; }) : i.units.back();
    return {u.factor, QString::fromUtf8(u.name)};
}

int FunctionWindow::decimals(const Item &i, double value) {
    const double factor = scaled(i, value).first;
    const int before = std::max(1, int(std::floor(std::log10(std::max(std::abs(value) / factor, 1.0)) + 1e-9)) + 1);
    return std::clamp(int(std::lround(std::log10(factor / i.finest))), 0, 8 - before);
}

QString FunctionWindow::value_text(const Item &i, double value, int digit, int *cursor) {
    const auto [factor, unit] = scaled(i, value);
    const int places = decimals(i, value);
    const QString s = QString::number(value / factor, 'f', places);
    if (cursor) {
        const int point = s.contains('.') ? int(s.indexOf('.')) : int(s.size()), k = digit - int(std::lround(std::log10(factor)));
        *cursor = std::clamp(k >= 0 ? point - 1 - k : point - k, 0, int(s.size()) - 1);
    }
    return s + " " + unit;
}

// The knob begins with steps of a hundredth of the value.
int FunctionWindow::default_digit(const Item &i) const {
    const double v = std::abs(now().*i.number);
    const int least = int(std::lround(std::log10(i.finest)));
    return std::max(least, v > 0 ? int(std::floor(std::log10(v) + 1e-9)) - 1 : least + 1);
}

void FunctionWindow::set_number(double v) {
    for (const Item &i : items())
        if (i.name == item_ && i.number) {
            v = std::clamp(v, i.min, i.max);
            if (now().*i.number == v)
                break;
            now().*i.number = v;
            send_item(i);
        }
    show_all();
}

void FunctionWindow::turn(int clicks) {
    typed_.clear();
    for (const Item &i : items())
        if (i.name == item_ && i.number) {
            const int d = digits_.contains(item_) ? digits_[item_] : default_digit(i);
            digits_[item_] = d;
            const double step = std::pow(10, d), grid = i.finest;
            set_number(std::round((now().*i.number + clicks * step) / grid) * grid);
            return;
        }
}

void FunctionWindow::move_digit(int by) {
    for (const Item &i : items())
        if (i.name == item_ && i.number) {
            const double v = now().*i.number, factor = scaled(i, v).first;
            const int unit = int(std::lround(std::log10(factor)));
            const int least = unit - decimals(i, v), most = int(std::floor(std::log10(std::max(std::abs(v), factor)) + 1e-9));
            digits_[item_] = std::clamp((digits_.contains(item_) ? digits_[item_] : default_digit(i)) + by, least, most);
        }
    show_all();
}

void FunctionWindow::type(QChar c) {
    if (c == QChar(0xb1) || c == '-') {
        typed_ = typed_.startsWith('-') ? typed_.mid(1) : "-" + typed_;
    } else if (c.isDigit() || (c == '.' && !typed_.contains('.'))) {
        if (typed_.size() < 14)
            typed_ += c;
    }
    show_all();
}

void FunctionWindow::enter(double factor) {
    bool ok;
    const double v = QLocale::c().toDouble(typed_, &ok);
    typed_.clear();
    digits_.erase(item_);
    if (ok)
        set_number(v * factor);
    else
        show_all();
}

// ---------------------------------------------------------------- keys

void FunctionWindow::choose_channel(int c) {
    if (c == channel_)
        return;
    typed_.clear();
    digits_.clear();
    const Page theirs = page_of(c);
    channel_ = c;
    if (page_ != Setup)
        page_ = theirs;
    show_all();
}

void FunctionWindow::choose_page(Page p) {
    typed_.clear();
    page_ = p;
    const S::Mode m = now().mode;
    if (p == Modulate && !modulates(m))
        set_mode(S::Am);
    if (p == Sweep && m != S::Sweep) {
        if (now().trigger == S::Gate)
            now().trigger = S::Internal;
        set_mode(S::Sweep);
    }
    if (p == Burst && m != S::Burst)
        set_mode(S::Burst);
    show_all();
}

void FunctionWindow::set_mode(S::Mode m) {
    now().mode = m;
    if (m == S::Pwm && now().shape != S::Square && now().shape != S::Pulse) { // only these have a width
        now().shape = S::Square;
        send("shape");
    }
    send_modulation();
    show_all();
}

void FunctionWindow::choose_item(const QString &name) {
    typed_.clear();
    for (const Item &i : items())
        if (i.name == name) {
            if (i.number)
                item_ = name;
            else if (i.press)
                i.press();
            break;
        }
    show_all();
}

void FunctionWindow::press_soft(int key) {
    const auto all = items();
    if (!typed_.isEmpty()) { // the keys are units now
        for (const Item &i : all)
            if (i.name == item_) {
                if (key < int(i.units.size()))
                    enter(i.units[std::size_t(key)].factor);
                else if (key == kSoftKeys - 1)
                    typed_.clear(), show_all();
                return;
            }
        return;
    }
    if (key < int(all.size()))
        choose_item(all[std::size_t(key)].name);
}

void FunctionWindow::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
    case Qt::Key_Left: move_digit(1); return;
    case Qt::Key_Right: move_digit(-1); return;
    case Qt::Key_Up: turn(1); return;
    case Qt::Key_Down: turn(-1); return;
    case Qt::Key_Escape: typed_.clear(), show_all(); return;
    case Qt::Key_Backspace: typed_.chop(1), show_all(); return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!typed_.isEmpty())
            enter(1);
        return;
    default: break;
    }
    const QChar c = e->text().isEmpty() ? QChar() : e->text().at(0);
    if (c.isDigit() || c == '.' || c == '-')
        type(c);
    else if (!typed_.isEmpty() && QString("kKmMuUnN").contains(c)) // 4.7k
        enter(c.toLower() == 'k' ? 1e3 : c == 'M' ? 1e6 : c == 'm' ? 1e-3 : c.toLower() == 'u' ? 1e-6 : 1e-9);
    else
        Face::keyPressEvent(e);
}

void FunctionWindow::ask_wave() {
    QDialog d(this);
    d.setWindowTitle(QString("Wave of channel %1").arg(channel_ + 1));
    auto *box = new QVBoxLayout(&d);
    auto *editor = new WaveEditor(theseus::wave_points(now().wave));
    box->addWidget(editor, 1);
    auto *starts = new QHBoxLayout;
    for (const std::string &name : theseus::kWaveNames) {
        auto *b = new QPushButton(QString::fromStdString(name));
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, editor, [editor, name] { editor->set_points(theseus::wave_points(name)); });
        starts->addWidget(b);
    }
    auto *smooth = new QPushButton("Smooth"), *import = new QPushButton("Import...");
    import->setToolTip("Numbers from a text or CSV file: the last column. They are scaled to the full height");
    for (QPushButton *b : {smooth, import}) {
        b->setAutoDefault(false);
        starts->addWidget(b);
    }
    connect(smooth, &QPushButton::clicked, editor, &WaveEditor::smooth);
    connect(import, &QPushButton::clicked, editor, [&d, editor] {
        QFile f(QFileDialog::getOpenFileName(&d, "Import a wave", {}, "Text and CSV (*.csv *.txt);;All files (*)"));
        if (f.fileName().isEmpty() || !f.open(QIODevice::ReadOnly))
            return;
        std::vector<double> points;
        while (!f.atEnd() && points.size() < 1000000) {
            const QStringList words = QString::fromUtf8(f.readLine(4096)).split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts);
            bool ok = false;
            const double v = words.isEmpty() ? 0 : words.last().toDouble(&ok);
            if (ok && std::isfinite(v))
                points.push_back(v);
        }
        double most = 0;
        for (double v : points)
            most = std::max(most, std::abs(v));
        if (points.size() < 2 || most == 0)
            return;
        for (double &v : points)
            v /= most;
        editor->set_points(std::move(points));
    });
    box->addLayout(starts);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    box->addWidget(buttons);
    if (d.exec() != QDialog::Accepted)
        return;
    QStringList words;
    for (double v : editor->points())
        words << QString::number(std::round(v * 1000) / 10);
    now().wave = words.join(' ').toStdString();
    send("wave");
    show_all();
}

// ---------------------------------------------------------------- display

void FunctionWindow::show_all() {
    { // the chosen number may not be on this page
        const auto all = items();
        const auto here = std::find_if(all.begin(), all.end(), [&](const Item &i) { return i.number && i.name == item_; });
        if (here == all.end()) {
            typed_.clear();
            const auto first = std::find_if(all.begin(), all.end(), [](const Item &i) { return i.number != nullptr; });
            if (first != all.end())
                item_ = first->name;
        }
    }
    for (int c = 0; c < 2; c++) {
        const S &s = channels_[c];
        FunctionScreen::View v;
        v.active = c == channel_;
        v.settings = s;
        v.title = shape_name(s.shape) + (s.mode == S::Plain ? "" : QString("  ") + kModes[s.mode]) + QString::fromUtf8(s.matched ? "   50 Ω" : "   HIGH-Z");
        const Page page = page_of(c);
        // The numbers of the page that is not shown: those of the wave, or of what is done to it.
        const Page other = page != Wave ? Wave : modulates(s.mode) ? Modulate : s.mode == S::Sweep ? Sweep : Burst;
        if (other == Wave || s.mode != S::Plain) {
            QStringList words;
            if (other != Wave)
                words << kModes[s.mode];
            for (const Item &i : items(c, other))
                if (i.number && words.size() < 4) {
                    const auto base = std::find_if(i.units.begin(), i.units.end(), [](const Unit &u) { return u.factor == 1; });
                    words << render::engineering(QLocale::c().toString(s.*i.number, 'g', 5).remove(',').toStdString(), base->name);
                }
            v.state = words.join("   ");
        }
        for (const Item &i : items(c, page)) {
            FunctionScreen::Line l;
            l.name = i.name;
            if (i.number) {
                l.chosen = v.active && i.name == item_;
                const int digit = digits_.contains(i.name) ? digits_.at(i.name) : l.chosen ? default_digit(i) : 0;
                l.value = value_text(i, s.*i.number, digit, l.chosen ? &l.cursor : nullptr);
                if (l.chosen && !typed_.isEmpty()) {
                    l.value = typed_ + "_";
                    l.cursor = -1;
                }
            } else if (i.text) {
                l.value = i.text();
            }
            v.lines.push_back(std::move(l));
        }
        screen_->show_channel(c, std::move(v));
        channel_keys_[c]->set_lamp(colours().channel[c], c == channel_);
        outputs_[c]->set_lamp(colours().green, s.output);
    }
    std::vector<QString> names;
    for (const Item &i : items()) {
        if (typed_.isEmpty())
            names.push_back(i.name);
        else if (i.name == item_) {
            names.clear();
            for (const Unit &u : i.units)
                names.push_back(*u.name ? QString::fromUtf8(u.name) : QString("ENTER"));
            names.resize(kSoftKeys);
            names.back() = "CANCEL";
            break;
        }
    }
    screen_->show_keys(std::move(names));
    const S::Mode m = now().mode;
    const bool waits = (m == S::Sweep || m == S::Burst) && now().trigger == S::Manual;
    screen_->show_status(QString("SYNC %1        %2").arg(QString::fromStdString(sync_).toUpper(), waits ? "Press TRIGGER to start" : ""));
    for (const auto &[shape, key] : shapes_)
        key->set_lamp(colours().green, shape == now().shape);
    for (const auto &[page, key] : pages_)
        key->set_lamp(colours().amber, page == page_);
    trigger_->set_lamp(colours().red, waits);
}
