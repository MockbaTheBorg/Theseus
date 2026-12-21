// The MSP430F1612 running from a 4 MHz crystal on XT2, with a watch crystal on XIN: USART1 as a UART at 9600 baud
// with an echo in its receive interrupt, USART0 looped back to itself, the hardware multiplier, the mirror of the
// RAM, ports 5 and 6, and Timer_B with PWM, its compare latches and an 8-bit counter. SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

static void put(char c) {
    while (!(IFG2 & UTXIFG1)) {
    }
    TXBUF1 = c;
}
static void text(const char *s) {
    while (*s)
        put(*s++);
}
static void number(long v) {
    char b[12];
    int n = 0;
    if (v < 0) {
        put('-');
        v = -v;
    }
    do
        b[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        put(b[--n]);
}

static volatile unsigned overflows;

__attribute__((interrupt(TIMERB1_VECTOR))) void timer_b(void) {
    if (TBIV == TBIV_TBIFG)
        overflows++;
}

__attribute__((interrupt(USART1RX_VECTOR))) void received(void) {
    char c = RXBUF1;
    if (c >= 'a' && c <= 'z')
        c -= 32;
    TXBUF1 = c;
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 &= ~XT2OFF;
    do { // until both crystals run
        IFG1 &= ~OFIFG;
        __delay_cycles(1000);
    } while (IFG1 & OFIFG);
    BCSCTL2 = SELM_2 | SELS; // MCLK and SMCLK from XT2

    P3SEL = BIT4 | BIT5 | BIT6 | BIT7;
    P3DIR = BIT4 | BIT6;
    ME2 |= UTXE1 | URXE1;
    UCTL1 = CHAR | SWRST;
    UTCTL1 = SSEL1; // SMCLK
    UBR01 = 0xa0;   // 4 MHz / 9600 = 416.7
    UBR11 = 0x01;
    UMCTL1 = 0x5b;
    UCTL1 &= ~SWRST;
    text("hello\r\n");

    // USART0, its UTXD0 wired to its URXD0.
    ME1 |= UTXE0 | URXE0;
    UCTL0 = CHAR | SWRST;
    UTCTL0 = SSEL1;
    UBR00 = 0xa0;
    UBR10 = 0x01;
    UMCTL0 = 0x5b;
    UCTL0 &= ~SWRST;
    TXBUF0 = 'U';
    while (!(IFG1 & URXIFG0)) {
    }
    text("u0 ");
    number(RXBUF0);
    text("\r\n");

    MPYS = -3;
    OP2 = 1000;
    text("mpy ");
    number((long)((unsigned long)RESHI << 16 | RESLO));
    put(' ');
    number((int)SUMEXT);
    RESLO = 0;
    RESHI = 0;
    for (int i = 0; i < 3; i++) { // 3 * 1600000000 carries out of 32 bits
        MAC = 40000;
        OP2 = 40000;
    }
    put(' ');
    number(SUMEXT);
    RESLO = 0;
    RESHI = 0;
    MACS = 100;
    OP2 = -7;
    put(' ');
    number((long)((unsigned long)RESHI << 16 | RESLO));
    put(' ');
    number((int)SUMEXT);
    text("\r\n");

    *(volatile unsigned *)0x18fe = 0x1234; // the last word of the mirror
    text("mirror ");
    number(*(volatile unsigned *)0x09fe == 0x1234);
    text("\r\n");

    P5DIR = BIT0;
    P5OUT = BIT0;
    __delay_cycles(10);
    text("p6 ");
    number(P6IN & 1);
    P5OUT = 0;
    __delay_cycles(10);
    put(' ');
    number(P6IN & 1);
    text("\r\n");

    // An 8-bit counter in continuous mode: 64 overflows in 16384 clocks of SMCLK / 1.
    TBCTL = TBSSEL_2 | CNTL_3 | MC_2 | TBCLR | TBIE;
    __enable_interrupt();
    __delay_cycles(16384);
    TBCTL = 0;
    text("tb ");
    number(overflows);
    text("\r\n");

    // PWM at 1 kHz on TB1, 25 % high; the latch takes the new width at the next zero.
    P4SEL = BIT1;
    P4DIR = BIT1;
    TBCCR0 = 3999;
    TBCCTL1 = OUTMOD_7 | CLLD_1;
    TBCCR1 = 1000;
    TBCTL = TBSSEL_2 | MC_1 | TBCLR;
    text("ready\r\n");

    IE2 |= URXIE1;
    for (;;)
        __bis_SR_register(LPM0_bits | GIE);
}
