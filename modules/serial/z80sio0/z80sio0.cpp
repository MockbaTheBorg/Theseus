// Z80 SIO/0: RxCB and TxCB share a pin. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../z80sio.h"

namespace {

const char *const kPins[] = {
    "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "CE", "C/D", "B/A", "M1", "IORQ", "RD", "RESET",
    "CLK", "IEI", "IEO", "INT", "RXDA", "RXCA", "TXDA", "TXCA", "RTSA", "CTSA", "DTRA", "DCDA", "SYNCA",
    "W/RDYA", "RXDB", "RXTXCB", "TXDB", "RTSB", "CTSB", "DTRB", "DCDB", "SYNCB", "W/RDYB", "VCC", "GND"};

class Sio0 : public theseus::Z80Sio {
  public:
    explicit Sio0(const theseus::Params &p) : Z80Sio(p, kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("z80-sio0", Sio0, kPins)
