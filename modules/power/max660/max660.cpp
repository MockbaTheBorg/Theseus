// The MAX660 charge pump: see charge_pump.h. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../charge_pump.h"

using theseus::ChargePump, theseus::kPumpPins;
THESEUS_MODULE("max660", ChargePump, kPumpPins)
