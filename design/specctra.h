// Specctra files, the language of outside autorouters. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>

#include "pcb.h"

namespace theseus {

// Writes the board as a Specctra design (.dsn): outline, pads, nets and their classes, rules, and the tracks and
// vias already there. Every part is written where it lies, with its pads as they are on the board.
std::string dsn_text(const Pcb &, const SymbolStore &, const Netlist &sheet);
void write_dsn(const Pcb &, const SymbolStore &, const Netlist &sheet, const std::filesystem::path &file);

// Reads the routes of a Specctra session (.ses), as an autorouter gives them back, into the tracks and vias of the
// board; they take the place of those it had, as the session has them all. Returns the number of nets in it.
int read_ses_text(Pcb &, const std::string &text);
int read_ses(Pcb &, const std::filesystem::path &file);

} // namespace theseus
