// CD4051: analog multiplexer, one of eight. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4051B), at 5 V and faster with VDD; the shortest delays are estimates. C B A connect
// COM to one of Y0..Y7 while INH is low. The signals may swing from VEE up to VDD.
#include "../../ttl/analogmux.h"
#include "theseus/cmos.h"

namespace {

const char *const kPins[] = {"Y0", "Y1", "Y2", "Y3", "Y4", "Y5", "Y6", "Y7", "COM", "A", "B", "C", "INH", "VDD", "VSS", "VEE",
                             "W0", "W1", "W2", "W3", "W4", "W5", "W6", "W7"};

unsigned one_of_eight(unsigned s) { return 1u << s; }

class Chip : public theseus::AnalogMux<theseus::Cd4000> {
  public:
    explicit Chip(const theseus::Params &) : AnalogMux({9, 3, 16, 8, 13, 14, one_of_eight, {150, 450, 900}, {150, 400, 800}}) {}
};

} // namespace

THESEUS_MODULE("cd4051", Chip, kPins)
