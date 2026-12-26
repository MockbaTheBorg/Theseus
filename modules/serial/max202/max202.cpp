// MAX202: see rs232_pump.h. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../rs232_pump.h"

using namespace theseus;
THESEUS_MODULE("max202", rs232::Rs232Pump<2200 * kNs>, rs232::kRs232Pins)
