// The MSP430F1122 with a watch crystal: the DCO is set to 1 MHz by counting its cycles in a period of ACLK, captured
// by Timer_A; then a software UART at 9600 baud, a PWM on TA1, and interrupts on the edges of P2.1.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

#define BIT_TIME (1048576 / 9600)

// TX at P1.5, a bit for each compare of CCR0.
static void put(char c) {
    unsigned frame = (unsigned)c << 1 | 0x200;
    TACCR0 = TAR + 16;
    for (int i = 0; i < 10; i++) {
        while (!(TACCTL0 & CCIFG)) {
        }
        TACCTL0 &= ~CCIFG;
        if (frame & 1)
            P1OUT |= BIT5;
        else
            P1OUT &= ~BIT5;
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
static void number(unsigned v) {
    char b[6];
    int n = 0;
    do
        b[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        put(b[--n]);
}

// SMCLK cycles in eight periods of the crystal: 256 at 1048576 Hz.
static unsigned set_dco(void) {
    unsigned delta = 0, last = 0;
    BCSCTL1 |= DIVA_3;                    // ACLK / 8
    TACCTL2 = CM_1 | CCIS_1 | CAP;        // CCI2B is ACLK
    TACTL = TASSEL_2 | MC_2 | TACLR;
    for (int tries = 0; tries < 400; tries++) {
        while (!(TACCTL2 & CCIFG)) {
        }
        TACCTL2 &= ~CCIFG;
        delta = TACCR2 - last;
        last = TACCR2;
        if (tries < 2)
            continue;
        if (delta >= 255 && delta <= 257)
            break;
        if (delta < 256) {
            if (++DCOCTL == 0 && (BCSCTL1 & 7) < 7)
                BCSCTL1++;
        } else {
            if (DCOCTL-- == 0 && (BCSCTL1 & 7) > 0)
                BCSCTL1--;
        }
    }
    TACCTL2 = 0;
    BCSCTL1 &= ~DIVA_3;
    return delta;
}

static volatile unsigned edges;

__attribute__((interrupt(PORT2_VECTOR))) void port2(void) {
    P2IFG &= ~BIT1;
    edges++;
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    P1OUT = BIT5;
    P1DIR = BIT5;
    const unsigned delta = set_dco();
    TACTL = TASSEL_2 | MC_2 | TACLR;
    text("dco ");
    number(delta);
    text("\r\n");

    // Falling edges of a 100 Hz square wave for 100 ms.
    P2IES = BIT1;
    P2IFG = 0;
    P2IE = BIT1;
    __enable_interrupt();
    __delay_cycles(104858);
    __disable_interrupt();
    text("edges ");
    number(edges);
    text("\r\ndone\r\n");

    // 1024 Hz with a duty of a quarter at P1.6 (TA1).
    TACTL = TASSEL_2 | MC_1 | TACLR;
    TACCR0 = 1023;
    TACCR1 = 256;
    TACCTL1 = OUTMOD_7;
    P1DIR |= BIT6;
    P1SEL |= BIT6;
    for (;;) {
    }
}
