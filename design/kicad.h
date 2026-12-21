// The printed circuit board as a KiCad board file. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>

#include "pcb.h"

namespace theseus {

// Writes a .kicad_pcb in the format of KiCad 7, which later versions read too. Each footprint is written as it
// lies on the board, at an angle of 0 with its pads and outline already turned, so that it is exact whatever
// KiCad does to turned and flipped footprints; updating it from KiCad's library takes the turn away. The nets
// come from the schematic when there is one. Copper planes are written as zones that KiCad fills again.
void write_kicad_pcb(const Pcb &, const SymbolStore &, const Netlist *sheet, const std::filesystem::path &file);

} // namespace theseus
