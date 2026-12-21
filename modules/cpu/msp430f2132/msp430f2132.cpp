// MSP430F2132: 8K of flash, 512 bytes of RAM, Timer0_A3, Timer1_A2, USCI_A0 and USCI_B0, ADC10 and Comparator_A+,
// in 28 pins. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../msp430.h"

namespace {

using namespace theseus::msp430;

constexpr const char *kPins[] = {"P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5", "P1.6", "P1.7", "P2.0", "P2.1",
                                 "P2.2", "P2.3", "P2.4", "P2.5", "P2.6", "P2.7", "P3.0", "P3.1", "P3.2", "P3.3",
                                 "P3.4", "P3.5", "P3.6", "P3.7", "RST", "TEST", "DVCC", "DVSS"};

constexpr int p1(int b) { return b; }
constexpr int p2(int b) { return 8 + b; }
constexpr int p3(int b) { return 16 + b; }

// The pin functions and signal connections of the datasheet SLAS578J, tables 14, 15 and 18 to 29.
const Chip kChip = {
    .family = G2, .flash_start = 0xe000, .ram_end = 0x3ff, .info_segment = 64,
    .usi = false, .comparator = true, .usart = false, .usci = true, .adc = true, .sel2 = true, .ports = 3,
    .pin = {{0, 1, 2, 3, 4, 5, 6, 7}, {8, 9, 10, 11, 12, 13, 14, 15}, {16, 17, 18, 19, 20, 21, 22, 23}},
    .rst = 24, .test = 25, .xin = -1, .xout = -1, .vcc = 26, .gnd = 27,
    .out = {{AdcClk, Ta0, Ta1, Ta2, Smclk, Ta0, Ta1, Ta2},
            {Aclk, Smclk, Ta0, Ta1, Ta2, NoFn, NoFn, NoFn},
            {UcaClkBste, UcbSda, UcbScl, UcbClkAste, UcaTx, UcaRx, T1a0, T1a1}},
    .out2 = {{CaOut, NoFn, NoFn, NoFn, NoFn, NoFn, NoFn, NoFn}, {NoFn, NoFn, CaOut, NoFn, NoFn, NoFn, NoFn, NoFn}, {}},
    .timer = {{3, p1(0), p2(1), {{p1(1), p2(2)}, {p1(2), kCaOutIn}, {p1(3), kAclkIn}}},
              {2, p1(0), p2(1), {{p1(1), p3(6)}, {p3(7), kCaOutIn}, {kNoPin, kNoPin}}}},
    .adc_in = {p2(0), p2(1), p2(2), p2(3), p2(4), p3(0), p3(6), p3(7)},
    .vref_plus = p2(4), .vref_minus = p2(3),
    .ca_in = {p2(3), p2(4), p2(0), p2(1), p2(2), p2(5), p2(6), p2(7)},
    .uca = {p3(4), p3(5), p3(0), p3(3)}, .ucb = {p3(1), p3(2), p3(3), p3(0)},
    .calibrations = 4, .max_mhz = 16,
};

class Chip2132 : public Msp430 {
  public:
    explicit Chip2132(const theseus::Params &p) : Msp430(kChip, p) {}
};

} // namespace

THESEUS_MODULE("msp430f2132", Chip2132, kPins)
