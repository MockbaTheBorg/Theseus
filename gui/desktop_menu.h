// The entry of Theseus in the menu of a Linux desktop. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Theseus runs from the folder it was extracted into, without an installer. This writes the menu entries of its
// programs, their icons and the type of .theseus files into the data folder of the user (~/.local/share), with the
// place of the programs as it is now, and takes them away again.
#pragma once

#include <QString>

namespace desktop_menu {

bool available();      // Linux only
bool present();        // the entry is there, for the programs of this folder
QString add();         // empty, or what went wrong
QString remove();

} // namespace desktop_menu
