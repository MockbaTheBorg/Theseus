// The MSP430G2231 at its calibrated 1 MHz: the USI as an I2C master that writes a 24C04 EEPROM and reads it back,
// the ADC10 with its data transfer controller, and a software UART at 9600 baud on Timer_A.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

// TX at P1.1 (TA0), a bit for each compare of CCR0.
static void put(char c) {
    unsigned frame = (unsigned)c << 1 | 0x200;
    TACCR0 = TAR + 16;
    for (int i = 0; i < 10; i++) {
        while (!(TACCTL0 & CCIFG)) {
        }
        TACCTL0 &= ~CCIFG;
        if (frame & 1)
            P1OUT |= BIT1;
        else
            P1OUT &= ~BIT1;
        frame >>= 1;
        TACCR0 += 104;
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

static void wait(void) {
    while (!(USICTL1 & USIIFG)) {
    }
}
static void start(void) {
    USISRL = 0x00; // SDA low while SCL is high
    USICTL0 |= USIGE | USIOE;
    USICTL0 &= ~USIGE;
}
static void repeated_start(void) {
    USICTL0 |= USIOE;
    USISRL = 0xff;
    USICNT = 1;
    wait();
    start();
}
static void stop(void) {
    USICTL0 |= USIOE;
    USISRL = 0x00;
    USICNT = 1;
    wait();
    USISRL = 0xff; // SDA high while SCL is high
    USICTL0 |= USIGE;
    USICTL0 &= ~(USIGE | USIOE);
}
// Sends a byte; returns 1 when the target answers with ACK.
static int send(unsigned char b) {
    USICTL0 |= USIOE;
    USISRL = b;
    USICNT = 8;
    wait();
    USICTL0 &= ~USIOE;
    USICNT = 1;
    wait();
    return !(USISRL & 1);
}
static unsigned char receive(int last) {
    USICTL0 &= ~USIOE;
    USICNT = 8;
    wait();
    const unsigned char b = USISRL;
    USICTL0 |= USIOE;
    USISRL = last ? 0xff : 0x00;
    USICNT = 1;
    wait();
    return b;
}

static unsigned samples[4];

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 = CALBC1_1MHZ;
    DCOCTL = CALDCO_1MHZ;
    P1OUT = BIT1;
    P1DIR = BIT1;
    TACTL = TASSEL_2 | MC_2 | TACLR;
    text("hello\r\n");

    USICTL0 = USIPE6 | USIPE7 | USIMST | USISWRST;
    USICTL1 = USII2C;
    USICKCTL = USIDIV_2 | USISSEL_2 | USICKPL; // SMCLK / 4: 250 kHz
    USICTL0 &= ~USISWRST;
    USICTL1 &= ~USIIFG;

    start();
    int acks = send(0xa0) + send(3);
    acks += send(42) + send(43);
    stop();
    __delay_cycles(6000); // the EEPROM writes
    start();
    acks += send(0xa0) + send(3);
    repeated_start();
    acks += send(0xa1);
    const unsigned char a = receive(0), b = receive(1);
    stop();
    start();
    const int absent = send(0xa8); // no target at 54h
    stop();
    text("i2c ");
    number(acks);
    put(' ');
    number(a);
    put(' ');
    number(b);
    put(' ');
    number(absent);
    text("\r\n");

    // Four conversions of A4 into RAM, one after another.
    ADC10AE0 = BIT4;
    ADC10CTL1 = INCH_4 | CONSEQ_2;
    ADC10CTL0 = SREF_0 | ADC10SHT_2 | MSC | ADC10ON;
    ADC10DTC1 = 4;
    ADC10SA = (unsigned)samples;
    ADC10CTL0 |= ENC | ADC10SC;
    while (!(ADC10CTL0 & ADC10IFG)) {
    }
    ADC10CTL0 &= ~ENC;
    text("adc");
    for (int i = 0; i < 4; i++) {
        put(' ');
        number(samples[i]);
    }
    text("\r\ndone\r\n");
    for (;;) {
    }
}
