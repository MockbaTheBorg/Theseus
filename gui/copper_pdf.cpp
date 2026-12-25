// SPDX-License-Identifier: AGPL-3.0-or-later
#include "copper_pdf.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPainter>
#include <QPdfWriter>
#include <QVBoxLayout>
#include <stdexcept>

#include "render.h"
#include "smooth.h"

using namespace theseus;

void paint_copper(QPainter &p, const Pcb &b, const SymbolStore &store, const Netlist &sheet, Layer side, bool mirrored) {
    p.save();
    if (mirrored) {
        p.translate(b.outline.left + b.outline.right, 0);
        p.scale(-1, 1);
    }
    auto line = [&](Point a, Point c, int width, QColor colour) {
        p.setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap));
        if (a == c)
            p.drawPoint(render::to_qt(a));
        else
            p.drawLine(render::to_qt(a), render::to_qt(c));
    };
    for (const ZoneFill &z : fill_zones(b, store, sheet))
        if (z.layer == side)
            for (const Stroke &s : z.strokes) {
                const QColor colour = s.dark ? Qt::black : Qt::white;
                if (s.box)
                    p.fillRect(QRectF(render::to_qt({s.area.left, s.area.top}), render::to_qt({s.area.right, s.area.bottom})), colour);
                else
                    line(s.a, s.b, s.width, colour);
            }
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const Smooth smooth = smoothed(b, pads, intended_nets(b, store, sheet));
    for (const Track &t : smooth.tracks)
        if (t.layer == side)
            line(t.a, t.b, t.width, Qt::black);
    for (const Bend &x : smooth.bends)
        if (b.tracks[x.track].layer == side)
            p.strokePath(render::path_of(points_of(x)), QPen(Qt::black, b.tracks[x.track].width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const Drop &x : smooth.drops)
        if (x.layer == side)
            p.fillPath(render::path_of(x.outline), Qt::black);
    for (const Via &v : b.vias)
        line(v.at, v.at, v.size, Qt::black);
    for (const PlacedPad &x : pads)
        if (side == Front ? x.front : x.back) {
            const QRectF r(x.at.x - x.width / 2.0, x.at.y - x.height / 2.0, x.width, x.height);
            const double round = x.pad->shape == Pad::Rect ? 0 : std::min(x.width, x.height) / 2.0;
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::black);
            p.drawRoundedRect(r, round, round);
        }
    auto mark = [&](Point at, int drill) { line(at, at, std::min(drill, 50), Qt::white); }; // guides the drill
    for (const PlacedPad &x : pads)
        if (x.pad->drill)
            mark(x.at, x.pad->drill);
    for (const Via &v : b.vias)
        mark(v.at, v.drill);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::black, 10));
    p.drawRect(QRectF(render::to_qt({b.outline.left, b.outline.top}), render::to_qt({b.outline.right, b.outline.bottom})));
    for (const Hole &h : b.holes) // a ring the size of the hole, to drill out
        p.drawEllipse(render::to_qt(h.at), h.drill / 2.0, h.drill / 2.0);
    p.restore();
}

void write_copper_pdf(const QString &file, const Pcb &b, const SymbolStore &store, const Netlist &sheet, bool ink_down) {
    const QSizeF board((b.outline.right - b.outline.left) / 100.0, (b.outline.bottom - b.outline.top) / 100.0); // mm
    const double w = board.width() + 20, h = board.height() + 35; // with a margin and a line of text
    QPageLayout page(QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
    bool fits = false;
    for (const auto size : {QPageSize::A4, QPageSize::A3})
        for (const auto way : {QPageLayout::Portrait, QPageLayout::Landscape})
            if (!fits) {
                page.setPageSize(QPageSize(size));
                page.setOrientation(way);
                const QSizeF full = page.fullRect(QPageLayout::Millimeter).size();
                fits = w <= full.width() && h <= full.height();
            }
    if (!fits) {
        page.setOrientation(QPageLayout::Portrait);
        page.setPageSize(QPageSize(QSizeF(w, h), QPageSize::Millimeter, "Board", QPageSize::ExactMatch));
    }
    QPdfWriter pdf(file);
    pdf.setCreator("Theseus");
    pdf.setResolution(1200);
    pdf.setPageLayout(page);
    QPainter p;
    if (!p.begin(&pdf))
        throw std::runtime_error("cannot write '" + file.toStdString() + "'");
    const QSizeF full = page.fullRect(QPageLayout::Millimeter).size();
    const double unit = 1200 / 2540.0; // dots in a hundredth of a millimetre
    bool first = true;
    for (const Layer side : {Back, Front}) {
        if (side == Front && b.single())
            continue;
        if (!first)
            pdf.newPage();
        first = false;
        p.save();
        p.scale(unit, unit);
        const double left = (full.width() - board.width()) * 50, top = (full.height() - board.height()) * 50;
        QFont font = p.font();
        font.setPixelSize(350);
        p.setFont(font);
        p.setPen(QPen(Qt::black, 20));
        const double y = top + board.height() * 100 + 800;
        const double x0 = full.width() * 50 - 2500;
        p.drawLine(QPointF(x0, y), QPointF(x0 + 5000, y)); // to check the size of the print
        for (double x : {x0, x0 + 5000})
            p.drawLine(QPointF(x, y - 100), QPointF(x, y + 100));
        p.drawText(QRectF(0, y - 550, full.width() * 100, 450), Qt::AlignCenter,
                   QString(side == Front ? "Front" : "Back") + " copper, print at 100%: this line is 50 mm long");
        p.translate(left - b.outline.left, top - b.outline.top);
        // Turned over, ink lying on the copper shows the board from the other side.
        paint_copper(p, b, store, sheet, side, ink_down == (side == Front));
        p.restore();
    }
    if (!p.end())
        throw std::runtime_error("cannot write '" + file.toStdString() + "'");
}

std::optional<bool> ask_ink_down(QWidget *parent) {
    QDialog d(parent);
    d.setWindowTitle("Copper to print");
    auto *layout = new QVBoxLayout(&d);
    auto *text = new QLabel("The copper is printed in black and in its true size, one page for each side. Print it at 100%, "
                            "and measure the line below the board.");
    text->setWordWrap(true);
    layout->addWidget(text);
    auto *down = new QCheckBox("The ink lies against the copper");
    down->setChecked(true);
    down->setToolTip("As with toner transfer, and with film whose printed side touches the board. Otherwise the page is "
                     "mirrored, for film with its printed side up.");
    layout->addWidget(down);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    layout->addWidget(buttons);
    if (d.exec() != QDialog::Accepted)
        return std::nullopt;
    return down->isChecked();
}
