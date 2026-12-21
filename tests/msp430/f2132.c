// The MSP430F2132 as a master: USCI_A0 as a UART at 9600 baud from the calibrated 1 MHz DCO with oversampling, an
// echo in the receive interrupt, the ADC10 and the comparator on a divider, Timer1_A2 giving out 1 kHz on P3.7, and
// USCI_B0 as an I2C master to a 24C04 and to a second F2132 at 48h, or, with P1.0 low, as an SPI master to that
// second chip. SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

static void put(char c) {
    while (!(IFG2 & UCA0TXIFG)) {
    }
    UCA0TXBUF = c;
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
    put(' ');
    while (n)
        put(b[--n]);
}

static void stop(void) {
    UCB0CTL1 |= UCTXSTP;
    while (UCB0CTL1 & UCTXSTP) {
    }
}
// Bytes to a slave; without a STOP when a read follows. Returns 0, or 1 when the slave did not answer.
static int i2c_write(unsigned char address, const unsigned char *d, int n, int and_stop) {
    UCB0I2CSA = address;
    UCB0CTL1 |= UCTR | UCTXSTT;
    for (int i = 0; i <= n; i++) {
        while (!(IFG2 & UCB0TXIFG))
            if (UCB0STAT & UCNACKIFG) {
                UCB0STAT &= ~UCNACKIFG;
                stop();
                return 1;
            }
        if (i < n)
            UCB0TXBUF = d[i];
    }
    if (and_stop)
        stop();
    return 0;
}
static void i2c_read(unsigned char address, unsigned char *d, int n) {
    UCB0I2CSA = address;
    UCB0CTL1 &= ~UCTR;
    UCB0CTL1 |= UCTXSTT;
    while (UCB0CTL1 & UCTXSTT) {
    }
    for (int i = 0; i < n; i++) {
        if (i == n - 1)
            UCB0CTL1 |= UCTXSTP;
        while (!(IFG2 & UCB0RXIFG)) {
        }
        d[i] = UCB0RXBUF;
    }
    while (UCB0CTL1 & UCTXSTP) {
    }
}

static unsigned char spi(unsigned char v) {
    UCB0TXBUF = v;
    while (!(IFG2 & UCB0RXIFG)) {
    }
    return UCB0RXBUF;
}

__attribute__((interrupt(USCIAB0RX_VECTOR))) void received(void) {
    char c = UCA0RXBUF;
    if (c >= 'a' && c <= 'z')
        c -= 32;
    UCA0TXBUF = c;
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 = CALBC1_1MHZ;
    DCOCTL = CALDCO_1MHZ;
    P1REN = BIT0; // P1.0 chooses the test
    P1OUT = BIT0;

    P3SEL = BIT4 | BIT5;
    UCA0CTL1 = UCSSEL_2 | UCSWRST;
    UCA0BR0 = 6; // 1 MHz / 9600 = 104.17: 16 * 6 + 8
    UCA0BR1 = 0;
    UCA0MCTL = UCBRF_8 | UCOS16;
    UCA0CTL1 &= ~UCSWRST;
    text("hello\r\n");

    ADC10AE0 = BIT0;
    ADC10CTL0 = SREF_0 | ADC10SHT_2 | ADC10ON;
    ADC10CTL1 = INCH_0;
    ADC10CTL0 |= ENC | ADC10SC;
    while (ADC10CTL1 & ADC10BUSY) {
    }
    text("adc");
    number(ADC10MEM);
    ADC10CTL0 = 0;
    CAPD = BIT0;
    CACTL2 = P2CA2; // CA2 is P2.0, against 0.5 VCC
    CACTL1 = CAREF_2 | CAON;
    __delay_cycles(100);
    text("\r\ncomparator");
    number((CACTL2 & CAOUT) != 0);
    CACTL1 = CAREF_1 | CAON; // and against 0.25 VCC
    __delay_cycles(100);
    number((CACTL2 & CAOUT) != 0);
    CACTL1 = 0;
    text("\r\n");

    P3DIR |= BIT7;
    P3SEL |= BIT7;
    TA1CCR0 = 999;
    TA1CCR1 = 250;
    TA1CCTL1 = OUTMOD_7;
    TA1CTL = TASSEL_2 | MC_1 | TACLR;

    unsigned char got[3];
    if (P1IN & BIT0) {
        P3SEL |= BIT1 | BIT2;
        UCB0CTL1 = UCSWRST;
        UCB0CTL0 = UCMST | UCMODE_3 | UCSYNC;
        UCB0CTL1 = UCSSEL_2 | UCSWRST;
        UCB0BR0 = 10; // 100 kHz
        UCB0BR1 = 0;
        UCB0CTL1 &= ~UCSWRST;
        static const unsigned char data[] = {0x10, 42, 43, 44};
        i2c_write(0x50, data, 4, 1);
        __delay_cycles(10000); // the write cycle of the EEPROM
        i2c_write(0x50, data, 1, 0);
        i2c_read(0x50, got, 3);
        text("i2c");
        for (int i = 0; i < 3; i++)
            number(got[i]);
        static const unsigned char two[] = {5, 6};
        i2c_write(0x48, two, 2, 1);
        i2c_read(0x48, got, 2);
        text("\r\nslave");
        number(got[0]);
        number(got[1]);
        text("\r\nnack");
        number(i2c_write(0x30, two, 1, 1));
    } else {
        P3SEL |= BIT1 | BIT2 | BIT3;
        UCB0CTL1 = UCSWRST;
        UCB0CTL0 = UCCKPH | UCMSB | UCMST | UCSYNC;
        UCB0CTL1 = UCSSEL_2 | UCSWRST;
        UCB0BR0 = 32;
        UCB0BR1 = 0;
        UCB0CTL1 &= ~UCSWRST;
        static const unsigned char out[] = {0x11, 0x22, 0x33};
        text("spi");
        for (int i = 0; i < 3; i++) {
            __delay_cycles(300);
            number(spi(out[i]));
        }
    }
    text("\r\nready\r\n");

    IE2 |= UCA0RXIE;
    for (;;)
        __bis_SR_register(LPM0_bits | GIE);
}
