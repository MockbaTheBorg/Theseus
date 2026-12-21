// The second MSP430F2132 of the F2132 checks: USCI_B0 as an I2C slave at 48h that answers with each byte it got
// plus one, or, with P1.0 low, USCI_A0 as an SPI slave that answers each byte with that byte plus one, at first A5h.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

static unsigned char kept[2];
static unsigned char count, sent;

__attribute__((interrupt(USCIAB0TX_VECTOR))) void data(void) {
    if (IFG2 & UCB0RXIFG) {
        const unsigned char v = UCB0RXBUF;
        if (count < 2)
            kept[count++] = v;
    }
    if (IFG2 & UCB0TXIFG && IE2 & UCB0TXIE)
        UCB0TXBUF = (unsigned char)(kept[sent++ & 1] + 1);
}
__attribute__((interrupt(USCIAB0RX_VECTOR))) void state(void) {
    if (IFG2 & UCA0RXIFG) {
        UCA0TXBUF = (unsigned char)(UCA0RXBUF + 1);
        return;
    }
    UCB0STAT &= ~(UCSTTIFG | UCSTPIFG);
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 = CALBC1_1MHZ;
    DCOCTL = CALDCO_1MHZ;
    P1REN = BIT0;
    P1OUT = BIT0;
    if (P1IN & BIT0) {
        P3SEL = BIT1 | BIT2;
        UCB0CTL1 = UCSWRST;
        UCB0CTL0 = UCMODE_3 | UCSYNC;
        UCB0I2COA = 0x48;
        UCB0CTL1 &= ~UCSWRST;
        UCB0I2CIE = UCSTTIE | UCSTPIE;
        IE2 |= UCB0RXIE | UCB0TXIE;
    } else {
        P3SEL = BIT0 | BIT4 | BIT5;
        UCA0CTL1 = UCSWRST;
        UCA0CTL0 = UCCKPH | UCMSB | UCSYNC;
        UCA0CTL1 &= ~UCSWRST;
        UCA0TXBUF = 0xa5;
        IE2 |= UCA0RXIE;
    }
    for (;;)
        __bis_SR_register(LPM0_bits | GIE);
}
