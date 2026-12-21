// MSP430G2452: 8K of flash, 256 bytes of RAM, Timer_A3, USI, ADC10 and Comparator_A+, in 20 pins.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../msp430.h"

namespace {

using namespace theseus::msp430;

constexpr const char *kPins[] = {"P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5", "P1.6", "P1.7", "P2.0", "P2.1",
                                 "P2.2", "P2.3", "P2.4", "P2.5", "P2.6", "P2.7", "RST", "TEST", "DVCC", "DVSS"};

constexpr int p1(int b) { return b; }

const Chip kChip = {
    .family = G2, .flash_start = 0xe000, .ram_end = 0x2ff, .info_segment = 64,
    .usi = true, .comparator = true, .usart = false, .usci = false, .adc = true, .sel2 = true, .ports = 2,
    .pin = {{0, 1, 2, 3, 4, 5, 6, 7}, {8, 9, 10, 11, 12, 13, 14, 15}, {-1, -1, -1, -1, -1, -1, -1, -1}},
    .rst = 16, .test = 17, .xin = -1, .xout = -1, .vcc = 18, .gnd = 19,
    .out = {{Aclk, Ta0, Ta1, AdcClk, Smclk, Ta0, Ta1, CaOut}, {NoFn, NoFn, NoFn, NoFn, NoFn, NoFn, Ta1, NoFn}, {}},
    .out2 = {{NoFn, NoFn, NoFn, CaOut, Ta2, NoFn, NoFn, NoFn}, {}, {}},
    .timer = {{3, p1(0), kNoPin, {{p1(1), kAclkIn}, {p1(2), kCaOutIn}, {p1(4), kGndIn}}}, {}},
    .adc_in = {p1(0), p1(1), p1(2), p1(3), p1(4), p1(5), p1(6), p1(7)},
    .vref_plus = p1(4), .vref_minus = p1(3),
    .ca_in = {p1(0), p1(1), p1(2), p1(3), p1(4), p1(5), p1(6), p1(7)},
    .uca = {kNoPin, kNoPin, kNoPin, kNoPin}, .ucb = {kNoPin, kNoPin, kNoPin, kNoPin},
    .calibrations = 4, .max_mhz = 16,
};

class Chip2452 : public Msp430 {
  public:
    explicit Chip2452(const theseus::Params &p) : Msp430(kChip, p) {}
};

} // namespace

THESEUS_MODULE("msp430g2452", Chip2452, kPins)
