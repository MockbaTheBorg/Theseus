// Z80 DART: the asynchronous half of the SIO, with ring indicator inputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Timing from the Zilog "Z80 Family Product Specifications Handbook" (1984), pages 96 and 97.
#include "../z80sio.h"

namespace {

const char *const kPins[] = {
    "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "CE", "C/D", "B/A", "M1", "IORQ", "RD", "RESET",
    "CLK", "IEI", "IEO", "INT", "RXDA", "RXCA", "TXDA", "TXCA", "RTSA", "CTSA", "DTRA", "DCDA", "RIA",
    "W/RDYA", "RXDB", "RXTXCB", "TXDB", "RTSB", "CTSB", "DTRB", "DCDB", "RIB", "W/RDYB", "VCC", "GND"};

constexpr theseus::SioTiming kTiming[] = {{"2.5", 400, 160, 240, 240, 50, 230, 340, 200, 400, 400},
                                          {"4", 250, 145, 115, 220, 50, 110, 160, 200, 400, 300},
                                          {"6", 165, 60, 60, 150, 30, 90, 100, 150, 330, 220}};

class Dart : public theseus::Z80Sio {
  public:
    explicit Dart(const theseus::Params &p) : Z80Sio(p, kPins, std::size(kPins), kTiming) {}
};

} // namespace

THESEUS_MODULE("z80-dart", Dart, kPins)
