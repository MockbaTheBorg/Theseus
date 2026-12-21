// MSP430F1612: 55K of flash, 5K of RAM, Timer_A3, Timer_B7, the hardware multiplier, two USARTs, Comparator_A, XT2,
// the ADC12, two DAC12s and the DMA controller, in 64 pins. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../msp430.h"

namespace {

using namespace theseus::msp430;

constexpr const char *kPins[] = {
    "P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5", "P1.6", "P1.7", "P2.0", "P2.1",  "P2.2",   "P2.3", "P2.4",
    "P2.5", "P2.6", "P2.7", "P3.0", "P3.1", "P3.2", "P3.3", "P3.4", "P3.5", "P3.6",  "P3.7",   "P4.0", "P4.1",
    "P4.2", "P4.3", "P4.4", "P4.5", "P4.6", "P4.7", "P5.0", "P5.1", "P5.2", "P5.3",  "P5.4",   "P5.5", "P5.6",
    "P5.7", "P6.0", "P6.1", "P6.2", "P6.3", "P6.4", "P6.5", "P6.6", "P6.7", "XIN",   "XOUT",   "XT2IN", "XT2OUT",
    "RST",  "TCK",  "TMS",  "TDI",  "TDO",  "VREF+", "VEREF+", "VREF-", "DVCC", "AVCC", "DVSS", "AVSS",
    // The inner pins: the reference on VREF+ and the switches of the two DAC12s.
    "REF15", "REF25", "D0B0", "D0B1", "D0B2", "D0B3", "D0B4", "D0B5", "D0B6", "D0B7",
    "D0B8", "D0B9", "D0B10", "D0B11", "D0N0", "D0N1", "D0N2", "D0N3", "D0N4", "D0N5",
    "D0N6", "D0N7", "D0N8", "D0N9", "D0N10", "D0N11", "D0INT", "D0EXT", "D0G1", "D0G3",
    "D0ON", "D0ZERO", "D1B0", "D1B1", "D1B2", "D1B3", "D1B4", "D1B5", "D1B6", "D1B7",
    "D1B8", "D1B9", "D1B10", "D1B11", "D1N0", "D1N1", "D1N2", "D1N3", "D1N4", "D1N5",
    "D1N6", "D1N7", "D1N8", "D1N9", "D1N10", "D1N11", "D1INT", "D1EXT", "D1G1", "D1G3",
    "D1ON", "D1ZERO"};

constexpr int p(int port, int b) { return (port - 1) * 8 + b; }

const Chip kChip = {
    .family = F1, .flash_start = 0x2500, .ram_end = 0x24ff, .info_segment = 128,
    .usi = false, .comparator = true, .usart = true, .usci = false, .adc = false, .sel2 = false, .ports = 6,
    .pin = {{0, 1, 2, 3, 4, 5, 6, 7}, {8, 9, 10, 11, 12, 13, 14, 15}, {16, 17, 18, 19, 20, 21, 22, 23},
            {24, 25, 26, 27, 28, 29, 30, 31}, {32, 33, 34, 35, 36, 37, 38, 39}, {40, 41, 42, 43, 44, 45, 46, 47}},
    .rst = 52, .test = kNoPin, .xin = 48, .xout = 49, .vcc = 60, .gnd = 62,
    .out = {{NoFn, Ta0, Ta1, Ta2, Smclk, Ta0, Ta1, Ta2},
            {Aclk, NoFn, CaOut, Ta1, Ta2, NoFn, AdcClk, Ta0},
            {NoFn, Simo, NoFn, Uclk, Utxd, NoFn, Utxd1, NoFn},
            {Tb0, Tb1, Tb2, Tb3, Tb4, Tb5, Tb6, NoFn},
            {NoFn, Simo1, NoFn, Uclk1, Mclk, Smclk, Aclk, NoFn},
            {}},
    .out2 = {},
    .timer = {{3, p(1, 0), p(2, 1), {{p(1, 1), p(2, 2)}, {p(1, 2), kCaOutIn}, {p(1, 3), kAclkIn}}},
              {7, p(4, 7), kNoPin,
               {{p(4, 0), p(4, 0)}, {p(4, 1), p(4, 1)}, {p(4, 2), p(4, 2)}, {p(4, 3), p(4, 3)}, {p(4, 4), p(4, 4)},
                {p(4, 5), p(4, 5)}, {p(4, 6), kAclkIn}}}},
    .adc_in = {p(6, 0), p(6, 1), p(6, 2), p(6, 3), p(6, 4), p(6, 5), p(6, 6), p(6, 7)},
    .vref_plus = kNoPin, .vref_minus = kNoPin,
    .ca_in = {p(2, 3), p(2, 4), kNoPin, kNoPin, kNoPin, kNoPin, kNoPin, kNoPin},
    .uca = {kNoPin, kNoPin, kNoPin, kNoPin}, .ucb = {kNoPin, kNoPin, kNoPin, kNoPin},
    .calibrations = 0, .max_mhz = 8,
    .ram_start = 0x1100, .mirror = 0x800,
    .vectors = kVectorsF16,
    .usarts = 2, .usart0_sfr1 = true,
    .usart_in = {{p(3, 5), p(3, 2)}, {p(3, 7), p(5, 2)}},
    .timer_b = true,
    .xt2in = 50, .xt2out = 51,
    .multiplier = true,
    .adc12 = true,
    .dac12 = true, .dma = true,
    .avcc = 61, .avss = 63, .vref_out = 57, .veref = 58, .vrefm = 59, .analog_pins = 64,
    .dmae0 = p(2, 6),
};

class Chip1612 : public Msp430 {
  public:
    explicit Chip1612(const theseus::Params &p) : Msp430(kChip, p) {}
};

} // namespace

THESEUS_MODULE("msp430f1612", Chip1612, kPins)
