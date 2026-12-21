// Draws breadboards, parts and wires as they look on the bench. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QPainterPath>

#include "board.h"
#include "render.h"

// As in render.h, the painter's unit is a hundredth of a millimetre.
namespace render {

// `scale` is in pixels per unit: details depend on it. The number is shown if it is not 0.
void board(QPainter &, const theseus::Board &, double scale, int number = 0);
void board_part(QPainter &, const theseus::BoardPart &, const theseus::SymbolStore &, const Style &, double scale);
void board_screen(QPainter &, const theseus::BoardPart &, const theseus::ModuleInfo &, const std::string &bytes);
void board_wire(QPainter &, const theseus::BoardWire &, const Style &, std::optional<QColor> level = {},
                const std::vector<int> &lanes = {});

// Flat wires that run along the same line are shown side by side: for each wire, on which lane its segments are.
using Lanes = std::vector<std::vector<int>>;
Lanes wire_lanes(const std::vector<theseus::BoardWire> &);
constexpr double kWireWidth = 140; // 22 AWG with its insulation
QPainterPath wire_path(const theseus::BoardWire &, const std::vector<int> &lanes = {});
QColor wire_colour(const std::string &name);
// Where the lamp of an LED is.
theseus::Point lamp_at(const theseus::BoardPart &, const theseus::SymbolStore &);

} // namespace render
