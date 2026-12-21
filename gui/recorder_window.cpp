// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recorder_window.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QPushButton>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>

#include "circuit.h"

using namespace theseus;

namespace {

constexpr int kGutter = 170, kHead = 22, kDivisions = 10, kRows = 8; // divisions across and up the screen
constexpr int kSpectrum = 8192; // points of a transform
constexpr int kSide = 178, kFoot = 42; // of an oscilloscope: the measures at the right, the readout below

using panel::colours;
using panel::Colours;
const QColor kInk("#c9d3cf"), kDim("#7b8985"); // text on the screen

QFont screen_font(int pixels, bool bold = false) {
    QFont f("Sans");
    f.setPixelSize(pixels);
    f.setBold(bold);
    return f;
}

QString scaled(double v, std::initializer_list<std::pair<double, const char *>> units) {
    for (const auto &[size, name] : units)
        if (std::abs(v) >= size * 0.9999995)
            return QString::number(v / size, 'g', 5) + ' ' + QString::fromUtf8(name);
    const auto &smallest = *(units.end() - 1);
    return QString::number(v / smallest.first, 'g', 4) + ' ' + QString::fromUtf8(smallest.second);
}

QString plain(QString name) { return name.remove("~{").remove('}'); }

QString short_number(double v) { // "10u", as parse_number() reads it
    for (const auto &[size, name] : {std::pair{1.0, ""}, {1e-3, "m"}, {1e-6, "u"}, {1e-9, "n"}})
        if (v >= size * 0.9999995)
            return QString::number(v / size, 'g', 6) + name;
    return QString::number(v);
}

std::vector<double> time_steps() {
    std::vector<double> out;
    for (int e = -8; e <= 0; e++)
        for (int m : {1, 2, 5})
            out.push_back(m * std::pow(10, e));
    return out;
}

// The colours that traces of the logic analyzer get by themselves, by their first channel.
struct TraceColour {
    const char *name, *value;
};
constexpr TraceColour kTraceColours[] = {{"Yellow", "#f2d530"}, {"Cyan", "#39c7e6"},   {"Magenta", "#e65ccf"}, {"Green", "#55d65f"},
                                         {"Orange", "#ff8c3a"}, {"Blue", "#6f9bff"},   {"Red", "#ff6257"},     {"Violet", "#b18cff"},
                                         {"Lime", "#b7e34b"},   {"White", "#dfe6e3"}};

const QRegularExpression kNumbered("^(.*?)(\\d+)$");

QString colour_key(const TraceRow &r) { return (r.bits.size() > 1 ? "g" : "") + QString::number(r.bits.front()); }

// What a condition calls a row: names with other characters go by their channel.
QString condition_name(const TraceRow &r) {
    static const QRegularExpression usable("^[^\\s,=]+$");
    const QString name = r.bits.size() > 1 ? r.name.section('[', 0, 0) : r.name;
    return usable.match(name).hasMatch() ? name : "CH" + QString::number(r.bits.front());
}

} // namespace

std::vector<TraceGroup> TraceGroup::parse(const QString &text) {
    std::vector<TraceGroup> out;
    std::set<int> taken;
    for (const QString &one : text.split(';', Qt::SkipEmptyParts)) {
        TraceGroup g{one.section('=', 0, 0).trimmed(), {}};
        for (const QString &c : one.section('=', 1).split(',', Qt::SkipEmptyParts)) {
            bool ok;
            const int channel = c.toInt(&ok);
            if (ok && channel >= 0 && channel < 32 && taken.insert(channel).second)
                g.bits.push_back(channel);
        }
        if (g.bits.size() > 1 && !g.name.isEmpty())
            out.push_back(std::move(g));
    }
    return out;
}

QString TraceGroup::text(const std::vector<TraceGroup> &all) {
    QStringList out;
    for (const TraceGroup &g : all) {
        QStringList bits;
        for (int b : g.bits)
            bits << QString::number(b);
        out << g.name + '=' + bits.join(',');
    }
    return out.join("; ");
}

QString seconds_text(double s) {
    return s == 0 ? "0 s" : scaled(s, {{1, "s"}, {1e-3, "ms"}, {1e-6, "µs"}, {1e-9, "ns"}, {1e-12, "ps"}});
}
QString hertz_text(double f) { return scaled(f, {{1e9, "GHz"}, {1e6, "MHz"}, {1e3, "kHz"}, {1, "Hz"}}); }

QString volts_text(double v, const char *unit) {
    if (std::isnan(v))
        return "open";
    const double size = std::abs(v);
    const char *prefix = "";
    if (size < 0.5e-9) {
        v = 0;
    } else if (size < 0.9995e-6) {
        v *= 1e9;
        prefix = "n";
    } else if (size < 0.9995e-3) {
        v *= 1e6;
        prefix = "µ";
    } else if (size < 0.9995) {
        v *= 1e3;
        prefix = "m";
    }
    const int digits = std::abs(v) < 9.995 ? 2 : std::abs(v) < 99.95 ? 1 : 0;
    return QString::number(v, 'f', v == 0 ? 0 : digits) + ' ' + QString::fromUtf8(prefix) + unit;
}

std::vector<TraceRow> make_rows(const std::vector<QString> &names, bool buses, const std::set<int> &open,
                                const std::vector<TraceGroup> &groups) {
    const QRegularExpression &numbered = kNumbered;
    std::vector<TraceRow> rows;
    const int n = static_cast<int>(names.size());
    std::map<int, int> grouped; // channel to group
    std::set<int> done;
    if (buses)
        for (int g = 0; g < static_cast<int>(groups.size()); g++)
            for (int b : groups[g].bits)
                if (b < n && !names[b].isEmpty())
                    grouped[b] = g;
    for (int i = 0; i < n;) {
        if (names[i].isEmpty()) {
            i++;
            continue;
        }
        if (const auto it = grouped.find(i); it != grouped.end()) { // the group stands where its first channel is
            const int id = TraceRow::kByHand + it->second;
            if (done.insert(id).second) {
                std::vector<int> bits;
                for (int b : groups[it->second].bits)
                    if (grouped.contains(b))
                        bits.push_back(b);
                if (open.contains(id) || bits.size() < 2)
                    for (int b : bits)
                        rows.push_back({plain(names[b]), {b}, id});
                else
                    rows.push_back({groups[it->second].name + '[' + QString::number(bits.size() - 1) + "..0]", bits, id});
            }
            i++;
            continue;
        }
        int end = i + 1, step = 0;
        const auto first = numbered.match(plain(names[i]));
        int number = first.captured(2).toInt();
        while (buses && first.hasMatch() && end < n && !grouped.contains(end)) {
            const auto next = numbered.match(plain(names[end]));
            if (!next.hasMatch() || next.captured(1) != first.captured(1))
                break;
            const int difference = next.captured(2).toInt() - number;
            if ((difference != 1 && difference != -1) || (step && difference != step))
                break;
            step = difference;
            number += step;
            end++;
        }
        if (end - i < 3)
            end = i + 1;
        const bool bus = end - i > 1;
        if (bus && !open.contains(i)) {
            TraceRow r;
            for (int k = i; k < end; k++)
                r.bits.push_back(k);
            if (step < 0)
                std::reverse(r.bits.begin(), r.bits.end());
            const int a = numbered.match(plain(names[r.bits.back()])).captured(2).toInt();
            const int b = numbered.match(plain(names[r.bits.front()])).captured(2).toInt();
            r.name = first.captured(1) + '[' + QString::number(a) + ".." + QString::number(b) + ']';
            r.group = i;
            rows.push_back(std::move(r));
        } else {
            for (int k = i; k < end; k++)
                rows.push_back({plain(names[k]), {k}, bus ? i : -1});
        }
        i = end;
    }
    return rows;
}

QString parse_trigger(const QString &text, const std::vector<QString> &names, RecorderSettings &s,
                      const std::vector<TraceGroup> &groups) {
    s.channel = -1;
    s.mask = s.value = 0;
    const std::vector<TraceRow> buses = make_rows(names, true, {}, groups);
    for (const QString &word : text.split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts)) {
        const QString name = word.section('=', 0, 0), want = word.section('=', 1).toLower();
        if (name.isEmpty() || want.isEmpty())
            return "'" + word + "': write NAME=VALUE";
        int channel = -1;
        for (std::size_t i = 0; i < names.size(); i++)
            if (!names[i].isEmpty() &&
                (!plain(names[i]).compare(name, Qt::CaseInsensitive) ||
                 !QString("CH%1").arg(i).compare(name, Qt::CaseInsensitive)))
                channel = static_cast<int>(i);
        if (channel >= 0) {
            const int edges = want == "rise" ? 1 : want == "fall" ? 2 : want == "edge" ? 3 : 0;
            if (edges) {
                if (s.channel >= 0)
                    return "only one edge is possible";
                s.channel = channel;
                s.edges = static_cast<std::uint32_t>(edges);
            } else if (want == "0" || want == "1") {
                s.mask |= 1u << channel;
                s.value |= want == "1" ? 1u << channel : 0;
            } else {
                return "'" + word + "': use 0, 1, rise, fall or edge";
            }
            continue;
        }
        const auto bus = std::find_if(buses.begin(), buses.end(), [&](const TraceRow &r) {
            return r.bits.size() > 1 && !r.name.section('[', 0, 0).compare(name, Qt::CaseInsensitive);
        });
        if (bus == buses.end())
            return "no channel is connected to '" + name + "'";
        for (int digit = 0; digit < want.size(); digit++) {
            const QChar c = want[want.size() - 1 - digit];
            if (c == 'x')
                continue;
            bool ok;
            const unsigned v = QString(c).toUInt(&ok, 16);
            if (!ok)
                return "'" + word + "': the value of a bus is hexadecimal, x fits any digit";
            for (int bit = 0; bit < 4; bit++) {
                const std::size_t at = static_cast<std::size_t>(digit * 4 + bit);
                if (at >= bus->bits.size()) {
                    if (v >> bit & 1)
                        return "'" + word + "': the bus is too narrow for this value";
                    continue;
                }
                s.mask |= 1u << bus->bits[at];
                s.value |= (v >> bit & 1) << bus->bits[at];
            }
        }
    }
    return {};
}

// ---------------------------------------------------------------- display

