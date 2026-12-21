// The checksums as an MSP430G2452 finds them, sent at 38400 baud by a software UART on Timer_A, from the DCO at its
// calibrated 16 MHz. Then the flash controller, the watchdog as an interval timer, low power mode 3 with the VLO,
// and a PWM on TA0.1. SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

#include "../check/check.h"

#define BIT_TIME (16000000 / 38400)

// P1.2 is TX: the start and data bits leave at each compare of CCR0, so the timing does not depend on the code.
static void put(char c) {
    unsigned frame = (unsigned)c << 1 | 0x200; // start bit, 8 data bits, stop bit
    TACCR0 = TAR + 16;
    for (int i = 0; i < 10; i++) {
        while (!(TACCTL0 & CCIFG)) {
        }
        TACCTL0 &= ~CCIFG;
        if (frame & 1)
            P1OUT |= BIT2;
        else
            P1OUT &= ~BIT2;
        frame >>= 1;
        TACCR0 += BIT_TIME;
    }
    while (!(TACCTL0 & CCIFG)) {
    }
    TACCTL0 &= ~CCIFG;
}
static void text(const char *s) {
    while (*s)
        put(*s++);
}
static void hex(unsigned long v) {
    for (int i = 28; i >= 0; i -= 4)
        put("0123456789abcdef"[(v >> i) & 15]);
}
static void number(unsigned v) {
    char b[6];
    int n = 0;
    do
        b[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        put(b[--n]);
}
static void line(const char *name, unsigned long v) {
    text(name);
    put(' ');
    hex(v);
    text("\r\n");
}

static volatile unsigned ticks;

__attribute__((interrupt(WDT_VECTOR))) void watchdog(void) {
    ticks++;
    if (ticks == 4)
        __bic_SR_register_on_exit(LPM3_bits);
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 = CALBC1_16MHZ;
    DCOCTL = CALDCO_16MHZ;
    P1OUT = BIT2;
    P1DIR = BIT2;
    TACTL = TASSEL_2 | MC_2 | TACLR; // SMCLK, continuous

    line("8", test8(1));
    line("16", test16(2));
    line("32", test32(3));
    line("small", test_small(4));

    // Flash: erase segment D of the information memory and write a byte.
    char *const d = (char *)0x1000;
    FCTL2 = FWKEY | FSSEL_1 | 39; // MCLK / 40 = 400 kHz
    FCTL3 = FWKEY;
    FCTL1 = FWKEY | ERASE;
    *d = 0;
    FCTL1 = FWKEY | WRT;
    d[3] = 42;
    FCTL1 = FWKEY;
    FCTL3 = FWKEY | LOCK;
    text("flash ");
    number((unsigned char)d[0]);
    put(' ');
    number((unsigned char)d[3]);
    text("\r\n");

    // The watchdog as an interval timer on ACLK from the VLO: 12 kHz / 512 = 23 Hz. Sleep until four ticks.
    BCSCTL3 = LFXT1S_2;
    WDTCTL = WDT_ADLY_16; // ACLK / 512
    IE1 |= WDTIE;
    __bis_SR_register(LPM3_bits | GIE);
    WDTCTL = WDTPW | WDTHOLD;
    text("ticks ");
    number(ticks);
    text(" done\r\n");

    // A PWM of 1 kHz with a duty of a quarter at P1.6 (TA0.1).
    TACTL = TASSEL_2 | MC_1 | TACLR;
    TACCR0 = 15999;
    TACCR1 = 4000;
    TACCTL1 = OUTMOD_7;
    P1DIR |= BIT6;
    P1SEL |= BIT6;
    for (;;) {
    }
}
