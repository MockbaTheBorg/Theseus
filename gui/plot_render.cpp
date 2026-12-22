// Plots on the sheet: a frame with a graph or a table. SPDX-License-Identifier: AGPL-3.0-or-later
#include <QFontMetricsF>
#include <algorithm>
#include <cmath>

#include "render.h"
#include "theme.h"

using namespace theseus;

namespace render {

namespace {

constexpr double kSize = 127;       // of the text
constexpr double kLine = kSize * 1.6;
constexpr double kPad = 100;

QString q(const std::string &s) { return QString::fromStdString(s); }

// "1.00 kHz" becomes "1 kHz", for the axes.
QString tick_text(double v, const std::string &unit) {
    QString s = q(si_text(v, unit));
    const qsizetype space = s.indexOf(' ');
    QString number = space < 0 ? s : s.left(space);
    if (number.contains('.')) {
        while (number.endsWith('0'))
            number.chop(1);
        if (number.endsWith('.'))
            number.chop(1);
    }
    return space < 0 ? number : number + s.mid(space);
}

// Round steps of 1, 2 or 5 times a power of ten, about `count` of them between a and b.
std::vector<double> ticks(double a, double b, int count) {
    std::vector<double> out;
    if (!(b > a))
        return out;
    const double rough = (b - a) / count, power = std::pow(10, std::floor(std::log10(rough)));
    double step = power;
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * power >= rough) {
            step = m * power;
            break;
        }
    for (double v = std::ceil(a / step - 1e-9) * step; v <= b + step * 1e-9; v += step)
        out.push_back(std::abs(v) < step * 1e-9 ? 0 : v);
    return out;
}

struct Range {
    double low = INFINITY, high = -INFINITY;
    void add(double v) {
        if (std::isfinite(v))
            low = std::min(low, v), high = std::max(high, v);
    }
    void widen() { // never empty, and with a little room
        if (!(high >= low))
            low = 0, high = 1;
        if (high - low < 1e-12 + 1e-9 * std::abs(high))
            low -= 0.5 + std::abs(low) * 0.1, high += 0.5 + std::abs(high) * 0.1;
        const double room = (high - low) * 0.05;
        low -= room, high += room;
    }
};

QColor trace_colour(std::size_t i) {
    static const char *const names[] = {"plot_1", "plot_2", "plot_3", "plot_4", "plot_5", "plot_6"};
    return Theme::current()[names[i % 6]];
}

void graph(QPainter &p, const PlotResult &r, QRectF area, double fade) {
    const Theme &t = Theme::current();
    const bool right = std::any_of(r.traces.begin(), r.traces.end(), [](const Trace &x) { return x.right; });
    Range x, left, other;
    for (const Trace &tr : r.traces) {
        for (double v : tr.x)
            if (!r.log_x || v > 0)
                x.add(r.log_x ? std::log10(v) : v);
        for (double v : tr.y)
            (tr.right ? other : left).add(v);
    }
    if (!(x.high > x.low))
        x.widen();
    left.widen();
    other.widen();
    const QFontMetricsF metrics(font(kSize));
    // Room for the numbers on the axes, also for half of the last one at the bottom.
    area.adjust(metrics.horizontalAdvance("−00.0 mV") + kPad, kPad,
                right ? -metrics.horizontalAdvance("−000 °") - kPad : -metrics.horizontalAdvance("100 kHz") / 2 - kPad,
                -kLine - kPad);
    if (area.width() < 300 || area.height() < 300)
        return;
    auto at_x = [&](double v) {
        const double u = r.log_x ? std::log10(v) : v;
        return area.left() + (u - x.low) / (x.high - x.low) * area.width();
    };
    auto at_y = [&](double v, const Range &range) {
        return area.bottom() - (v - range.low) / (range.high - range.low) * area.height();
    };
    p.setFont(font(kSize));
    QColor dim = t["text_dim"];
    // The grid, and the numbers on the axes.
    QColor grid = t["grid"];
    p.setPen(QPen(grid, 6));
    std::vector<std::pair<double, QString>> xs;
    if (r.log_x) {
        for (double e = std::ceil(x.low - 1e-9); e <= x.high + 1e-9; e++)
            xs.emplace_back(std::pow(10, e), tick_text(std::pow(10, e), r.x_unit));
        if (xs.size() > 8) // too many decades: every other one
            for (std::size_t i = xs.size(); i-- > 0;)
                if (i % 2)
                    xs.erase(xs.begin() + static_cast<std::ptrdiff_t>(i));
    } else {
        for (double v : ticks(x.low, x.high, std::max(2, int(area.width() / 900))))
            xs.emplace_back(v, tick_text(v, r.x_unit));
    }
    for (const auto &[v, text] : xs) {
        const double px = at_x(v);
        p.setPen(QPen(grid, 6));
        p.drawLine(QPointF(px, area.top()), QPointF(px, area.bottom()));
        p.setPen(dim);
        p.drawText(QRectF(px - 600, area.bottom() + 20, 1200, kLine), Qt::AlignHCenter | Qt::AlignTop, text);
    }
    const int rows = std::max(2, int(area.height() / 450));
    for (double v : ticks(left.low, left.high, rows)) {
        const double py = at_y(v, left);
        p.setPen(QPen(grid, v == 0 ? 12 : 6));
        p.drawLine(QPointF(area.left(), py), QPointF(area.right(), py));
        p.setPen(dim);
        p.drawText(QRectF(area.left() - 1600 - 40, py - kLine / 2, 1600, kLine), Qt::AlignRight | Qt::AlignVCenter,
                   tick_text(v, r.y_unit));
    }
    if (right)
        for (double v : ticks(other.low, other.high, rows))
            p.drawText(QRectF(area.right() + 40, at_y(v, other) - kLine / 2, 1600, kLine), Qt::AlignLeft | Qt::AlignVCenter,
                       tick_text(v, r.right_unit));
    p.setPen(QPen(dim, 8));
    p.setBrush(Qt::NoBrush);
    p.drawRect(area);

    // The traces: the phase dashed, in the colour of its gain.
    std::size_t colour = 0;
    p.save();
    p.setClipRect(area.adjusted(-10, -10, 10, 10), Qt::IntersectClip);
    for (std::size_t i = 0; i < r.traces.size(); i++) {
        const Trace &tr = r.traces[i];
        if (tr.right && i > 0 && !r.traces[i - 1].right)
            colour--; // the phase of the trace before it
        QColor c = trace_colour(colour++);
        c.setAlphaF(static_cast<float>(c.alphaF() * fade));
        p.setPen(QPen(c, tr.right ? 10 : 16, tr.right ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath path;
        bool open = false;
        for (std::size_t k = 0; k < tr.x.size() && k < tr.y.size(); k++) {
            if (!std::isfinite(tr.y[k]) || (r.log_x && !(tr.x[k] > 0))) {
                open = false;
                continue;
            }
            const QPointF pt(at_x(tr.x[k]), at_y(tr.y[k], tr.right ? other : left));
            open ? path.lineTo(pt) : path.moveTo(pt);
            open = true;
        }
        p.drawPath(path);
    }
    p.restore();

    // Names of the traces, in their colours, at the top right inside.
    double y = area.top() + 30;
    colour = 0;
    for (std::size_t i = 0; i < r.traces.size(); i++) {
        const Trace &tr = r.traces[i];
        if (tr.right) {
            if (i > 0 && !r.traces[i - 1].right)
                colour--;
            colour++;
            continue;
        }
        if (r.traces.size() < 2)
            break;
        p.setPen(trace_colour(colour++));
        p.drawText(QRectF(area.right() - 3000 - 60, y, 3000, kLine), Qt::AlignRight | Qt::AlignTop, q(tr.name));
        y += kLine;
    }
}

} // namespace

QRectF plot_area(const Plot &plot) {
    return {double(plot.at.x), double(plot.at.y), double(plot.width), double(plot.height)};
}

void plot(QPainter &p, const Plot &plot, const Style &style, bool stale) {
    const Theme &t = Theme::current();
    const PlotResult &r = plot.result;
    const QRectF frame = plot_area(plot);
    p.save();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(tint(t["note"], style), style.selected ? 24 : 12));
    p.drawRoundedRect(frame, 60, 60);
    p.setClipRect(frame.adjusted(-30, -30, 30, 30), Qt::IntersectClip);
    p.setFont(font(kSize * 1.2));

    QString title = q(plot.setting("title"));
    if (title.isEmpty()) {
        const std::string kind = plot.kind;
        title = kind == "ac"       ? "Frequency response: " + q(plot.setting("output")) + " from " + q(plot.setting("source"))
                : kind == "dc"     ? "DC sweep: " + q(plot.setting("output")) + " against " + q(plot.setting("source"))
                : kind == "point"  ? QString("At rest")
                : kind == "curves" ? "Curves of " + q(plot.setting("part"))
                                   : q(kind);
    }
    QRectF inside = frame.adjusted(kPad, kPad * 0.6, -kPad, -kPad * 0.6);
    p.setPen(tint(t["note"], style));
    p.drawText(QRectF(inside.left(), inside.top(), inside.width(), kLine * 1.2), Qt::AlignLeft | Qt::AlignVCenter, title);
    inside.setTop(inside.top() + kLine * 1.3);
    p.setFont(font(kSize));
    if (stale && !r.made_from.empty()) {
        p.setPen(t["warning"]);
        p.drawText(QRectF(inside.left(), frame.top() + kPad * 0.6, inside.width(), kLine * 1.2), Qt::AlignRight | Qt::AlignVCenter,
                   "out of date: F9");
    }
    if (style.ghost) {
        p.restore();
        return;
    }
    if (r.made_from.empty()) {
        p.setPen(t["text_dim"]);
        p.drawText(inside, Qt::AlignCenter, "Press F9 to compute");
    } else if (!r.error.empty()) {
        p.setPen(t["error"]);
        p.drawText(inside, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, q(r.error));
    } else if (!r.rows.empty()) {
        const QFontMetricsF metrics(font(kSize));
        double name = 0;
        for (const auto &[n, v] : r.rows)
            name = std::max(name, metrics.horizontalAdvance(q(n)));
        double y = inside.top();
        for (const auto &[n, v] : r.rows) {
            p.setPen(t["value"]);
            p.drawText(QRectF(inside.left(), y, name, kLine), Qt::AlignLeft | Qt::AlignVCenter, q(n));
            p.setPen(stale ? t["text_dim"] : t["text"]);
            p.drawText(QRectF(inside.left() + name + 150, y, inside.width() - name - 150, kLine), Qt::AlignLeft | Qt::AlignVCenter, q(v));
            y += kLine;
        }
    } else {
        QRectF area = inside;
        area.setBottom(area.bottom() - kLine * static_cast<double>(r.marks.size()));
        graph(p, r, area, stale ? 0.35 : 1);
        p.setPen(stale ? t["text_dim"] : t["value"]);
        double y = area.bottom();
        for (const std::string &m : r.marks) {
            p.drawText(QRectF(inside.left(), y, inside.width(), kLine), Qt::AlignLeft | Qt::AlignVCenter, q(m));
            y += kLine;
        }
    }
    p.restore();
}

} // namespace render
