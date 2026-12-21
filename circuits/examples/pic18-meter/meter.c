// A voltmeter with a PIC18F4550: RV1 at AN0 is shown on an I2C LCD by the MSSP, sets the brightness of D1 by PWM
// of CCP1 at RC2, and goes out of the EUSART at 115200 baud. The 20 MHz crystal runs the CPU at 48 MHz by the PLL.
#include <stdio.h>
#include <xc.h>

#pragma config PLLDIV = 5, CPUDIV = OSC1_PLL2, FOSC = HSPLL_HS, PWRT = ON, WDT = OFF, LVP = OFF, PBADEN = OFF
#pragma config MCLRE = ON

#define _XTAL_FREQ 48000000
#define LCD 0x27 // the PCF8574 of the backpack: P0 RS, P2 E, P3 backlight, P4 to P7 the data

void putch(char c) {
    while (!TXSTAbits.TRMT)
        continue;
    TXREG = c;
}

// Each step of the MSSP ends with SSPIF.
static void i2c_wait(void) {
    while (!PIR1bits.SSPIF)
        continue;
    PIR1bits.SSPIF = 0;
}
static void i2c_send(unsigned char v) {
    SSPBUF = v;
    i2c_wait();
}
static void i2c_start(unsigned char address) {
    SSPCON2bits.SEN = 1;
    i2c_wait();
    i2c_send((unsigned char)(address << 1));
}
static void i2c_stop(void) {
    SSPCON2bits.PEN = 1;
    i2c_wait();
}

// Four bits with a pulse on E.
static void nibble(unsigned char v, unsigned char rs) {
    const unsigned char out = (unsigned char)((v << 4) | 8 | rs);
    i2c_start(LCD);
    i2c_send(out); // RS before E
    i2c_send(out | 4);
    i2c_send(out);
    i2c_stop();
    __delay_us(50);
}
static void lcd(unsigned char v, unsigned char rs) {
    nibble(v >> 4, rs);
    nibble(v & 15, rs);
}
static void lcd_text(const char *s) {
    while (*s)
        lcd((unsigned char)*s++, 1);
}

void main(void) {
    TXSTA = 0x24; // 8 bits, high speed
    BAUDCON = 0x08; // 16-bit generator: 48 MHz / (4 * 104) = 115385 baud
    SPBRGH = 0;
    SPBRG = 103;
    RCSTA = 0x80;
    TRISB = 0x03; // SDA and SCL belong to the MSSP
    SSPSTAT = 0x80;
    SSPADD = 119; // 100 kHz
    SSPCON1 = 0x28; // I2C master
    __delay_ms(50);
    for (unsigned char i = 0; i < 3; i++) { // into four-bit mode
        nibble(3, 0);
        __delay_ms(5);
    }
    nibble(2, 0);
    lcd(0x28, 0);
    lcd(0x0c, 0);
    lcd(0x01, 0);
    __delay_ms(2);
    lcd_text("PIC18 voltmeter");
    ADCON1 = 0x0e; // AN0 only, references VDD and VSS
    ADCON2 = 0xbe; // right justified, 20 TAD to take the sample, TAD of Fosc/64
    ADCON0 = 0x01;
    PR2 = 255; // 10-bit PWM at 46.9 kHz
    CCP1CON = 0x0c;
    TRISCbits.TRISC2 = 0;
    T2CON = 0x04;
    for (;;) {
        ADCON0bits.GO = 1;
        while (ADCON0bits.GO)
            continue;
        const unsigned v = (unsigned)ADRESH << 8 | ADRESL;
        CCPR1L = (unsigned char)(v >> 2);
        CCP1CON = (unsigned char)(0x0c | (v & 3) << 4);
        const unsigned mv = (unsigned)((unsigned long)v * 5000 / 1024);
        char s[17];
        sprintf(s, "%u.%03u V   ", mv / 1000, mv % 1000);
        lcd(0xc0, 0);
        lcd_text(s);
        printf("%u mV\r\n", mv);
        __delay_ms(100);
    }
}