TraceView::TraceView(bool scope) : scope_(scope) {
    setMinimumSize(scope ? 560 : 520, scope ? 380 : 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setCursor(Qt::CrossCursor);
    setToolTip(scope ? QString() : "Right click a trace for its trigger, colour, group and decoders.\nCtrl or Shift and click names to select several; click the name of a bus to see its bits");
}

void TraceView::set_rows(std::vector<TraceRow> rows) {
    rows_ = std::move(rows);
    if (scope_ && !waves_.empty())
        fit_automatic(); // the bands change
    update();
}

const std::vector<double> &TraceView::volt_steps() {
    static const std::vector<double> steps = [] {
        std::vector<double> out;
        for (int e = -3; e <= 1; e++)
            for (int m : {1, 2, 5})
                out.push_back(m * std::pow(10, e));
        return out;
    }();
    return steps;
}

void TraceView::set_vertical(int c, Vertical v) {
    const bool same = vertical_[c].ac == v.ac && vertical_[c].shown == v.shown;
    vertical_[c] = v;
    phosphor_.clear();
    if (!same)
        make_spectra();
    if (v.automatic && !waves_.empty())
        fit_automatic();
    update();
}

// Each channel that is shown gets a band of the screen, top to bottom in order, with 0 V in sight.
void TraceView::fit_automatic() {
    std::vector<int> shown;
    for (const TraceRow &r : rows_)
        if (vertical_[r.bits[0]].shown)
            shown.push_back(r.bits[0]);
    if (display_ == Xy)
        shown = {0, 1};
    const double band = display_ == Xy ? kRows : double(kRows) / double(std::max<std::size_t>(shown.size(), 1));
    for (std::size_t k = 0; k < shown.size(); k++) {
        Vertical &v = vertical_[shown[k]];
        const Measured m = measure_wave(shown[k]);
        if (!v.automatic || std::isnan(m.low))
            continue;
        const bool zero = display_ != Xy; // in sight
        const double low = zero ? std::min(m.low, 0.0) : m.low, high = zero ? std::max(m.high, 0.0) : m.high, span = std::max(high - low, 1e-3);
        v.volts_div = volt_steps().back();
        for (double s : volt_steps())
            if (span / s <= band * 0.85) {
                v.volts_div = s;
                break;
            }
        const double centre = display_ == Xy ? 0 : kRows / 2.0 - band * (double(k) + 0.5);
        v.position = std::round((centre - (low + high) / 2 / v.volts_div) * 25) / 25;
    }
    Q_EMIT verticals_changed();
}

void TraceView::set_decoders(std::vector<Decoder> d) {
    decoders_ = std::move(d);
    decode_record();
    update();
}

void TraceView::decode_record() {
    decoded_.clear();
    for (const Decoder &d : decoders_)
        decoded_.push_back(decode(d, samples_, header_.end));
}

const Decoded *TraceView::piece_at(const TraceRow &r, std::int64_t time) const {
    const auto &pieces = decoded_[static_cast<std::size_t>(r.decoder)][static_cast<std::size_t>(r.line)].pieces;
    auto it = std::upper_bound(pieces.begin(), pieces.end(), time, [](std::int64_t t, const Decoded &d) { return t < d.from; });
    return it == pieces.begin() || (--it)->to < time ? nullptr : &*it;
}

void TraceView::clear() {
    samples_.clear();
    decode_record();
    waves_.clear();
    cursor_[0].reset();
    cursor_[1].reset();
    update();
    Q_EMIT cursors_moved();
}

void TraceView::show_record(const RecorderHeader &h, std::vector<RecorderSample> s) {
    header_ = h;
    samples_ = std::move(s);
    from_ = static_cast<double>(h.start - h.trigger);
    to_ = std::max(static_cast<double>(h.end - h.trigger), from_ + 1);
    decode_record();
    update();
    Q_EMIT cursors_moved();
}

ScopeMath ScopeMath::parse(const QString &s) {
    static const QRegularExpression form("^CH([1-4])([-+*])CH([1-4])$");
    ScopeMath m;
    if (const auto x = form.match(s); x.hasMatch())
        m = {x.captured(1).toInt() - 1, x.captured(3).toInt() - 1, x.captured(2)[0].toLatin1()};
    return m;
}

QString ScopeMath::text() const {
    if (!op)
        return "off";
    return QString("CH%1 %2 CH%3").arg(a + 1).arg(op == '-' ? "−" : op == '*' ? "×" : "+").arg(b + 1);
}

double TraceView::sample(const ScopeSample &s, int c) const {
    if (c < 4)
        return s.volts[c] - removed(c);
    if (!math_.op)
        return NAN;
    const double a = sample(s, math_.a), b = sample(s, math_.b);
    return math_.op == '+' ? a + b : math_.op == '-' ? a - b : a * b;
}

void TraceView::show_waves(const RecorderHeader &h, std::vector<ScopeSample> s) {
    if (!std::exchange(painted_, false)) // it was on the screen for a moment
        phosphor_.expose([this](QPainter &p) { p.setClipRect(plot()), draw_traces(p, plot()); });
    waves_ = std::move(s);
    const bool same = h.end - h.start == header_.end - header_.start && h.trigger - h.start == header_.trigger - header_.start;
    if (!same)
        phosphor_.clear();
    show_record(h, {});
    for (int c = 0; c < 4; c++) {
        const bool ac = std::exchange(vertical_[c].ac, false);
        const double mean = measure_wave(c).mean;
        mean_[c] = std::isnan(mean) ? 0 : mean;
        vertical_[c].ac = ac;
    }
    make_spectra();
    fit_automatic();
}

void TraceView::set_display(Display d) {
    display_ = d;
    phosphor_.clear();
    make_spectra();
    if (!waves_.empty())
        fit_automatic();
    update();
}

void TraceView::set_persistence(const QString &name) {
    phosphor_.set_persistence(name);
}

// How strong each frequency is: a Fourier transform of the record, with a Hann window.
void TraceView::make_spectra() {
    for (auto &s : spectra_)
        s.clear();
    if (display_ != Spectrum || waves_.empty() || header_.end <= header_.start)
        return;
    double strongest = -1e9;
    for (int c = 0; c < 5; c++) {
        if (!vertical_[c].shown || (c == ScopeMath::kChannel && !math_.op))
            continue;
        std::vector<std::complex<double>> x(kSpectrum);
        double mean = 0;
        std::size_t at = 0;
        bool open = false;
        for (int i = 0; i < kSpectrum; i++) {
            const double t = static_cast<double>(header_.start) + static_cast<double>(header_.end - header_.start) * i / kSpectrum;
            while (at + 1 < waves_.size() && static_cast<double>(waves_[at + 1].time) <= t)
                at++;
            double v = sample(waves_[at], c);
            if (at + 1 < waves_.size() && t > static_cast<double>(waves_[at].time))
                v += (sample(waves_[at + 1], c) - v) * (t - static_cast<double>(waves_[at].time)) /
                     static_cast<double>(waves_[at + 1].time - waves_[at].time);
            open |= std::isnan(v);
            x[static_cast<std::size_t>(i)] = v;
            mean += v / kSpectrum;
        }
        if (open)
            continue;
        constexpr double kPi = 3.14159265358979323846;
        for (int i = 0; i < kSpectrum; i++)
            x[static_cast<std::size_t>(i)] = (x[static_cast<std::size_t>(i)] - mean) * (0.5 - 0.5 * std::cos(2 * kPi * i / kSpectrum));
        for (std::size_t i = 1, j = 0; i < x.size(); i++) { // in bit-reversed order
            std::size_t bit = x.size() >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j)
                std::swap(x[i], x[j]);
        }
        for (std::size_t length = 2; length <= x.size(); length *= 2) {
            const std::complex<double> turn = std::polar(1.0, -2 * kPi / static_cast<double>(length));
            for (std::size_t from = 0; from < x.size(); from += length) {
                std::complex<double> w = 1;
                for (std::size_t k = from; k < from + length / 2; k++, w *= turn) {
                    const auto a = x[k], b = x[k + length / 2] * w;
                    x[k] = a + b;
                    x[k + length / 2] = a - b;
                }
            }
        }
        auto &out = spectra_[c];
        out.resize(kSpectrum / 2);
        for (std::size_t i = 0; i < out.size(); i++) { // the window halves the amplitude
            out[i] = static_cast<float>(20 * std::log10(std::abs(x[i]) * 4 / kSpectrum / std::sqrt(2.0) + 1e-9));
            if (i)
                strongest = std::max(strongest, double(out[i]));
        }
    }
    top_decibels_ = strongest > -1e8 ? std::ceil(strongest / 10) * 10 + 10 : 0;
}

std::vector<TraceView::Peak> TraceView::peaks(int c) const {
    std::vector<Peak> out;
    const auto &s = spectra_[c];
    const double step = 1e12 / static_cast<double>(std::max<std::int64_t>(header_.end - header_.start, 1));
    float strongest = -1000;
    for (std::size_t i = 1; i < s.size(); i++)
        strongest = std::max(strongest, s[i]);
    for (std::size_t i = 2; i + 2 < s.size(); i++) {
        if (s[i] < strongest - 60 || s[i] < -100 || s[i] <= s[i - 1] || s[i] < s[i + 1] || s[i] < s[i - 2] || s[i] < s[i + 2])
            continue;
        const double a = s[i - 1], b = s[i], d = s[i + 1], bend = a - 2 * b + d; // the top of a parabola through three points
        const double off = bend < 0 ? (a - d) / (2 * bend) : 0;
        out.push_back({(double(i) + off) * step, b - (a - d) * off / 4});
    }
    std::sort(out.begin(), out.end(), [](const Peak &a, const Peak &b) { return a.decibels > b.decibels; });
    return out;
}

double TraceView::x_of_hertz(double f) const { // each decade as wide as the others
    const double least = 1e12 / static_cast<double>(std::max<std::int64_t>(header_.end - header_.start, 1));
    return plot().left() + plot().width() * std::log(std::max(f, 1e-9) / least) / std::log(kSpectrum / 2.0);
}

void TraceView::draw_spectrum(QPainter &p, int c, QRectF area) const {
    const auto &s = spectra_[c];
    const double step = 1e12 / static_cast<double>(std::max<std::int64_t>(header_.end - header_.start, 1));
    const auto y = [&](double decibels) { return area.top() + (top_decibels_ - decibels) / (10 * kRows) * area.height(); };
    QPolygonF line;
    for (std::size_t i = 1; i < s.size(); i++) {
        const QPointF at(x_of_hertz(double(i) * step), std::min(y(s[i]), area.bottom() + 10));
        if (!line.isEmpty() && at.x() - line.back().x() < 0.7) // the strongest of a column
            line.back().setY(std::min(line.back().y(), at.y()));
        else
            line << at;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colours().channel[c], 1.4));
    p.drawPolyline(line);
    p.restore();
}

