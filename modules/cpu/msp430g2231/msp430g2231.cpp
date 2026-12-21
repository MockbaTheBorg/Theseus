// MSP430G2231: 2K of flash, 128 bytes of RAM, Timer_A2, USI and ADC10, in 14 pins. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../msp430.h"

namespace {

using namespace theseus::msp430;

constexpr const char *kPins[] = {"P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5", "P1.6", "P1.7",
                                 "P2.6", "P2.7", "RST", "TEST", "DVCC", "DVSS"};

constexpr int p1(int b) { return b; }

const Chip kChip = {
    .family = G2, .flash_start = 0xf800, .ram_end = 0x27f, .info_segment = 64,
    .usi = true, .comparator = false, .usart = false, .usci = false, .adc = true, .sel2 = false, .ports = 2,
    .pin = {{0, 1, 2, 3, 4, 5, 6, 7}, {-1, -1, -1, -1, -1, -1, 8, 9}, {-1, -1, -1, -1, -1, -1, -1, -1}},
    .rst = 10, .test = 11, .xin = -1, .xout = -1, .vcc = 12, .gnd = 13,
    .out = {{Aclk, Ta0, Ta1, AdcClk, Smclk, Ta0, Ta1, NoFn}, {NoFn, NoFn, NoFn, NoFn, NoFn, NoFn, Ta1, NoFn}, {}},
    .out2 = {},
    .timer = {{2, p1(0), p1(0), {{p1(1), kAclkIn}, {p1(2), p1(6)}, {kNoPin, kNoPin}}}, {}},
    .adc_in = {p1(0), p1(1), p1(2), p1(3), p1(4), p1(5), p1(6), p1(7)},
    .vref_plus = p1(4), .vref_minus = p1(3),
    .ca_in = {},
    .uca = {kNoPin, kNoPin, kNoPin, kNoPin}, .ucb = {kNoPin, kNoPin, kNoPin, kNoPin},
    .calibrations = 1, .max_mhz = 16,
};

class Chip2231 : public Msp430 {
  public:
    explicit Chip2231(const theseus::Params &p) : Msp430(kChip, p) {}
};

} // namespace

THESEUS_MODULE("msp430g2231", Chip2231, kPins)
