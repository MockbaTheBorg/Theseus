// The copper of a printed circuit board on paper or film in its true size, to etch it at home.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QString>

#include "pcb.h"

class QPainter;
class QWidget;

// Paints the copper of one side in black, with the middle of each hole left open as a mark for the drill, in the units
// of the board. `mirrored`: as seen from the back.
void paint_copper(QPainter &, const theseus::Pcb &, const theseus::SymbolStore &, const theseus::Netlist &sheet,
                  theseus::Layer, bool mirrored);
// One page for each side, on A4, A3 or, for bigger boards, paper of their size. `ink_down`: the ink will lie against
// the copper, as with toner transfer and most films; otherwise it is on the far side of the sheet. Throws if the file
// cannot be written.
void write_copper_pdf(const QString &file, const theseus::Pcb &, const theseus::SymbolStore &, const theseus::Netlist &sheet,
                      bool ink_down);
// Asks which way the ink goes. Nothing when given up.
std::optional<bool> ask_ink_down(QWidget *parent);