// The lines behind a spectrum: decades across, 10 dB each up.
void TraceView::draw_frequencies(QPainter &p, QRectF area) const {
    p.save();
    p.setFont(screen_font(10));
    const double least = 1e12 / static_cast<double>(std::max<std::int64_t>(header_.end - header_.start, 1));
    for (double decade = std::pow(10, std::floor(std::log10(least))); decade < least * kSpectrum / 2; decade *= 10)
        for (int m = 1; m < 10; m++) {
            const double x = x_of_hertz(decade * m);
            if (x < area.left() || x > area.right())
                continue;
            p.setPen(QPen(m == 1 ? colours().graticule.lighter(130) : colours().graticule, 1, m == 1 ? Qt::SolidLine : Qt::DotLine));
            p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            if (m == 1 && x < area.right() - 50) {
                p.setPen(kDim);
                p.drawText(QPointF(x + 3, area.bottom() - 4), hertz_text(decade));
            }
        }
    for (int i = 0; i <= kRows; i++) {
        const double y = area.top() + area.height() * i / kRows;
        p.setPen(QPen(colours().graticule, 1, Qt::DotLine));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        if (i && i < kRows) {
            p.setPen(kDim);
            p.drawText(QPointF(area.left() + 3, y - 2), QString::number(top_decibels_ - 10 * i) + " dBV");
        }
    }
    p.setPen(QPen(colours().graticule.lighter(130), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(area);
    p.restore();
}

// Channel 1 goes across and channel 2 up.
void TraceView::draw_xy(QPainter &p) const {
    const QRectF area = plot();
    const Vertical &h = vertical_[0];
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colours().green, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPolygonF line;
    const auto flush = [&] {
        if (line.size() > 1)
            p.drawPolyline(line);
        line.clear();
    };
    for (const ScopeSample &s : waves_) {
        const double x = sample(s, 0), y = sample(s, 1);
        if (std::isnan(x) || std::isnan(y)) {
            flush();
            continue;
        }
        const QPointF at(std::clamp(area.center().x() + (x / h.volts_div + h.position) * area.width() / kDivisions, -1e5, 1e5),
                         std::clamp(y_of(1, y), -1e5, 1e5));
        if (line.isEmpty() || (at - line.back()).manhattanLength() > 0.7)
            line << at;
    }
    if (line.size() == 1) // a voltage that stands still is a dot
        p.drawEllipse(line[0], 2, 2);
    flush();
    p.restore();
}

void TraceView::draw_traces(QPainter &p, QRectF area) const {
    if (display_ == Xy) {
        draw_xy(p);
        return;
    }
    for (auto r = rows_.rbegin(); r != rows_.rend(); ++r) // CH1 on top
        if (const int c = r->bits[0]; vertical_[c].shown)
            display_ == Spectrum ? draw_spectrum(p, c, area) : draw_wave(p, c, area, colours().channel[std::min(c, 4)]);
}

double TraceView::volts_at(int c, double time) const {
    const auto t = header_.trigger + static_cast<std::int64_t>(time);
    const auto after = std::upper_bound(waves_.begin(), waves_.end(), t,
                                        [](std::int64_t t, const ScopeSample &s) { return t < s.time; });
    if (after == waves_.begin())
        return NAN;
    const ScopeSample &a = *(after - 1);
    if (after == waves_.end())
        return sample(a, c);
    return sample(a, c) + (sample(*after, c) - sample(a, c)) * static_cast<double>(t - a.time) / static_cast<double>(after->time - a.time);
}

TraceView::Measured TraceView::measure_wave(int c) const {
    Measured m;
    double sum = 0, squares = 0, seconds = 0;
    for (std::size_t i = 0; i < waves_.size(); i++) {
        const double v = sample(waves_[i], c);
        if (std::isnan(v))
            continue;
        if (waves_[i].time >= header_.start || i + 1 == waves_.size() || waves_[i + 1].time > header_.start) {
            m.low = std::isnan(m.low) ? v : std::min(m.low, v);
            m.high = std::isnan(m.high) ? v : std::max(m.high, v);
        }
        if (i && !std::isnan(sample(waves_[i - 1], c))) {
            const double dt = static_cast<double>(waves_[i].time - waves_[i - 1].time);
            const double u = sample(waves_[i - 1], c);
            sum += (u + v) / 2 * dt;
            squares += (u * u + u * v + v * v) / 3 * dt;
            seconds += dt;
        }
    }
    if (seconds > 0) {
        m.mean = sum / seconds;
        m.rms = std::sqrt(squares / seconds);
    }
    const double level = (m.low + m.high) / 2, margin = (m.high - m.low) * 0.15;
    if (!(m.high - m.low > 2e-3))
        return m;
    double first = -1, last = -1, up = -1, high = 0, counted = 0;
    int rises = 0;
    bool low_seen = false, is_high = false;
    for (std::size_t i = 1; i < waves_.size(); i++) {
        const double a = sample(waves_[i - 1], c), b = sample(waves_[i], c);
        if (std::isnan(a) || std::isnan(b))
            continue;
        low_seen |= b < level - margin;
        if ((a < level) == (b < level))
            continue;
        const double at = static_cast<double>(waves_[i - 1].time) +
                          static_cast<double>(waves_[i].time - waves_[i - 1].time) * (level - a) / (b - a);
        if (b >= level && low_seen && !is_high) {
            rises++;
            if (first < 0)
                first = at;
            last = up = at;
            counted = high;
            is_high = true;
            low_seen = false;
        } else if (b < level && is_high) {
            high += at - up;
            is_high = false;
        }
    }
    if (rises >= 2 && last > first) {
        m.hertz = (rises - 1) * 1e12 / (last - first);
        m.duty = counted / (last - first);
    }
    return m;
}

// The voltage over time, on the scale of its channel.
void TraceView::draw_wave(QPainter &p, int c, QRectF, QColor colour) const {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colour, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    // Points that fall into one column become one vertical line.
    QPolygonF line;
    auto flush = [&] {
        if (line.size() > 1)
            p.drawPolyline(line);
        line.clear();
    };
    double column = -1e9, top = 0, bottom = 0, leave = 0;
    auto close_column = [&] {
        if (column > -1e8 && bottom - top > 1) {
            line << QPointF(column, top) << QPointF(column, bottom) << QPointF(column, leave);
        }
    };
    for (const ScopeSample &s : waves_) {
        const double x = x_of(static_cast<double>(s.time - header_.trigger));
        if (std::isnan(sample(s, c))) {
            close_column();
            column = -1e9;
            flush();
            continue;
        }
        const double at = std::clamp(y_of(c, sample(s, c)), -1e5, 1e5);
        if (x - column < 0.7) {
            top = std::min(top, at);
            bottom = std::max(bottom, at);
            leave = at;
            continue;
        }
        close_column();
        line << QPointF(x, at);
        column = x;
        top = bottom = leave = at;
    }
    close_column();
    flush();
    p.restore();
}

QRectF TraceView::plot() const {
    if (scope_) {
        QRectF area = QRectF(rect()).adjusted(12, 12, -kSide, -kFoot);
        if (display_ == Xy) { // square divisions, so that a circle is round
            const double division = std::min(area.width() / kDivisions, area.height() / kRows);
            const QPointF middle = area.center();
            area.setSize({division * kDivisions, division * kRows});
            area.moveCenter(middle);
        }
        return area;
    }
    return QRectF(rect()).adjusted(kGutter, kHead, -10, -kFoot);
}
bool TraceView::in_names(double x) const { return !scope_ && x < kGutter; }
double TraceView::x_of(double t) const { return plot().left() + (t - from_) / (to_ - from_) * plot().width(); }
double TraceView::time_of(double x) const { return from_ + (x - plot().left()) / plot().width() * (to_ - from_); }
double TraceView::y_of(int c, double volts) const {
    const QRectF area = plot();
    const Vertical &v = vertical_[c];
    return area.center().y() - (volts / v.volts_div + v.position) * area.height() / kRows;
}

TraceView::Value TraceView::value(const TraceRow &r, const RecorderSample &s) const {
    std::uint32_t v = 0;
    bool any_x = false, any_z = false, all_z = true;
    for (std::size_t i = 0; i < r.bits.size(); i++) {
        const int b = r.bits[i];
        v |= (s.val >> b & 1) << i;
        any_x |= s.x >> b & 1;
        any_z |= s.z >> b & 1;
        all_z &= s.z >> b & 1;
    }
    if (any_x || (any_z && !all_z))
        return {Value::Unknown, 0};
    return all_z ? Value{Value::Floating, 0} : Value{Value::Known, v};
}

TraceView::Value TraceView::value_at(const TraceRow &r, std::int64_t time) const {
    auto it = std::upper_bound(samples_.begin(), samples_.end(), time,
                               [](std::int64_t t, const RecorderSample &s) { return t < s.time; });
    return it == samples_.begin() ? Value{Value::Unknown, 0} : value(r, *--it);
}

QString TraceView::text(const TraceRow &r, Value v) const {
    if (v.kind != Value::Known)
        return v.kind == Value::Floating ? "Z" : "X";
    if (r.bits.size() == 1)
        return v.bits ? "H" : "L";
    return QString("%1").arg(v.bits, static_cast<int>(r.bits.size() + 3) / 4, 16, QChar('0')).toUpper();
}

TraceView::Measured TraceView::measure(const TraceRow &r) const {
    if (scope_)
        return measure_wave(r.bits[0]);
    std::int64_t first = -1, last = -1, high = 0, counted = 0, since = -1;
    int rises = 0;
    bool low_seen = false;
    for (const RecorderSample &s : samples_) {
        const Value v = value(r, s);
        if (v.kind != Value::Known)
            continue;
        if (!v.bits) {
            if (since >= 0)
                high += s.time - since;
            since = -1;
            low_seen = true;
        } else if (since < 0 && low_seen) {
            since = s.time;
            rises++;
            if (first < 0)
                first = s.time;
            last = s.time;
            counted = high; // only whole periods count
        }
    }
    if (rises < 2)
        return {};
    const double span = static_cast<double>(last - first);
    return {(rises - 1) * 1e12 / span, static_cast<double>(counted) / span};
}

QString TraceView::cursor_text() const {
    QStringList out;
    for (int i : {0, 1})
        if (cursor_[i])
            out << QString(i ? "B " : "A ") + seconds_text(*cursor_[i] * 1e-12);
    if (cursor_[0] && cursor_[1] && *cursor_[0] != *cursor_[1]) {
        const double d = (*cursor_[1] - *cursor_[0]) * 1e-12;
        out << "B - A " + seconds_text(d) + " (" + hertz_text(1 / std::abs(d)) + ")";
    }
    return out.isEmpty() ? QString("Left click sets cursor A, ") + (scope_ ? "right click" : "Shift and click") + " cursor B" : out.join("     ");
}


void TraceView::draw_row(QPainter &p, const TraceRow &r, QRectF area, QColor colour) const {
    const double top = area.top(), bottom = area.bottom(), middle = area.center().y();
    const double left = area.left(), right = area.right();
    const bool bus = r.bits.size() > 1;
    QColor fill = colour;
    fill.setAlpha(50);
    p.setPen(QPen(colour, 1.2));

    double busy_until = left - 1; // columns already painted solid
    auto segment = [&](double a, double b, Value v, bool first, bool last) {
        a = std::max(a, left);
        b = std::min(b, right);
        if (b < a)
            return;
        if (b - a < 1.2 && !first && !last) { // too short to see: one line from top to bottom
            if (a > busy_until + 0.9) {
                p.drawLine(QPointF(a, top), QPointF(a, bottom));
                busy_until = a;
            }
            return;
        }
        if (!first && !bus)
            p.drawLine(QPointF(a, top), QPointF(a, bottom));
        if (v.kind == Value::Floating) {
            p.drawLine(QPointF(a, middle), QPointF(b, middle));
        } else if (v.kind == Value::Unknown) {
            p.fillRect(QRectF(QPointF(a, top), QPointF(b, bottom)), QBrush(colour, Qt::BDiagPattern));
            p.drawLine(QPointF(a, top), QPointF(b, top));
            p.drawLine(QPointF(a, bottom), QPointF(b, bottom));
        } else if (!bus) {
            const double y = v.bits ? top : bottom;
            if (v.bits)
                p.fillRect(QRectF(QPointF(a, top), QPointF(b, bottom)), fill);
            p.drawLine(QPointF(a, y), QPointF(b, y));
        } else {
            const double s = std::min(3.0, (b - a) / 2), a1 = first ? a : a + s, b1 = last ? b : b - s;
            const QPointF shape[] = {{a, first ? top : middle}, {a1, top},    {b1, top}, {b, last ? top : middle},
                                     {b, last ? bottom : middle}, {b1, bottom}, {a1, bottom}, {a, first ? bottom : middle}};
            p.setBrush(fill);
            p.drawPolygon(shape, 8);
            const QString s_text = text(r, v);
            if (p.fontMetrics().horizontalAdvance(s_text) + 6 < b - a) {
                p.save();
                p.setPen(kInk);
                p.drawText(QRectF(QPointF(a, top), QPointF(b, bottom)), Qt::AlignCenter, s_text);
                p.restore();
            }
        }
    };

    auto it = std::upper_bound(samples_.begin(), samples_.end(), header_.trigger + static_cast<std::int64_t>(from_),
                               [](std::int64_t t, const RecorderSample &s) { return t < s.time; });
    if (it != samples_.begin())
        --it;
    if (it == samples_.end())
        return;
    auto x = [&](std::int64_t t) { return x_of(static_cast<double>(t - header_.trigger)); };
    double start = std::max(x(it->time), left);
    Value now = value(r, *it);
    bool first = true;
    for (++it; it != samples_.end(); ++it) {
        const Value v = value(r, *it);
        if (v == now)
            continue;
        const double here = x(it->time);
        segment(start, here, now, first, false);
        first = false;
        start = here;
        now = v;
        if (here > right)
            return;
    }
    segment(start, std::min(x(header_.end), right), now, first, true);
}

// What a decoder read, each piece in a box as long as it took.
void TraceView::draw_decoded(QPainter &p, const TraceRow &r, QRectF area) const {
    const auto &pieces = decoded_[static_cast<std::size_t>(r.decoder)][static_cast<std::size_t>(r.line)].pieces;
    const QFontMetricsF m(p.fontMetrics());
    if (pieces.empty()) {
        p.setPen(kDim);
        p.drawText(area, Qt::AlignVCenter | Qt::AlignLeft, "Nothing whole in this record");
    }
    double busy_until = area.left() - 1;
    for (const Decoded &d : pieces) {
        const double a = std::max(x_of(static_cast<double>(d.from - header_.trigger)), area.left());
        const double b = std::min(x_of(static_cast<double>(d.to - header_.trigger)), area.right());
        if (b < area.left())
            continue;
        if (a > area.right())
            break;
        const QColor colour = d.wrong ? colours().red : r.colour;
        p.setPen(QPen(colour, 1.2));
        if (b - a < 3) {
            if (a > busy_until + 0.9 || d.wrong) {
                p.drawLine(QPointF(a, area.top()), QPointF(a, area.bottom()));
                busy_until = a;
            }
            continue;
        }
        QColor fill = colour;
        fill.setAlpha(60);
        p.setBrush(fill);
        const QRectF box(QPointF(a, area.top()), QPointF(b, area.bottom()));
        p.drawRoundedRect(box, 3, 3);
        for (const QString &text : {d.text, d.brief})
            if (m.horizontalAdvance(text) + 6 < b - a) {
                p.setPen(kInk);
                p.drawText(box, Qt::AlignCenter, text);
                break;
            }
    }
    p.setBrush(Qt::NoBrush);
}

// Ten divisions across and eight up, with small marks on the middle lines.
void TraceView::draw_graticule(QPainter &p, QRectF area) const {
    const Colours &c = colours();
    const double w = area.width() / kDivisions, h = area.height() / kRows;
    p.save();
    p.setPen(QPen(c.graticule, 1, Qt::DotLine));
    for (int i = 1; i < kDivisions; i++)
        p.drawLine(QPointF(area.left() + i * w, area.top()), QPointF(area.left() + i * w, area.bottom()));
    for (int i = 1; i < kRows; i++)
        p.drawLine(QPointF(area.left(), area.top() + i * h), QPointF(area.right(), area.top() + i * h));
    p.setPen(QPen(c.graticule, 1));
    const QPointF mid = area.center();
    for (int i = 0; i <= kDivisions * 5; i++) {
        const double x = area.left() + i * w / 5;
        p.drawLine(QPointF(x, mid.y() - 3), QPointF(x, mid.y() + 3));
    }
    for (int i = 0; i <= kRows * 5; i++) {
        const double y = area.top() + i * h / 5;
        p.drawLine(QPointF(mid.x() - 3, y), QPointF(mid.x() + 3, y));
    }
    p.setPen(QPen(c.graticule.lighter(130), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(area);
    p.restore();
}

// Below the picture: the scale of each channel, the time base, the trigger and the state.
void TraceView::draw_readout(QPainter &p) const {
    const QRectF area = plot();
    const double top = area.bottom() + 6, left = scope_ ? area.left() : 10;
    p.save();
    p.setFont(screen_font(12, true));
    const QFontMetricsF m(p.font());
    double x = left;
    auto put = [&](const QString &text, QColor colour, double y, bool boxed = false) {
        const double w = m.horizontalAdvance(text);
        if (boxed) {
            p.setPen(Qt::NoPen);
            p.setBrush(colour);
            p.drawRoundedRect(QRectF(x - 3, y - 1, w + 6, m.height() + 2), 2, 2);
            p.setPen(colours().screen);
        } else {
            p.setPen(colour);
        }
        p.drawText(QPointF(x, y + m.ascent()), text);
        x += w + 18;
    };
    if (scope_) {
        for (const TraceRow &r : rows_) {
            const int c = r.bits[0];
            if (!vertical_[c].shown)
                continue;
            const QString name = c == ScopeMath::kChannel ? "M" : QString::number(c + 1);
            put(name, colours().channel[c], top, true);
            x -= 14;
            put(volts_text(vertical_[c].volts_div, unit(c)) + (vertical_[c].ac ? " AC" : "") + (vertical_[c].automatic ? " auto" : ""), colours().channel[c], top);
        }
    } else {
        put(cursor_text(), kDim, top);
    }
    x = left;
    const double second = top + m.height() + 3;
    put("M " + readout_.time, kInk, second);
    put(readout_.trigger,
        readout_.trigger_channel >= 0 && readout_.trigger_channel < 5 ? colours().channel[readout_.trigger_channel] : kInk,
        second);
    put(readout_.state, kDim, second);
    if (display_ != Time)
        put(display_ == Xy ? "X CH1   Y CH2" : "FFT, 10 dB/div", colours().green, second);
    p.restore();
}

// At the right of an oscilloscope's screen: what each channel measures, and its values at the cursors.
void TraceView::draw_measures(QPainter &p, QRectF where) const {
    p.save();
    p.setFont(screen_font(11));
    const QFontMetricsF m(p.font());
    double y = where.top();
    const double reading = cursor_[0].value_or(0);
    for (const TraceRow &r : rows_) {
        const int c = r.bits[0];
        if (!vertical_[c].shown)
            continue;
        const char *u = unit(c);
        QStringList lines;
        lines << (c == ScopeMath::kChannel ? "MATH " + r.name : "CH" + QString::number(c + 1) + " " + r.name);
        if (!empty()) {
            const Measured v = measure(r);
            if (v.hertz > 0)
                lines << hertz_text(v.hertz) + ", " + QString::number(v.duty * 100, 'f', 1) + " %";
            if (v.high - v.low > 2e-3)
                lines << volts_text(v.low, u) + " to " + volts_text(v.high, u) << "p-p " + volts_text(v.high - v.low, u)
                      << "mean " + volts_text(v.mean, u) << "rms " + volts_text(v.rms, u);
            if (display_ == Spectrum) {
                const auto all = peaks(c);
                for (std::size_t i = 0; i < std::min<std::size_t>(all.size(), 3); i++)
                    lines << hertz_text(all[i].hertz) + "  " + QString::number(all[i].decibels, 'f', 1) + " dBV";
            }
            if (display_ == Time)
                lines << volts_text(volts_at(c, reading), u) + (cursor_[0] ? " at A" : " at trigger");
            if (display_ == Time && cursor_[1]) { // and what changed between the cursors
                const double b = volts_at(c, *cursor_[1]), a = volts_at(c, reading);
                lines << volts_text(b, u) + " at B";
                if (cursor_[0])
                    lines << "B − A " + volts_text(b - a, u);
            }
        }
        const double h = m.height() * double(lines.size()) + 8;
        if (y + h > where.bottom())
            break;
        p.setPen(QPen(colours().channel[c], 1));
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(where.left(), y), QPointF(where.left(), y + h - 4));
        for (int i = 0; i < int(lines.size()); i++) {
            p.setPen(i ? kInk : colours().channel[c]);
            p.drawText(QRectF(where.left() + 6, y + i * m.height(), where.width() - 6, m.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       m.elidedText(lines[i], Qt::ElideRight, where.width() - 6));
        }
        y += h + 4;
    }
    if (display_ == Time && (cursor_[0] || cursor_[1])) {
        p.setPen(kDim);
        p.drawText(QRectF(where.left(), where.bottom() - 3 * m.height(), where.width(), 3 * m.height()),
                   Qt::AlignLeft | Qt::AlignBottom | Qt::TextWordWrap, cursor_text());
    }
    p.restore();
}

void TraceView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), colours().screen);
    const QRectF area = plot();
    p.setFont(screen_font(12));

    if (scope_) {
        display_ == Spectrum ? draw_frequencies(p, area) : draw_graticule(p, area);
    } else { // time lines, with the trigger always on one
        const double span = to_ - from_, raw = span / kDivisions;
        const double decade = std::pow(10, std::floor(std::log10(raw) + 1e-9)), m = raw / decade;
        const double step = decade * (m < 1.0001 ? 1 : m < 2.0001 ? 2 : m < 5.0001 ? 5 : 10);
        p.save();
        p.setFont(screen_font(11));
        for (double x = std::ceil(from_ / step - 1e-6) * step; x <= to_ + step * 1e-6; x += step) {
            p.setPen(QPen(colours().graticule, 1, Qt::DotLine));
            p.drawLine(QPointF(x_of(x), area.top()), QPointF(x_of(x), area.bottom()));
            p.setPen(kDim);
            p.drawText(QRectF(x_of(x) - 60, 2, 120, kHead - 4), Qt::AlignCenter,
                       seconds_text(std::abs(x) < step / 1000 ? 0 : x * 1e-12));
        }
        p.restore();
    }
    if (rows_.empty()) {
        p.setPen(kDim);
        p.drawText(area, Qt::AlignCenter, "No channel is connected, or the simulation has not run yet");
        draw_readout(p);
        return;
    }

    if (scope_) {
        if (!empty()) {
            p.save();
            p.setClipRect(area);
            phosphor_.paint(p, [&](QPainter &beam) {
                beam.setFont(p.font());
                draw_traces(beam, area);
            });
            p.restore();
            painted_ = true;
        }
        // Where 0 V of each channel is, at the left edge.
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setFont(screen_font(10, true));
        for (const TraceRow &r : rows_) {
            const int c = r.bits[0];
            if (!vertical_[c].shown || display_ != Time)
                continue;
            const double y = std::clamp(y_of(c, 0), area.top(), area.bottom());
            const QPointF mark[] = {{area.left() - 11, y - 6}, {area.left() + 1, y - 6}, {area.left() + 7, y},
                                    {area.left() + 1, y + 6}, {area.left() - 11, y + 6}};
            p.setPen(Qt::NoPen);
            p.setBrush(colours().channel[c]);
            p.drawPolygon(mark, 5);
            p.setPen(colours().screen);
            p.drawText(QRectF(area.left() - 11, y - 6, 12, 12), Qt::AlignCenter, c == ScopeMath::kChannel ? "M" : QString::number(c + 1));
        }
        // The trigger level, at the right edge.
        if (const int c = readout_.trigger_channel; display_ == Time && c >= 0 && c < 4 && vertical_[c].shown && !std::isnan(readout_.level)) {
            const double y = std::clamp(y_of(c, readout_.level - removed(c)), area.top(), area.bottom());
            const QPointF mark[] = {{area.right() + 8, y - 5}, {area.right() + 1, y}, {area.right() + 8, y + 5}};
            p.setPen(Qt::NoPen);
            p.setBrush(colours().channel[c]);
            p.drawPolygon(mark, 3);
        }
        p.restore();
        draw_measures(p, QRectF(area.right() + 14, area.top(), width() - area.right() - 20, area.height()));
    } else {
        const double height = row_height();
        const double reading = cursor_[0].value_or(0);
        for (std::size_t i = 0; i < rows_.size(); i++) {
            const TraceRow &r = rows_[i];
            const QRectF row(area.left(), area.top() + static_cast<double>(i) * height, area.width(), height);
            const QColor colour = r.colour.isValid() ? r.colour : colours().channel[0];
            if (std::any_of(r.bits.begin(), r.bits.end(), [this](int b) { return selected_.contains(b); }))
                p.fillRect(QRectF(0, row.top(), kGutter - 4, row.height()), colours().graticule);
            const QRectF name(10, row.top(), kGutter - 20, row.height());
            p.setPen(QPen(colours().graticule, 1));
            p.drawLine(QPointF(0, row.bottom()), QPointF(width(), row.bottom()));
            const std::int64_t when = header_.trigger + static_cast<std::int64_t>(reading);
            const Decoded *piece = r.decoder >= 0 ? piece_at(r, when) : nullptr;
            const QString value_text = empty() ? QString() : r.decoder >= 0 ? (piece ? piece->brief : QString()) : text(r, value_at(r, when));
            if (!r.mark.isEmpty()) { // the trigger waits for this one
                p.setPen(colours().amber);
                p.drawText(QRectF(0, row.top(), 11, row.height()), Qt::AlignCenter, r.mark);
            }
            p.setPen(colour);
            const int room = static_cast<int>(name.width()) - p.fontMetrics().horizontalAdvance(value_text) - 8;
            p.drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText((r.group >= 0 && r.bits.size() == 1 ? "  " : "") + r.name, Qt::ElideRight, room));
            p.setPen(kInk);
            p.drawText(name, Qt::AlignVCenter | Qt::AlignRight, value_text);
            if (!empty()) {
                p.save();
                p.setClipRect(area);
                const QRectF inside = row.adjusted(0, 5, 0, -5);
                r.decoder >= 0 ? draw_decoded(p, r, inside) : draw_row(p, r, inside, colour);
                p.restore();
            }
        }
    }

    if (!empty() && display_ == Time) {
        p.setRenderHint(QPainter::Antialiasing);
        if (header_.triggered && from_ <= 0 && to_ >= 0) {
            const double x = x_of(0);
            p.setPen(Qt::NoPen);
            p.setBrush(colours().amber);
            const QPointF mark[] = {{x - 6, area.top() - (scope_ ? 10 : 6)}, {x + 6, area.top() - (scope_ ? 10 : 6)}, {x, area.top() + 1}};
            p.drawPolygon(mark, 3);
        }
        for (int i : {0, 1})
            if (cursor_[i] && *cursor_[i] >= from_ && *cursor_[i] <= to_) {
                const double x = x_of(*cursor_[i]);
                p.setPen(QPen(kInk, 1, i ? Qt::DotLine : Qt::DashLine));
                p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
                p.drawText(QPointF(x + 4, area.top() + 12), i ? "B" : "A");
            }
    }
    draw_readout(p);
}

