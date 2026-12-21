// The analog side of the MSP430F1612: the reference on VREF+, both DAC12s, the ADC12 converting a sequence with
// interrupts and conversions triggered by Timer_A, and the DMA controller copying a block, moving results of the
// ADC12 while the CPU sleeps, and feeding a sine table to DAC12_0. SPDX-License-Identifier: AGPL-3.0-or-later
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
static void number(unsigned v) {
    char b[6];
    int n = 0;
    do
        b[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        put(b[--n]);
}

static const unsigned sine[32] = {2048, 2447, 2831, 3185, 3495, 3750, 3939, 4056, 4095, 4056, 3939,
                                  3750, 3495, 3185, 2831, 2447, 2048, 1649, 1265, 911,  601,  346,
                                  157,  40,   1,    40,   157,  346,  601,  911,  1265, 1649};
static unsigned from[8] = {1, 2, 3, 4, 5, 6, 7, 8}, to[8];
static unsigned samples[16];
static volatile unsigned last;

__attribute__((interrupt(ADC12_VECTOR))) void adc(void) {
    last = ADC12IV;
    ADC12IFG = 0; // ADC12IV leaves the flags of ADC12MEMx set
    __bic_SR_register_on_exit(LPM0_bits);
}

__attribute__((interrupt(DACDMA_VECTOR))) void dma(void) {
    DMA0CTL &= ~DMAIFG;
    __bic_SR_register_on_exit(LPM0_bits);
}

int main(void) {
    WDTCTL = WDTPW | WDTHOLD;
    BCSCTL1 &= ~XT2OFF;
    do {
        IFG1 &= ~OFIFG;
        __delay_cycles(1000);
    } while (IFG1 & OFIFG);
    BCSCTL2 = SELM_2 | SELS; // MCLK and SMCLK: 4 MHz from XT2

    P3SEL = BIT6 | BIT7;
    P3DIR = BIT6;
    ME2 |= UTXE1;
    UCTL1 = CHAR | SWRST;
    UTCTL1 = SSEL1;
    UBR01 = 0xa0;
    UBR11 = 0x01;
    UMCTL1 = 0x5b;
    UCTL1 &= ~SWRST;
    text("hello\r\n");

    // The 2.5 V reference, DAC12_0 at 1x and DAC12_1 at 3x.
    ADC12CTL0 = REF2_5V | REFON | ADC12ON | SHT0_4 | MSC;
    DAC12_0CTL = DAC12IR | DAC12AMP_5;
    DAC12_0DAT = 2048; // 1.25 V
    DAC12_1CTL = DAC12AMP_5;
    DAC12_1DAT = 1000; // 1.831 V

    // A sequence: A0 from AVCC / 2, A6 and A7 (the DACs) with VREF+, the temperature sensor and AVCC / 2.
    P6SEL = BIT0;
    ADC12CTL1 = SHP | CONSEQ_1 | ADC12SSEL_3 | ADC12DIV_1;
    ADC12MCTL0 = INCH_0;
    ADC12MCTL1 = SREF_1 | INCH_6;
    ADC12MCTL2 = SREF_1 | INCH_7;
    ADC12MCTL3 = SREF_1 | INCH_10;
    ADC12MCTL4 = SREF_1 | INCH_11 | EOS;
    ADC12IE = BIT4;
    ADC12CTL0 |= ENC | ADC12SC;
    __bis_SR_register(LPM0_bits | GIE);
    text("adc");
    for (int i = 0; i < 5; i++) {
        put(' ');
        number((&ADC12MEM0)[i]);
    }
    text(" iv ");
    number(last);
    text("\r\n");
    ADC12CTL0 &= ~ENC;
    ADC12IE = 0;

    // A block of 8 words, started by DMAREQ.
    DMA0SA = (unsigned)from;
    DMA0DA = (unsigned)to;
    DMA0SZ = 8;
    DMA0CTL = DMADT_1 | DMASRCINCR_3 | DMADSTINCR_3 | DMAEN;
    DMA0CTL |= DMAREQ;
    unsigned sum = 0;
    for (int i = 0; i < 8; i++)
        sum += to[i] * (i + 1);
    text("block ");
    number(sum);
    put(' ');
    number(DMA0CTL & DMAEN ? 1 : 0);
    text("\r\n");

    // A0 converted at each rising edge of TA1 (10 kHz); the DMA moves 16 results while the CPU sleeps.
    ADC12CTL1 = SHS_1 | SHP | CONSEQ_2 | ADC12SSEL_3;
    ADC12MCTL0 = INCH_0;
    ADC12CTL0 |= ENC;
    DMACTL0 = DMA0TSEL_6;
    DMA0SA = (unsigned)&ADC12MEM0;
    DMA0DA = (unsigned)samples;
    DMA0SZ = 16;
    DMA0CTL = DMADSTINCR_3 | DMAIE | DMAEN;
    TACCR0 = 399;
    TACCR1 = 200;
    TACCTL1 = OUTMOD_7;
    TACTL = TASSEL_2 | MC_1 | TACLR;
    __bis_SR_register(LPM0_bits | GIE);
    TACTL = 0;
    ADC12CTL0 &= ~ENC;
    unsigned low = 4095, high = 0;
    for (int i = 0; i < 16; i++) {
        if (samples[i] < low)
            low = samples[i];
        if (samples[i] > high)
            high = samples[i];
    }
    text("samples ");
    number(low);
    put(' ');
    number(high);
    text("\r\n");

    // A 1 kHz sine from DAC12_0: TACCR0 at 32 kHz moves the next value of the table.
    DMACTL0 = DMA1TSEL_7;
    DMA1SA = (unsigned)sine;
    DMA1DA = (unsigned)&DAC12_0DAT;
    DMA1SZ = 32;
    DMA1CTL = DMADT_4 | DMASRCINCR_3 | DMAEN;
    TACCR0 = 124;
    TACCTL1 = 0;
    TACTL = TASSEL_2 | MC_1 | TACLR;
    text("ready\r\n");
    for (;;)
        __bis_SR_register(LPM0_bits);
}
