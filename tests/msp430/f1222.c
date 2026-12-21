// The MSP430F1222 with a watch crystal: the USART as a UART at 9600 baud from ACLK, with its modulation, an echo
// in the receive interrupt, the ADC10 with both references and the temperature sensor, and Timer_A in up mode
// waking the CPU from low power mode 3. SPDX-License-Identifier: AGPL-3.0-or-later
#include <msp430.h>

static void put(char c) {
    while (!(IFG2 & UTXIFG0)) {
    }
    TXBUF0 = c;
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

static unsigned convert(unsigned control0, unsigned channel) {
    ADC10CTL0 = control0 | ADC10SHT_2 | ADC10ON;
    ADC10CTL1 = channel;
    __delay_cycles(30000); // the reference settles
    ADC10CTL0 |= ENC | ADC10SC;
    while (ADC10CTL1 & ADC10BUSY) {
    }
    const unsigned v = ADC10MEM;
    ADC10CTL0 &= ~ENC;
    return v;
}

static volatile unsigned ticks;

__attribute__((interrupt(TIMERA0_VECTOR))) void timer(void) {
    if (++ticks == 4)
        __bic_SR_register_on_exit(LPM3_bits);
}

__attribute__((interrupt(USART0RX_VECTOR))) void received(void) {
    char c = RXBUF0;
    if (c >= 'a' && c <= 'z')
        c -= 32;
    TXBUF0 = c;
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    do { // until the crystal runs
        IFG1 &= ~OFIFG;
        __delay_cycles(1000);
    } while (IFG1 & OFIFG);

    P3SEL = BIT4 | BIT5;
    P3DIR = BIT4; // on the 1xx chips the program sets the direction of UTXD0
    ME2 |= UTXE0 | URXE0;
    UCTL0 = CHAR | SWRST;
    UTCTL0 = SSEL0; // ACLK
    UBR00 = 3;
    UBR10 = 0;
    UMCTL0 = 0x4a; // 32768 / 9600 = 3.41
    UCTL0 &= ~SWRST;
    text("hello\r\n");

    ADC10AE = BIT0;
    text("adc ");
    number(convert(SREF_1 | REFON | REF2_5V, INCH_0));
    put(' ');
    number(convert(SREF_0, INCH_0));
    put(' ');
    number(convert(SREF_1 | REFON, INCH_10));
    text("\r\n");
    ADC10CTL0 = 0;

    TACCR0 = 4095; // 8 Hz
    TACCTL0 = CCIE;
    TACTL = TASSEL_1 | MC_1 | TACLR;
    __bis_SR_register(LPM3_bits | GIE);
    TACTL = 0;
    text("timer ");
    number(ticks);
    text("\r\nready\r\n");

    IE2 |= URXIE0;
    for (;;)
        __bis_SR_register(LPM3_bits | GIE);
}