void TraceView::wheelEvent(QWheelEvent *e) {
    const double steps = e->angleDelta().y() / 120.0;
    if (live_) {
        if (steps)
            Q_EMIT turned(steps > 0 ? -1 : 1);
    } else if (!empty() && display_ == Time) {
        phosphor_.clear();
        const double factor = std::pow(0.8, steps), about = time_of(e->position().x());
        const double whole_from = static_cast<double>(header_.start - header_.trigger);
        const double whole_to = static_cast<double>(header_.end - header_.trigger);
        const double span = std::clamp((to_ - from_) * factor, 1000.0, std::max(whole_to - whole_from, 1000.0));
        from_ = std::clamp(about - (about - from_) * span / (to_ - from_), whole_from, std::max(whole_from, whole_to - span));
        to_ = from_ + span;
        update();
    }
    e->accept();
}

void TraceView::mousePressEvent(QMouseEvent *e) {
    press_ = last_ = e->position();
    panning_ = false;
}

void TraceView::mouseMoveEvent(QMouseEvent *e) {
    if (!(e->buttons() & (Qt::LeftButton | Qt::MiddleButton)) || live_ || empty() || display_ != Time || in_names(press_.x()))
        return;
    if (!panning_ && (e->position() - press_).manhattanLength() < 5)
        return;
    panning_ = true;
    phosphor_.clear();
    const double span = to_ - from_, moved = (e->position().x() - last_.x()) / plot().width() * span;
    last_ = e->position();
    from_ = std::clamp(from_ - moved, static_cast<double>(header_.start - header_.trigger),
                       std::max(static_cast<double>(header_.start - header_.trigger),
                                static_cast<double>(header_.end - header_.trigger) - span));
    to_ = from_ + span;
    update();
}

