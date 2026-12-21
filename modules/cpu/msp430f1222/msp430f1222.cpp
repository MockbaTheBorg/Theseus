// MSP430F1222: 4K of flash, 256 bytes of RAM, Timer_A3, ADC10 and USART0, in 28 pins.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../msp430.h"

namespace {

using namespace theseus::msp430;

constexpr const char *kPins[] = {"P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5", "P1.6", "P1.7", "P2.0", "P2.1",
                                 "P2.2", "P2.3", "P2.4", "P2.5", "P3.0", "P3.1", "P3.2", "P3.3", "P3.4", "P3.5",
                                 "P3.6", "P3.7", "XIN", "XOUT", "RST", "TEST", "VCC", "VSS"};

constexpr int p1(int b) { return b; }
constexpr int p2(int b) { return 8 + b; }
constexpr int p3(int b) { return 16 + b; }

const Chip kChip = {
    .family = F1, .flash_start = 0xf000, .ram_end = 0x2ff, .info_segment = 128,
    .usi = false, .comparator = false, .usart = true, .usci = false, .adc = true, .sel2 = false, .ports = 3,
    .pin = {{0, 1, 2, 3, 4, 5, 6, 7}, {8, 9, 10, 11, 12, 13, -1, -1}, {14, 15, 16, 17, 18, 19, 20, 21}},
    .rst = 24, .test = 25, .xin = 22, .xout = 23, .vcc = 26, .gnd = 27,
    .out = {{AdcClk, Ta0, Ta1, Ta2, Smclk, Ta0, Ta1, Ta2},
            {Aclk, NoFn, Ta0, Ta1, Ta2, NoFn, NoFn, NoFn},
            {NoFn, Simo, Somi, Uclk, Utxd, NoFn, NoFn, NoFn}},
    .out2 = {},
    .timer = {{3, p1(0), p2(1), {{p1(1), p2(2)}, {p1(2), p2(3)}, {p1(3), kAclkIn}}}, {}},
    .adc_in = {p2(0), p2(1), p2(2), p2(3), p2(4), p3(0), p3(6), p3(7)},
    .vref_plus = p2(4), .vref_minus = p2(3),
    .ca_in = {},
    .uca = {kNoPin, kNoPin, kNoPin, kNoPin}, .ucb = {kNoPin, kNoPin, kNoPin, kNoPin},
    .calibrations = 0, .max_mhz = 8,
};

class Chip1222 : public Msp430 {
  public:
    explicit Chip1222(const theseus::Params &p) : Msp430(kChip, p) {}
};

} // namespace

THESEUS_MODULE("msp430f1222", Chip1222, kPins)
