// A dialog for the net classes of a printed circuit board. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "pcb.h"

class QWidget;

// Lets the user change the classes of `rules`, offering the nets of the sheet. True when they took the changes.
bool edit_net_classes(QWidget *parent, theseus::Rules &rules, const std::vector<std::string> &nets);