void TraceView::mouseReleaseEvent(QMouseEvent *e) {
    if (std::exchange(panning_, false))
        return;
    const bool names = in_names(e->position().x()), right = e->button() == Qt::RightButton;
    if (const int i = scope_ ? -1 : row_at(e->position().y()); i >= 0 && (names || right)) {
        const TraceRow &r = rows_[static_cast<std::size_t>(i)];
        if (right) {
            if (std::none_of(r.bits.begin(), r.bits.end(), [this](int b) { return selected_.contains(b); }))
                select({r.bits.begin(), r.bits.end()});
            last_selected_ = i;
            Q_EMIT menu_wanted(i, e->globalPosition().toPoint(), names || empty() ? NAN : time_of(e->position().x()));
            return;
        }
        std::set<int> now;
        if (e->modifiers() & Qt::ControlModifier) {
            now = selected_;
            const bool on = std::any_of(r.bits.begin(), r.bits.end(), [&](int b) { return !now.contains(b); });
            for (int b : r.bits)
                on ? void(now.insert(b)) : void(now.erase(b));
        } else if ((e->modifiers() & Qt::ShiftModifier) && last_selected_ >= 0 && last_selected_ < static_cast<int>(rows_.size())) {
            for (int k = std::min(i, last_selected_); k <= std::max(i, last_selected_); k++)
                now.insert(rows_[static_cast<std::size_t>(k)].bits.begin(), rows_[static_cast<std::size_t>(k)].bits.end());
            select(std::move(now));
            return;
        } else if (r.group >= 0) {
            select({});
            Q_EMIT group_clicked(r.group);
            return;
        } else {
            now.insert(r.bits.begin(), r.bits.end());
        }
        last_selected_ = i;
        select(std::move(now));
        return;
    }
    if (names) {
        select({});
        return;
    }
    if (empty() || display_ != Time || (e->button() != Qt::LeftButton && !right))
        return;
    set_cursor(right || (!scope_ && e->modifiers() & Qt::ShiftModifier), time_of(e->position().x()));
}

void TraceView::set_cursor(int which, double time) {
    cursor_[which] = std::clamp(time, from_, to_);
    update();
    Q_EMIT cursors_moved();
}

double TraceView::row_height() const {
    return std::min(plot().height() / static_cast<double>(std::max<std::size_t>(rows_.size(), 1)), 34.0);
}

int TraceView::row_at(double y) const {
    const double i = (y - plot().top()) / row_height();
    return i >= 0 && i < static_cast<double>(rows_.size()) ? static_cast<int>(i) : -1;
}

void TraceView::mouseDoubleClickEvent(QMouseEvent *e) {
    press_ = last_ = e->position();
    if (in_names(e->position().x()))
        return;
    cursor_[0].reset();
    cursor_[1].reset();
    panning_ = true; // the release sets no cursor
    update();
    Q_EMIT cursors_moved();
}

// ---------------------------------------------------------------- window

namespace {

QString param_of(const std::map<std::string, std::string> &params, const std::string &key, const char *otherwise) {
    const auto it = params.find(key);
    return QString::fromStdString(it == params.end() ? otherwise : it->second);
}

QString number_text(double v) { return QString::number(v, 'g', 6); }

panel::Section *section(const QString &title, QLayout *inside) {
    auto *s = new panel::Section(title);
    inside->setContentsMargins(8, 22, 8, 6);
    s->setLayout(inside);
    return s;
}

} // namespace

RecorderWindow::RecorderWindow(bool scope, const std::map<std::string, std::string> &params)
    : Face(scope ? "THESEUS   DSO-4   FOUR CHANNEL OSCILLOSCOPE" : "THESEUS   LA-32   LOGIC ANALYZER"), scope_(scope),
      view_(new TraceView(scope)) {
    run_ = new panel::Key("RUN/STOP", colours().green);
    run_->setToolTip("Record again and again, or keep what is shown (Space)");
    single_ = new panel::Key("SINGLE", colours().amber);
    single_->setToolTip("Record once, at the next trigger (S)");
    mode_ = new panel::Choice("MODE", {{"AUTO", "auto"}, {"NORMAL", "normal"}});
    mode_->setToolTip("Normal waits for the trigger; auto also records without one");
    before_ = new panel::Choice("PRE-TRIG", {{"10 %", "10"}, {"50 %", "50"}, {"90 %", "90"}});
    before_->setToolTip("Part of the screen before the trigger");
    triggered_ = new panel::Lamp("TRIG'D", colours().green);
    time_ = new panel::Knob("SEC/DIV", scope ? 50 : 38);
    time_->set_steps(time_steps());
    time_->set_text([](double s) { return seconds_text(s) + "/div"; });

    double div = 1e-5;
    parse_number(param_of(params, "time_div", "10u").toStdString(), div);
    time_->set_value(div);
    mode_->set_value(param_of(params, "mode", "auto"));
    before_->set_value(param_of(params, "before", "10"));

    auto *screen = new QVBoxLayout;
    screen->setContentsMargins(0, 0, 0, 0);
    screen->addWidget(view_);
    auto *box = scope ? static_cast<QBoxLayout *>(new QHBoxLayout(this)) : new QVBoxLayout(this);
    box->setContentsMargins(14, 26, 14, 14);
    box->setSpacing(12);
    if (scope) {
        box->addLayout(screen, 1);
        box->addWidget(scope_controls(params));
    } else {
        box->addWidget(analyzer_controls(params));
        box->addLayout(screen, 1);
    }

    connect(run_, &panel::Key::clicked, this, [this] { set_running(!running_); });
    connect(single_, &panel::Key::clicked, this, &RecorderWindow::single);
    connect(time_, &panel::Knob::value_changed, this, [this](double s) {
        Q_EMIT changed("time_div", short_number(s));
        arm();
    });
    connect(mode_, &panel::Choice::chosen, this, [this](const QString &v) {
        Q_EMIT changed("mode", v);
        arm();
    });
    connect(before_, &panel::Choice::chosen, this, [this](const QString &v) {
        Q_EMIT changed("before", v);
        arm();
    });
    connect(view_, &TraceView::cursors_moved, this, &RecorderWindow::update_texts);
    connect(view_, &TraceView::turned, this, [this](int steps) { time_->turn(steps); });
    connect(view_, &TraceView::group_clicked, this, [this](int group) {
        if (!open_.erase(group))
            open_.insert(group);
        update_rows();
    });
    update_texts();
    resize(scope ? QSize(1118, 660) : QSize(1100, 660));
}

