// An MSP430F2132 plays a sine wave through a TDA1543: I2S by hand on port 1, BCK at P1.0, WS at P1.1 and DATA
// at P1.2. The left channel gets a sine of 32 steps, the right one the same a quarter turn later. The DCO runs at
// its calibrated 16 MHz. SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

#define BCK BIT0
#define WS BIT1
#define DATA BIT2

// 30000 * sin(2 pi i / 32)
static const int sine[32] = {0,      5853,   11481,  16667,  21213,  24944,  27716,  29424,  30000,  29424,  27716,
                             24944,  21213,  16667,  11481,  5853,   0,      -5853,  -11481, -16667, -21213, -24944,
                             -27716, -29424, -30000, -29424, -27716, -24944, -21213, -16667, -11481, -5853};

// One word, most significant bit first. WS takes its next value with the last bit, as I2S wants.
static void word(unsigned v, unsigned char ws, unsigned char next) {
    for (unsigned m = 0x8000; m; m >>= 1) {
        const unsigned char out = (m == 1 ? next : ws) | ((v & m) ? DATA : 0);
        P1OUT = out; // BCK falls: the new bit goes out
        P1OUT = out | BCK; // and the TDA1543 takes it at the rising edge
    }
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 = CALBC1_16MHZ;
    DCOCTL = CALDCO_16MHZ;
    P1OUT = 0;
    P1DIR = BCK | WS | DATA;
    for (unsigned i = 0;; i = (i + 1) & 31) {
        word((unsigned)sine[i], 0, WS);
        word((unsigned)sine[(i + 8) & 31], WS, 0);
    }
}
