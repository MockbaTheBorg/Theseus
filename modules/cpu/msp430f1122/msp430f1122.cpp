// MSP430F1122: 4K of flash, 256 bytes of RAM, Timer_A3 and ADC10, in 20 pins. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../msp430.h"

namespace {

using namespace theseus::msp430;

constexpr const char *kPins[] = {"P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5", "P1.6", "P1.7", "P2.0", "P2.1",
                                 "P2.2", "P2.3", "P2.4", "P2.5", "XIN", "XOUT", "RST", "TEST", "VCC", "VSS"};

constexpr int p1(int b) { return b; }
constexpr int p2(int b) { return 8 + b; }

const Chip kChip = {
    .family = F1, .flash_start = 0xf000, .ram_end = 0x2ff, .info_segment = 128,
    .usi = false, .comparator = false, .usart = false, .usci = false, .adc = true, .sel2 = false, .ports = 2,
    .pin = {{0, 1, 2, 3, 4, 5, 6, 7}, {8, 9, 10, 11, 12, 13, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1}},
    .rst = 16, .test = 17, .xin = 14, .xout = 15, .vcc = 18, .gnd = 19,
    .out = {{AdcClk, Ta0, Ta1, Ta2, Smclk, Ta0, Ta1, Ta2}, {Aclk, NoFn, Ta0, Ta1, Ta2, NoFn, NoFn, NoFn}, {}},
    .out2 = {},
    .timer = {{3, p1(0), p2(1), {{p1(1), p2(2)}, {p1(2), p2(3)}, {p1(3), kAclkIn}}}, {}},
    .adc_in = {p2(0), p2(1), p2(2), p2(3), p2(4), kNoPin, kNoPin, kNoPin},
    .vref_plus = p2(4), .vref_minus = p2(3),
    .ca_in = {},
    .uca = {kNoPin, kNoPin, kNoPin, kNoPin}, .ucb = {kNoPin, kNoPin, kNoPin, kNoPin},
    .calibrations = 0, .max_mhz = 8,
};

class Chip1122 : public Msp430 {
  public:
    explicit Chip1122(const theseus::Params &p) : Msp430(kChip, p) {}
};

} // namespace

THESEUS_MODULE("msp430f1122", Chip1122, kPins)