QWidget *RecorderWindow::scope_controls(const std::map<std::string, std::string> &params) {
    auto *autoset = new panel::Key("AUTOSET");
    autoset->setToolTip("Sets the scales of the channels and the time base from what they show");
    auto *acquire = new QHBoxLayout;
    acquire->addWidget(run_);
    acquire->addWidget(single_);
    acquire->addWidget(autoset);

    auto *vertical = new QGridLayout;
    vertical->setHorizontalSpacing(4);
    vertical->setVerticalSpacing(2);
    for (int c = 0; c < 4; c++) {
        const std::string n = std::to_string(c + 1);
        Channel x{new panel::Key("CH" + QString::number(c + 1), colours().channel[c]), new panel::Knob("VOLTS/DIV", 34),
                  new panel::Knob("POSITION", 26), new panel::Key("AC", colours().channel[c])};
        x.coupling->setCheckable(true);
        x.coupling->setToolTip("AC coupling: takes the mean voltage away, to see a small signal on a large one");
        x.key->setCheckable(true);
        x.key->setToolTip("Shows or hides channel " + QString::number(c + 1));
        x.volts->set_steps(TraceView::volt_steps());
        x.volts->set_mark(colours().channel[c]);
        x.volts->set_text([](double v) { return volts_text(v) + "/div"; });
        x.position->set_range(-5, 5, 0.04, 0.01);
        x.position->set_text([](double d) { return QString::asprintf("%+.2f div", d); });
        TraceView::Vertical v;
        v.shown = param_of(params, "show_" + n, "true") != "false";
        v.automatic = !parse_number(param_of(params, "volts_div_" + n, "auto").toStdString(), v.volts_div);
        if (!parse_number(param_of(params, "position_" + n, "0").toStdString(), v.position))
            v.position = 0;
        v.ac = param_of(params, "coupling_" + n, "dc") == "ac";
        view_->set_vertical(c, v);
        x.coupling->setChecked(v.ac);
        x.key->setChecked(v.shown);
        x.volts->set_value(v.volts_div);
        x.position->set_value(v.position);
        vertical->addWidget(x.key, 0, c, Qt::AlignHCenter);
        vertical->addWidget(x.volts, 1, c, Qt::AlignHCenter);
        vertical->addWidget(x.position, 2, c, Qt::AlignHCenter);
        vertical->addWidget(new panel::Jack(panel::Jack::Bnc, {}, "CH" + QString::number(c + 1)), 4, c, Qt::AlignHCenter);
        vertical->addWidget(x.coupling, 3, c, Qt::AlignHCenter);
        // Turning a knob of an automatic channel keeps its other scale as it is now.
        auto store = [this, c, n](TraceView::Vertical v) {
            v.automatic = false;
            view_->set_vertical(c, v);
            Q_EMIT changed(QString::fromStdString("volts_div_" + n), short_number(v.volts_div));
            Q_EMIT changed(QString::fromStdString("position_" + n), number_text(v.position));
            update_texts();
        };
        connect(x.key, &panel::Key::toggled, this, [this, c, n](bool on) {
            TraceView::Vertical v = view_->vertical(c);
            v.shown = on;
            view_->set_vertical(c, v);
            Q_EMIT changed(QString::fromStdString("show_" + n), on ? "true" : "false");
        });
        connect(x.coupling, &panel::Key::toggled, this, [this, c, n](bool on) {
            TraceView::Vertical v = view_->vertical(c);
            v.ac = on;
            view_->set_vertical(c, v);
            Q_EMIT changed(QString::fromStdString("coupling_" + n), on ? "ac" : "dc");
            update_verticals();
        });
        connect(x.volts, &panel::Knob::value_changed, this, [this, c, store](double volts) {
            TraceView::Vertical v = view_->vertical(c);
            v.volts_div = volts;
            store(v);
        });
        connect(x.position, &panel::Knob::value_changed, this, [this, c, store](double d) {
            TraceView::Vertical v = view_->vertical(c);
            v.position = d;
            store(v);
        });
        channels_.push_back(x);
    }
    std::vector<panel::Choice::Option> maths{{"OFF", "off"}};
    for (const char *m : {"CH1-CH2", "CH2-CH1", "CH1+CH2", "CH1*CH2", "CH3-CH4", "CH4-CH3", "CH3+CH4", "CH3*CH4", "CH1-CH3", "CH2-CH4"})
        maths.push_back({ScopeMath::parse(m).text(), m});
    math_ = new panel::Choice("MATH", maths, colours().channel[ScopeMath::kChannel]);
    math_->setToolTip("A fifth trace made from two channels. Click for the next one; right click for all of them");
    math_->set_value(param_of(params, "math", "off"));
    math_->set_lamp(colours().channel[ScopeMath::kChannel], math_->value() != "off");
    math_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(math_, &QWidget::customContextMenuRequested, this, [this, maths](QPoint at) {
        QMenu menu;
        for (const auto &o : maths)
            menu.addAction(o.label, this, [this, v = o.value] { math_->set_value(v); });
        menu.exec(math_->mapToGlobal(at));
    });
    connect(math_, &panel::Choice::chosen, this, [this](const QString &v) {
        math_->set_lamp(colours().channel[ScopeMath::kChannel], v != "off");
        Q_EMIT changed("math", v);
        update_rows();
    });

    auto *horizontal = new QHBoxLayout;
    horizontal->addWidget(time_);
    display_ = new panel::Choice("DISPLAY", {{"Y-T", "yt"}, {"X-Y", "xy"}, {"FFT", "fft"}});
    display_->setToolTip("Voltage over time; channel 2 over channel 1; or how strong each frequency is");
    auto *persist = new panel::Choice("PERSIST", {{"OFF", "off"}, {"SHORT", "short"}, {"MEDIUM", "medium"}, {"LONG", "long"}, {"INFINITE", "infinite"}});
    persist->setToolTip("Afterglow: how long earlier records stay on the screen while they fade away");
    auto *look = new QVBoxLayout;
    look->addWidget(before_);
    look->addWidget(display_);
    horizontal->addLayout(look);
    auto *traces = new QVBoxLayout;
    traces->addWidget(math_);
    traces->addWidget(persist);
    horizontal->addLayout(traces);
    const auto show = [this](const QString &v) {
        view_->set_display(v == "xy" ? TraceView::Xy : v == "fft" ? TraceView::Spectrum : TraceView::Time);
    };
    display_->set_value(param_of(params, "display", "yt"));
    show(display_->value());
    persist->set_value(param_of(params, "persist", "short"));
    view_->set_persistence(persist->value());
    connect(display_, &panel::Choice::chosen, this, [this, show](const QString &v) {
        show(v);
        Q_EMIT changed("display", v);
    });
    connect(persist, &panel::Choice::chosen, this, [this](const QString &v) {
        view_->set_persistence(v);
        Q_EMIT changed("persist", v);
    });

    source_ = new panel::Choice("SOURCE", {{"OFF", "none"}, {"CH1", "CH1"}, {"CH2", "CH2"}, {"CH3", "CH3"}, {"CH4", "CH4"}});
    edge_ = new panel::Choice("SLOPE", {{"RISE", "rising"}, {"FALL", "falling"}, {"BOTH", "both"}});
    source_->set_value(param_of(params, "trigger", "CH1"));
    edge_->set_value(param_of(params, "edge", "rising"));
    level_ = new panel::Knob("LEVEL", 38);
    level_->set_range(-1000, 1000, 0.01, 0.001);
    level_->set_text([this](double v) { return level_auto_ ? QString("50 %, ") + volts_text(v) : volts_text(v); });
    if (double v = 0; parse_number(param_of(params, "level", "auto").toStdString(), v)) {
        level_auto_ = false;
        level_->set_value(v);
    }
    auto *half = new panel::Key("SET 50%");
    half->setToolTip("The trigger level follows the middle between the lowest and the highest voltage");
    auto *trigger = new QGridLayout;
    trigger->addWidget(level_, 0, 0, 2, 1, Qt::AlignHCenter);
    trigger->addWidget(source_, 0, 1);
    trigger->addWidget(edge_, 0, 2);
    trigger->addWidget(mode_, 1, 1);
    trigger->addWidget(half, 1, 2);
    trigger->addWidget(triggered_, 2, 0, 1, 3, Qt::AlignHCenter);

    connect(source_, &panel::Choice::chosen, this, [this](const QString &v) {
        Q_EMIT changed("trigger", v);
        update_verticals();
        arm();
    });
    connect(edge_, &panel::Choice::chosen, this, [this](const QString &v) {
        Q_EMIT changed("edge", v);
        arm();
    });
    connect(level_, &panel::Knob::value_changed, this, [this](double v) {
        level_auto_ = false;
        Q_EMIT changed("level", number_text(v));
        arm();
    });
    connect(half, &panel::Key::clicked, this, [this] {
        level_auto_ = true;
        Q_EMIT changed("level", "auto");
        update_verticals();
        arm();
    });
    connect(autoset, &panel::Key::clicked, this, [this] {
        for (int c = 0; c < 4; c++) { // worked out once, then kept
            TraceView::Vertical v = view_->vertical(c);
            v.automatic = true;
            view_->set_vertical(c, v);
        }
        for (int c = 0; c < 4; c++) {
            TraceView::Vertical v = view_->vertical(c);
            v.automatic = false;
            view_->set_vertical(c, v);
            const std::string n = std::to_string(c + 1);
            Q_EMIT changed(QString::fromStdString("volts_div_" + n), short_number(v.volts_div));
            Q_EMIT changed(QString::fromStdString("position_" + n), number_text(v.position));
        }
        for (const TraceRow &r : view_->rows()) // about three periods of the first channel that has some
            if (const double hertz = view_->measure(r).hertz; hertz > 0) {
                time_->set_value(3 / hertz / kDivisions);
                break;
            }
        update_verticals();
    });
    connect(view_, &TraceView::verticals_changed, this, &RecorderWindow::update_verticals);

    auto *column = new QWidget;
    auto *box = new QVBoxLayout(column);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);
    box->addWidget(section("ACQUIRE", acquire));
    box->addWidget(section("VERTICAL", vertical));
    box->addWidget(section("HORIZONTAL AND DISPLAY", horizontal));
    box->addWidget(section("TRIGGER", trigger));
    box->addStretch();
    return column;
}

QWidget *RecorderWindow::analyzer_controls(const std::map<std::string, std::string> &params) {
    auto *acquire = new QHBoxLayout;
    acquire->addWidget(run_);
    acquire->addWidget(single_);
    auto *horizontal = new QHBoxLayout;
    horizontal->addWidget(time_);
    horizontal->addWidget(before_, 0, Qt::AlignVCenter);
    condition_ = new QLineEdit(param_of(params, "trigger", ""));
    condition_->setPlaceholderText("M1=0 MREQ=fall A=0038");
    condition_->setToolTip("Net names with the levels they must have. Single nets: 0, 1, rise, fall or edge.\n"
                           "Buses: hexadecimal, x fits any digit. Press Enter to use it.");
    condition_->setStyleSheet(QString("QLineEdit { background: %1; color: %2; border: 2px solid %3; border-radius: 3px;"
                                      " padding: 4px; font-family: monospace; font-size: 13px; }")
                                  .arg(colours().screen.name(), colours().amber.name(), colours().face_dark.name()));
    groups_ = TraceGroup::parse(param_of(params, "groups", ""));
    decoders_ = Decoder::parse(param_of(params, "decoders", ""));
    for (const QString &one : param_of(params, "colours", "").split(' ', Qt::SkipEmptyParts))
        if (const QColor c(one.section('=', 1)); c.isValid())
            colours_[one.section('=', 0, 0)] = c;
    view_->set_decoders(decoders_);
    connect(view_, &TraceView::menu_wanted, this, [this](int row, QPoint at, double time) {
        QMenu *menu = trace_menu(row, time);
        menu->exec(at);
        menu->deleteLater();
    });
    auto *add_decoder = new panel::Key("DECODE");
    add_decoder->setToolTip("Reads serial, SPI and I2C from the traces");
    connect(add_decoder, &panel::Key::clicked, this, [this, add_decoder] {
        QMenu *menu = decode_menu(-1);
        menu->exec(add_decoder->mapToGlobal(QPoint(0, add_decoder->height())));
        menu->deleteLater();
    });
    auto *analysis = new QHBoxLayout;
    analysis->addWidget(add_decoder);
    auto *trigger = new QHBoxLayout;
    trigger->addWidget(condition_, 1);
    trigger->addWidget(mode_);
    trigger->addWidget(triggered_);
    connect(condition_, &QLineEdit::editingFinished, this, [this] {
        if (!condition_->isModified())
            return;
        condition_->setModified(false);
        Q_EMIT changed("trigger", condition_->text().trimmed());
        update_rows();
        arm();
    });
    auto *row = new QWidget;
    auto *box = new QHBoxLayout(row);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);
    box->addWidget(section("ACQUIRE", acquire));
    box->addWidget(section("HORIZONTAL", horizontal));
    box->addWidget(section("TRIGGER", trigger), 1);
    box->addWidget(section("ANALYSIS", analysis));
    return row;
}

