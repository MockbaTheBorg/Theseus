// Draws symbols and sheets in KiCad's style. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QPainter>
#include <QPainterPath>

#include "schematic.h"

// All functions expect a painter whose unit is the sheet's: a hundredth of a millimetre.
namespace render {

inline QPointF to_qt(theseus::Point p) { return {double(p.x), double(p.y)}; }
inline QPainterPath path_of(const std::vector<theseus::Point> &points) {
    QPainterPath out(to_qt(points.front()));
    for (theseus::Point p : points)
        out.lineTo(to_qt(p));
    return out;
}

QFont font(double size);

struct Style {
    bool selected = false;
    bool ghost = false; // being placed
    bool texts = true;  // reference and value
    bool pressed = false;
};
void symbol(QPainter &, const theseus::Symbol &, int unit, const theseus::Placement &, const Style &);
void part(QPainter &, const theseus::Part &, const theseus::SymbolStore &, const Style &);
void label(QPainter &, const theseus::Label &, const Style &);
void note(QPainter &, const theseus::Note &, const Style &);
void no_connect(QPainter &, theseus::Point, const Style &);
// A plot on the sheet; `stale`: the circuit has changed since it was computed.
void plot(QPainter &, const theseus::Plot &, const Style &, bool stale);
QColor tint(QColor, const Style &); // in the colour of the selection, or faint for a ghost

void light(QPainter &, theseus::Point, const QString &colour, int brightness); // a lit LED
// What a part with a "display" in its module.json shows; nothing yet: all dark.
void screen(QPainter &, const theseus::Part &, const theseus::ModuleInfo &, const std::string &bytes);
void screen(QPainter &, const QRectF &area, const theseus::Part &, const theseus::ModuleInfo &, const std::string &bytes);
// What a probe or meter shows, in its display or beside it.
void display(QPainter &, const theseus::Part &, const theseus::SymbolStore &, const QString &);
void reading(QPainter &, theseus::Point corner, theseus::Point other, const QString &); // inside this rectangle

// Areas that react to the mouse.
QRectF part_area(const theseus::Part &, const theseus::SymbolStore &);
QRectF label_area(const theseus::Label &);
QRectF note_area(const theseus::Note &);
QRectF plot_area(const theseus::Plot &);

// What is written next to a part: the value of a resistor, the module of a chip.
QString value_text(const theseus::Part &, const theseus::SymbolStore &);

// "4700" becomes "4.7k".
QString engineering(const std::string &value, const std::string &unit = {});

} // namespace render
