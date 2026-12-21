// A voltmeter with an MSP430G2452: RV1 at A4 is shown on an I2C OLED by the USI, in figures and as a bar, and
// sets the brightness of D1 by a PWM of Timer_A at P1.2. The DCO runs at its calibrated 8 MHz.
#include <msp430.h>

#define OLED 0x3c // the SSD1306 of a 128x32 module

// The USI as an I2C master, with SCL and SDA at P1.6 and P1.7.
static void usi_wait(void) {
    while (!(USICTL1 & USIIFG)) {
    }
}
static void i2c_start(void) {
    USISRL = 0x00; // SDA low while SCL is high
    USICTL0 |= USIGE | USIOE;
    USICTL0 &= ~USIGE;
}
static void i2c_send(unsigned char b) {
    USICTL0 |= USIOE;
    USISRL = b;
    USICNT = 8;
    usi_wait();
    USICTL0 &= ~USIOE; // the acknowledgement of the target
    USICNT = 1;
    usi_wait();
}
static void i2c_stop(void) {
    USICTL0 |= USIOE;
    USISRL = 0x00;
    USICNT = 1;
    usi_wait();
    USISRL = 0xff; // SDA high while SCL is high
    USICTL0 |= USIGE;
    USICTL0 &= ~(USIGE | USIOE);
}

// Commands to the SSD1306, each after a control byte with Co set.
static void command(unsigned char c) {
    i2c_start();
    i2c_send(OLED << 1);
    i2c_send(0x80);
    i2c_send(c);
    i2c_stop();
}

// A 5 by 7 font with only the characters that the meter shows, a column a byte.
static const char kChars[] = "0123456789. ELMOPRSTV";
static const unsigned char kFont[][5] = {
    {0x3e, 0x51, 0x49, 0x45, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46},
    {0x21, 0x41, 0x45, 0x4b, 0x31}, {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03}, {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x06, 0x49, 0x49, 0x29, 0x1e}, {0x00, 0x60, 0x60, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00},
    {0x7f, 0x49, 0x49, 0x49, 0x41}, {0x7f, 0x40, 0x40, 0x40, 0x40}, {0x7f, 0x02, 0x0c, 0x02, 0x7f},
    {0x3e, 0x41, 0x41, 0x41, 0x3e}, {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x7f, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7f, 0x01, 0x01}, {0x1f, 0x20, 0x40, 0x20, 0x1f},
};

// Columns 0 to 127 of one page of eight rows, then the bytes of each column.
static void at(unsigned char page) {
    command(0x21); command(0); command(127);
    command(0x22); command(page); command(3);
    i2c_start();
    i2c_send(OLED << 1);
    i2c_send(0x40); // all that follows is data
}
static void text(const char *s) {
    for (; *s; s++) {
        int i = 0;
        while (kChars[i] && kChars[i] != *s)
            i++;
        for (int c = 0; c < 5; c++)
            i2c_send(kChars[i] ? kFont[i][c] : 0);
        i2c_send(0);
    }
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 = CALBC1_8MHZ;
    DCOCTL = CALDCO_8MHZ;

    USICTL0 = USIPE6 | USIPE7 | USIMST | USISWRST;
    USICTL1 = USII2C;
    USICKCTL = USIDIV_5 | USISSEL_2 | USICKPL; // SMCLK / 32: 250 kHz
    USICTL0 &= ~USISWRST;
    USICTL1 &= ~USIIFG;

    static const unsigned char kStart[] = {
        0xae, 0xd5, 0x80, 0xa8, 0x1f, 0xd3, 0x00, 0x40, 0x8d, 0x14, 0x20, 0x00, // off, clock, 32 rows, pump on
        0xa1, 0xc8, 0xda, 0x02, 0x81, 0x8f, 0xd9, 0xf1, 0xdb, 0x40, 0xa4, 0xa6, 0xaf,
    };
    for (unsigned i = 0; i < sizeof kStart; i++)
        command(kStart[i]);
    at(0);
    for (int i = 0; i < 4 * 128; i++) // clear
        i2c_send(0);
    i2c_stop();
    at(0);
    text("MSP430 VOLTMETER");
    i2c_stop();

    ADC10AE0 = BIT4;
    ADC10CTL1 = INCH_4;
    ADC10CTL0 = SREF_0 | ADC10SHT_2 | ADC10ON; // references VCC and VSS

    TACCR0 = 999; // 1 kHz from SMCLK / 8
    TACCTL1 = OUTMOD_7;
    TACTL = TASSEL_2 | ID_3 | MC_1 | TACLR;
    P1DIR |= BIT2;
    P1SEL |= BIT2;

    for (;;) {
        ADC10CTL0 |= ENC | ADC10SC;
        while (ADC10CTL1 & ADC10BUSY) {
        }
        const unsigned v = ADC10MEM;
        TACCR1 = (unsigned)((unsigned long)v * 1000 / 1024);
        const unsigned mv = (unsigned)((unsigned long)v * 3300 / 1023);
        char s[9] = "0.000 V ";
        s[0] = (char)('0' + mv / 1000);
        s[2] = (char)('0' + mv / 100 % 10);
        s[3] = (char)('0' + mv / 10 % 10);
        s[4] = (char)('0' + mv % 10);
        at(2);
        text(s);
        i2c_stop();
        at(3); // a bar as long as the voltage
        for (unsigned c = 0; c < 128; c++)
            i2c_send(c < v / 8 ? 0x3c : 0);
        i2c_stop();
        __delay_cycles(800000);
    }
}