QMenu *RecorderWindow::trace_menu(int row, double time) {
    auto *menu = new QMenu(this);
    const TraceRow r = view_->rows()[static_cast<std::size_t>(row)];
    if (r.decoder >= 0) {
        const int d = r.decoder;
        menu->addAction("Settings...", this, [this, d] { ask_decoder(decoders_[static_cast<std::size_t>(d)].kind, -1, d); });
        const Decoder &one = decoders_[static_cast<std::size_t>(d)];
        const auto name = [this, &one](const char *key) {
            const int c = one.channel(key);
            return c < 0 ? QString() : condition_name({plain(names_[static_cast<std::size_t>(c)]), {c}});
        };
        const QString start = one.kind == "i2c"      ? name("SCL") + "=1 " + name("SDA") + "=fall"
                              : one.kind == "serial" ? name("RX") + (one.option("level") == "inverted" ? "=rise" : "=fall")
                              : one.channel("CS") >= 0 ? name("CS") + "=fall"
                                                       : QString();
        if (!start.isEmpty())
            menu->addAction("Trigger on its start", this, [this, start] { set_trigger(start); });
    } else {
        QMenu *trigger = menu->addMenu("Trigger");
        const auto want = [this, r](const QString &w) { return [this, r, w] { trigger_on(r, w); }; };
        if (r.bits.size() == 1) {
            trigger->addAction("Rising edge", this, want("rise"));
            trigger->addAction("Falling edge", this, want("fall"));
            trigger->addAction("Either edge", this, want("edge"));
            trigger->addSeparator();
            trigger->addAction("While high", this, want("1"));
            trigger->addAction("While low", this, want("0"));
        } else {
            const auto at = view_->trigger() + static_cast<std::int64_t>(std::isnan(time) ? 0 : time);
            const TraceView::Value v = view_->empty() ? TraceView::Value{TraceView::Value::Unknown, 0} : view_->value_at(r, at);
            const QString here = v.kind == TraceView::Value::Known ? view_->text(r, v) : QString();
            if (!here.isEmpty())
                trigger->addAction("Value " + here, this, want(here));
            trigger->addAction("Value...", this, [this, r, here] {
                bool ok;
                const QString v = QInputDialog::getText(this, "Trigger on " + r.name, "Hexadecimal value; x fits any digit:",
                                                        QLineEdit::Normal, here, &ok);
                if (ok)
                    trigger_on(r, v.trimmed());
            });
        }
        trigger->addSeparator();
        trigger->addAction("Not this one", this, want({}));
        trigger->addAction("Clear the trigger", this, [this] { set_trigger({}); });
    }

    QMenu *colour = menu->addMenu("Colour");
    // All selected traces, if this is one of them.
    std::vector<TraceRow> these{r};
    if (r.decoder < 0)
        for (const TraceRow &o : view_->rows())
            if (!o.bits.empty() && o.bits != r.bits && view_->selected().contains(o.bits[0]))
                these.push_back(o);
    const auto paint = [this, these](QColor c) {
        for (const TraceRow &t : these)
            set_colour(t, c);
    };
    for (const TraceColour &c : kTraceColours) {
        QPixmap sample(14, 14);
        sample.fill(QColor(c.value));
        colour->addAction(QIcon(sample), c.name, this, [paint, c] { paint(QColor(c.value)); });
    }
    colour->addSeparator();
    colour->addAction("Other...", this, [this, paint, r] {
        if (const QColor c = QColorDialog::getColor(r.colour, this, "Colour of " + r.name); c.isValid())
            paint(c);
    });
    colour->addAction("The usual one", this, [paint] { paint({}); });

    if (r.decoder >= 0) {
        menu->addAction("Remove decoder", this, [this, d = r.decoder] {
            auto all = decoders_;
            all.erase(all.begin() + d);
            set_decoders(std::move(all));
        });
    } else {
        menu->addSeparator();
        const auto n = view_->selected().size();
        const bool more = these.size() > 1;
        QAction *g = menu->addAction(more ? QString("Group %1 traces...").arg(n) : "Group (select more names with Ctrl or Shift)", this,
                                     [this] { ask_group(); });
        g->setEnabled(more && n > 1);
        if (r.group >= 0)
            menu->addAction(r.bits.size() > 1 ? "Show its bits" : "Show as one value", this, [this, r] { Q_EMIT view_->group_clicked(r.group); });
        if (r.group >= TraceRow::kByHand) {
            const auto at = static_cast<std::size_t>(r.group - TraceRow::kByHand);
            menu->addAction("Reverse its bits", this, [this, at] {
                auto g = groups_[at];
                std::reverse(g.bits.begin(), g.bits.end());
                group(g.bits, g.name);
            });
            menu->addAction("Ungroup", this, [this, r] { ungroup(r.group); });
        }
        menu->addSeparator();
        QMenu *decode = decode_menu(r.bits.size() == 1 ? r.bits[0] : -1);
        decode->setTitle("Decode");
        decode->setParent(menu, decode->windowFlags());
        menu->addMenu(decode);
    }
    if (!std::isnan(time)) {
        menu->addSeparator();
        menu->addAction("Cursor A here", this, [this, time] { view_->set_cursor(0, time); });
        menu->addAction("Cursor B here", this, [this, time] { view_->set_cursor(1, time); });
    }
    return menu;
}

QMenu *RecorderWindow::decode_menu(int channel) {
    auto *menu = new QMenu(this);
    const bool any = std::any_of(names_.begin(), names_.end(), [](const QString &n) { return !n.isEmpty(); });
    for (const QString &kind : Decoder::kinds())
        menu->addAction(Decoder::title(kind) + "...", this, [this, kind, channel] { ask_decoder(kind, channel); })->setEnabled(any);
    if (channel < 0 && !decoders_.empty()) {
        menu->addSeparator();
        menu->addAction("Remove all decoders", this, [this] { set_decoders({}); });
    }
    return menu;
}

void RecorderWindow::trigger_on(const TraceRow &r, const QString &want) {
    const bool edge = want == "rise" || want == "fall" || want == "edge";
    const QString name = condition_name(r), channel = "CH" + QString::number(r.bits.front());
    QStringList words;
    for (const QString &w : condition_->text().split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts)) {
        const QString of = w.section('=', 0, 0), had = w.section('=', 1).toLower();
        const bool same = !of.compare(name, Qt::CaseInsensitive) || (r.bits.size() == 1 && !of.compare(channel, Qt::CaseInsensitive));
        if (!same && !(edge && (had == "rise" || had == "fall" || had == "edge"))) // only one edge is possible
            words << w;
    }
    if (!want.isEmpty())
        words << name + '=' + want;
    set_trigger(words.join(' '));
}

void RecorderWindow::set_colour(const TraceRow &r, QColor c) {
    if (r.decoder >= 0) {
        auto all = decoders_;
        all[static_cast<std::size_t>(r.decoder)].options["colour"] = c.isValid() ? c.name() : QString();
        set_decoders(std::move(all));
        return;
    }
    if (c.isValid())
        colours_[colour_key(r)] = c;
    else
        colours_.erase(colour_key(r));
    QStringList out;
    for (const auto &[key, colour] : colours_)
        out << key + '=' + colour.name();
    Q_EMIT changed("colours", out.join(' '));
    update_rows();
}

void RecorderWindow::group(std::vector<int> channels, const QString &wanted) {
    if (channels.size() < 2)
        return;
    std::vector<TraceGroup> all;
    for (TraceGroup g : groups_) { // a channel is in one group only
        std::erase_if(g.bits, [&](int b) { return std::find(channels.begin(), channels.end(), b) != channels.end(); });
        if (g.bits.size() > 1)
            all.push_back(std::move(g));
    }
    // A name that a condition can use, and that nothing else has.
    QString name = wanted.trimmed().replace(QRegularExpression("[\\s,;=\\[\\]]+"), "_");
    if (name.isEmpty())
        name = "BUS";
    const auto taken = [&](const QString &n) {
        const auto same = [&](const QString &o) { return !o.compare(n, Qt::CaseInsensitive); };
        return std::any_of(names_.begin(), names_.end(), [&](const QString &o) { return same(plain(o)); }) ||
               std::any_of(all.begin(), all.end(), [&](const TraceGroup &g) { return same(g.name); });
    };
    QString unique = name;
    for (int i = 2; taken(unique); i++)
        unique = name + '_' + QString::number(i);
    all.push_back({unique, std::move(channels)});
    groups_ = std::move(all);
    open_.clear();
    view_->select({});
    Q_EMIT changed("groups", TraceGroup::text(groups_));
    update_rows();
    arm();
}

void RecorderWindow::ungroup(int id) {
    const auto at = static_cast<std::size_t>(id - TraceRow::kByHand);
    if (id < TraceRow::kByHand || at >= groups_.size())
        return;
    groups_.erase(groups_.begin() + static_cast<std::ptrdiff_t>(at));
    open_.clear();
    Q_EMIT changed("groups", TraceGroup::text(groups_));
    update_rows();
    arm();
}

// The selected channels become a group. D0 to D7 go by their numbers; others by their channels.
void RecorderWindow::ask_group() {
    std::vector<int> bits(view_->selected().begin(), view_->selected().end());
    std::vector<std::pair<int, int>> order;
    QString name;
    for (int b : bits) {
        const auto m = kNumbered.match(plain(names_[static_cast<std::size_t>(b)]));
        if (!m.hasMatch() || (!order.empty() && m.captured(1) != name))
            break;
        name = m.captured(1);
        order.push_back({m.captured(2).toInt(), b});
    }
    if (order.size() == bits.size()) {
        std::sort(order.begin(), order.end());
        for (std::size_t i = 0; i < bits.size(); i++)
            bits[i] = order[i].second;
    } else {
        name.clear();
    }
    bool ok;
    name = QInputDialog::getText(this, "Group traces",
                                 "Name of the value. " + plain(names_[static_cast<std::size_t>(bits.front())]) + " is its lowest bit, " +
                                     plain(names_[static_cast<std::size_t>(bits.back())]) + " its highest.",
                                 QLineEdit::Normal, name.isEmpty() ? "BUS" : name, &ok);
    if (ok)
        group(std::move(bits), name);
}

void RecorderWindow::set_decoders(std::vector<Decoder> all) {
    decoders_ = std::move(all);
    view_->set_rows({}); // the old ones speak of decoders that may be gone
    view_->set_decoders(decoders_);
    Q_EMIT changed("decoders", Decoder::text(decoders_));
    update_rows();
}

void RecorderWindow::ask_decoder(const QString &kind, int channel, int existing) {
    Decoder d = existing >= 0 ? decoders_[static_cast<std::size_t>(existing)] : Decoder{kind, {}};
    QDialog dialog(this);
    dialog.setWindowTitle(Decoder::title(kind));
    auto *form = new QFormLayout(&dialog);
    std::map<QString, QComboBox *> boxes;
    std::set<int> used;
    // The trace that was clicked goes where its name fits, or to the first field.
    const auto fits = [this](const DecoderField &f, int c) {
        return QRegularExpression(f.names, QRegularExpression::CaseInsensitiveOption).match(names_[static_cast<std::size_t>(c)]).hasMatch();
    };
    QString clicked;
    if (channel >= 0) {
        for (const DecoderField &f : Decoder::fields(kind))
            if (f.channel && clicked.isEmpty() && fits(f, channel))
                clicked = f.key;
        if (clicked.isEmpty())
            clicked = Decoder::fields(kind).front().key;
        used.insert(channel);
    }
    for (const DecoderField &f : Decoder::fields(kind)) {
        auto *box = new QComboBox;
        if (f.channel) {
            if (f.optional)
                box->addItem("none", "");
            int guess = existing >= 0 ? d.channel(f.key) : f.key == clicked ? channel : -1;
            for (int c = 0; c < static_cast<int>(names_.size()); c++) {
                if (names_[static_cast<std::size_t>(c)].isEmpty())
                    continue;
                box->addItem(plain(names_[static_cast<std::size_t>(c)]) + "  (CH" + QString::number(c) + ")", QString::number(c));
                if (existing < 0 && guess < 0 && !used.contains(c) && fits(f, c))
                    guess = c;
            }
            if (guess >= 0) {
                used.insert(guess);
                box->setCurrentIndex(box->findData(QString::number(guess)));
            }
        } else {
            for (const QString &v : f.values)
                box->addItem(v, v);
            box->setEditable(f.free);
            box->setCurrentText(d.option(f.key));
        }
        form->addRow(f.label, box);
        boxes[f.key] = box;
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto read = [&] {
        for (const DecoderField &f : Decoder::fields(kind))
            d.options[f.key] = f.channel ? boxes[f.key]->currentData().toString() : boxes[f.key]->currentText().trimmed().remove(' ');
        double baud = 0;
        const bool rate = kind != "serial" || d.option("baud") == "auto" || (parse_number(d.option("baud").toStdString(), baud) && baud > 0);
        if (baud > 0)
            d.options["baud"] = QString::number(baud, 'f', 0);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(rate && d.complete());
    };
    for (const auto &[key, box] : boxes)
        connect(box, &QComboBox::currentTextChanged, &dialog, read);
    read();
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto all = decoders_;
    if (existing >= 0)
        all[static_cast<std::size_t>(existing)] = d;
    else
        all.push_back(d);
    set_decoders(std::move(all));
}

void RecorderWindow::update_verticals() {
    for (int c = 0; c < int(channels_.size()); c++) {
        const TraceView::Vertical &v = view_->vertical(c);
        const Channel &x = channels_[std::size_t(c)];
        const QSignalBlocker a(x.key), b(x.volts), d(x.position);
        x.key->setChecked(v.shown);
        x.volts->set_value(v.volts_div);
        x.position->set_value(v.position);
    }
    if (source_) { // finer steps for the level of a channel with a finer scale
        const int c = source_->value() == "none" ? -1 : source_->value().back().digitValue() - 1;
        const double div = c >= 0 ? view_->vertical(c).volts_div : 1;
        const QSignalBlocker b(level_);
        level_->set_range(-1000, 1000, div / 25, div / 250);
        if (level_auto_)
            level_->set_value(std::isnan(level()) ? 0 : level());
    }
    update_texts();
}

double RecorderWindow::level() const {
    if (!level_)
        return NAN;
    if (!level_auto_)
        return level_->value();
    const int c = source_->value() == "none" ? -1 : source_->value().back().digitValue() - 1;
    for (const TraceRow &r : view_->rows())
        if (r.bits[0] == c && !view_->empty()) {
            const TraceView::Measured m = view_->measure(r);
            return (m.low + m.high) / 2 + view_->removed(c);
        }
    return NAN;
}

void RecorderWindow::set_time_div(double seconds) { time_->set_value(seconds); }

void RecorderWindow::set_math(const QString &m) {
    if (math_)
        math_->set_value(m);
}

void RecorderWindow::set_display(const QString &d) {
    if (display_)
        display_->set_value(d);
}

void RecorderWindow::set_trigger(const QString &t) {
    if (source_) {
        source_->set_value(t);
        return;
    }
    condition_->setText(t);
    Q_EMIT changed("trigger", t);
    update_rows();
    arm();
}

void RecorderWindow::begin(std::vector<QString> names) {
    names_ = std::move(names);
    powered_ = true;
    paused_ = false;
    running_ = true;
    once_ = false;
    frames_ = 0;
    open_.clear();
    view_->clear();
    update_rows();
    arm();
}

void RecorderWindow::end() {
    powered_ = false;
    update_texts();
}

void RecorderWindow::set_paused(bool on) {
    paused_ = on;
    update_texts();
}

void RecorderWindow::update_rows() {
    std::vector<TraceRow> rows = make_rows(names_, !scope_, open_, groups_);
    if (!scope_) {
        RecorderSettings s;
        parse_trigger(condition_->text(), names_, s, groups_);
        for (TraceRow &r : rows) {
            const int first = r.bits[0];
            const auto own = colours_.find(colour_key(r));
            r.colour = own != colours_.end() ? own->second : QColor(kTraceColours[first % std::size(kTraceColours)].value);
            if (r.bits.size() > 1)
                r.mark = std::any_of(r.bits.begin(), r.bits.end(), [&](int b) { return s.mask >> b & 1 || s.channel == b; }) ? "=" : "";
            else if (s.channel == first)
                r.mark = s.edges == 1 ? "↑" : s.edges == 2 ? "↓" : "↕";
            else if (s.mask >> first & 1)
                r.mark = s.value >> first & 1 ? "1" : "0";
        }
        for (int d = 0; d < static_cast<int>(decoders_.size()); d++) {
            const Decoder &one = decoders_[static_cast<std::size_t>(d)];
            const auto &lines = view_->decoded(d);
            for (int k = 0; k < static_cast<int>(lines.size()); k++) {
                const DecodedLine &line = lines[static_cast<std::size_t>(k)];
                const auto c = static_cast<std::size_t>(line.channel);
                if (rows.empty() || c >= names_.size())
                    continue;
                TraceRow r{one.kind == "serial" ? "UART " + plain(names_[c]) : one.kind == "i2c" ? QString("I2C") : "SPI " + line.name};
                r.decoder = d;
                r.line = k;
                const QColor own(one.option("colour"));
                r.colour = own.isValid() ? own : QColor(kTraceColours[(c + 4) % 6].value);
                rows.push_back(std::move(r));
            }
        }
    }
    if (math_) {
        const ScopeMath m = ScopeMath::parse(math_->value());
        view_->set_math(m);
        auto connected = [&](int c) { return c < static_cast<int>(names_.size()) && !names_[c].isEmpty(); };
        if (m.op && connected(m.a) && connected(m.b))
            rows.push_back({m.text(), {ScopeMath::kChannel}});
    }
    view_->set_rows(std::move(rows));
}

void RecorderWindow::set_running(bool on) {
    running_ = on;
    once_ = false;
    arm();
    update_texts();
}

void RecorderWindow::single() {
    running_ = once_ = true;
    arm();
    update_texts();
}

void RecorderWindow::arm() {
    update_texts();
    request_++; // answers to earlier requests no longer count
    if (!powered_ || !running_ || !isVisible())
        return;
    RecorderSettings s;
    s.request = request_;
    const double window = time_->value() * kDivisions * 1e12;
    s.before = static_cast<std::int64_t>(window * before_->value().toInt() / 100);
    s.after = static_cast<std::int64_t>(window) - s.before;
    for (std::size_t i = 0; i < names_.size(); i++)
        if (!names_[i].isEmpty())
            s.used |= 1u << i;
    if (scope_) {
        const QString source = source_->value();
        s.channel = source == "none" ? -1 : source.back().digitValue() - 1;
        s.edges = edge_->value() == "rising" ? 1 : edge_->value() == "falling" ? 2 : 3;
        if (!level_auto_)
            s.level = level_->value();
    } else if (const QString wrong = parse_trigger(condition_->text(), names_, s, groups_); !wrong.isEmpty()) {
        state_ = wrong;
        update_texts();
        return;
    }
    if (mode_->value() == "auto" && !once_)
        s.timeout = std::max<std::int64_t>(static_cast<std::int64_t>(window), 20 * kMs);
    Q_EMIT send(QByteArray(reinterpret_cast<const char *>(&s), sizeof s));
}

void RecorderWindow::frame(const std::string &b) {
    RecorderHeader h;
    if (!running_ || b.size() < sizeof h)
        return;
    std::memcpy(&h, b.data(), sizeof h);
    if (h.request != request_ || b.size() != sizeof h + h.samples * (scope_ ? sizeof(ScopeSample) : sizeof(RecorderSample)))
        return;
    frames_++;
    if (scope_) {
        std::vector<ScopeSample> s(h.samples);
        std::memcpy(s.data(), b.data() + sizeof h, h.samples * sizeof(ScopeSample));
        view_->show_waves(h, std::move(s));
    } else {
        std::vector<RecorderSample> s(h.samples);
        std::memcpy(s.data(), b.data() + sizeof h, h.samples * sizeof(RecorderSample));
        view_->show_record(h, std::move(s));
    }
    if (once_)
        running_ = once_ = false;
    triggered_->set_on(h.triggered);
    QString note = h.triggered ? "Triggered" : "No trigger";
    if (h.full)
        note += ", memory full after " + seconds_text(static_cast<double>(h.end - h.start) * 1e-12);
    state_ = running_ ? note : note + ", stopped";
    arm();
}

void RecorderWindow::update_texts() {
    run_->set_lamp(running_ ? colours().green : colours().red, true);
    single_->set_lamp(colours().amber, once_);
    view_->set_live(powered_ && !paused_ && running_);
    if (!powered_) {
        state_ = view_->empty() ? "Waits for the simulation" : "Simulation ended";
        triggered_->set_on(false);
    } else if (running_ && (once_ || view_->empty())) {
        state_ = "Waits for the trigger";
    }
    TraceView::Readout r;
    r.time = seconds_text(time_->value());
    r.state = state_;
    if (scope_) {
        const QString source = source_->value();
        r.trigger_channel = source == "none" ? -1 : source.back().digitValue() - 1;
        r.level = level();
        const QString slope = edge_->value() == "rising" ? "↑" : edge_->value() == "falling" ? "↓" : "↕";
        r.trigger = r.trigger_channel < 0 ? "No trigger"
                                          : source + " " + slope + " " + (std::isnan(r.level) ? "50 %" : volts_text(r.level));
    } else {
        r.trigger = condition_->text().trimmed().isEmpty() ? "No trigger condition" : "Trigger " + condition_->text().trimmed();
    }
    view_->set_readout(std::move(r));
}

void RecorderWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Space)
        set_running(!running_);
    else if (e->key() == Qt::Key_S)
        single();
    else
        QWidget::keyPressEvent(e);
}
