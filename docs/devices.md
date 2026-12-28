# Devices

Parts that Theseus simulates, each a module in `modules/`. Details of what each chip does and does not
simulate are in the [manual](manual.md).

- 8080A with its 8224 clock generator and 8228 system controller, 8085A, Z80, W65C02S, 6507, MC68000, 80C31, 80C32, 87C51, AT89C52, AT89S52, AT89C51RC2, PIC16F873, 16F873A, 16F84A, ATmega328P, ATmega8515(L), PIC18F4550/PIC18LF4550, MSP430G2231, MSP430G2452, MSP430F1122, MSP430F1222, MSP430F2132 and MSP430F1612
- Z80 SIO, DART, PIO and CTC, 68B50, 8251A, MC68681 DUART, TL16C550 UART, 8253, 82C54, 82C55, 8257 DMA controller, 8275 CRT controller, 8212 I/O port, 6532 RAM, I/O and timer, DS1287, DS12C887 and DS1302 clocks, WD37C65 floppy disk controller and a 3.5" floppy drive, CompactFlash card, SD card in SPI mode (SDHC or SDSC)
- 2114, 62256, 628128, AS6C4008; 2364 mask ROM; 2708 (8708), 2716, 2732, 2764, 27128, 27C256, 27C512, 28C256; flash 28F020, 29C010, 29EE010, 29F010, 29C51002, 39SF010, 39SF040, 49F002
- dynamic 4164, 41256, HM50256 and M511000; serial EEPROMs 24C04, M24256 and 93C46
- 7400, 7404, 7406, 7407, 7408, 7414, 7430, 7474, 7486, 7492, 74198; 74LS00, 02, 03, 04, 05, 08, 10, 11, 14, 20, 21, 27, 30, 38, 47, 74, 76, 85, 86, 90, 93, 112, 123, 125, 126, 132, 139, 145, 151, 153, 157, 161, 163, 164, 165, 173, 174, 175, 181, 191, 193, 194, 240, 244, 245, 257, 266, 273, 280, 283, 365, 368, 373, 374, 393, 573, 670 and others; 74ALS139; 74HC00, 14, 138, 139, 165, 541, 573, 574, 595, 688, 4051, 4052, 4053, 4094; 74HCU04; 8T90
- CD4001, CD4007, CD4008, CD4011, CD4013, CD4015, CD4017, CD4020, CD4024, CD4027, CD4029, CD4030, CD4035, CD4040,
  CD4046, CD4049, CD4050, CD4051, CD4053, CD4060, CD4066, CD4069, CD4070, CD4071, CD4081, CD4093, CD4094,
  CD40106, CD4510, CD4511, CD4512, CD4515, CD4518, CD4538, CD4543, MC14521; 74C00, 74C30, 74C923 keyboard encoder
- analog switches MT8806, ADG411 and MP7512; AQV257 and Teledyne 643-1 solid state relays; reed relays for 5 and 12 V, W172DIP-141 changeover reed relay, TQ2-5V signal relay with two changeover contacts
- amplifiers: LM741, MC1458, LM348, LM358, LM324, LM2904, LM833, TL052, TL072, TL082, LF353, NJM4560, LT1013, LT1078, TLC271 with its bias pin, TLC272,
  TLC1078, TLC2201, TLE2227, OP270, TCA0372; HA-5002 buffer; LM386, TDA2822M
- comparators: LM339, LP339, TLC339, LM393, TLC393, TLC3702; timers NE555, LM556 and NE558; LTC1043
- 7805, 7809, 7812, 7905, 7912, LM317, LM338, TL431, MC34063, TL499, MAX660, MAX665, 78ST105, UCC3581
- ISO102 isolation amplifier, SN76477 sound generator, MC14489 LED driver, DAC1600 pulse width outputs, TDA1543 I2S DAC
- MAX232 and MAX202 RS-232 drivers and receivers with their charge pump, TIR1000 IrDA encoder and decoder, NVT2008 level translator, 75C189 line receiver, MC10116 ECL line receivers, MC10125 ECL-to-TTL translators, MC10531 (MC10131) ECL D flip-flops, 26S12 and DS8836 for buses, DM2504 successive approximation register
- 2N3904, 2N3906, BC547, BC557, PN2222A, 2N3055, 2N7000, BS250, IRF540N, P3NK60ZFP, 2N2646, ULN2003, ULN2004, 75452 peripheral driver
- 2C184E, the logic array of the Sinclair ZX81; TIA, the video and sound chip of the Atari 2600
- GAL16V8, programmed from its JEDEC file; EPM7064S (PLCC-44) and EPM7128S (PLCC-84), as subcircuits with the pins of the real chips
- crystals, and oscillator modules in rectangular and square cans
- for boards only, as the simulation leaves it out: DS1210 nonvolatile controller; pin headers, jumpers, DE-9 and barrel jack connectors
- 7-segment displays: one or four digits of 14 mm with common anode or cathode, three or four digits of 9 mm, the HDSP-5721 with two directly driven digits, the HDSP-B05G 18:88 clock display, and the SA32-11SRWA
- RGB LEDs: WS2812B, which glows in the colour it was sent, and plain ones with four legs and a common anode or cathode
- LCDs: characters from 8x2 to 40x2 with HD44780, 128x64 dots with KS0108, 84x48 dots of the Nokia 5110
- 1.8 inch colour TFT board of 128x160 dots with the ST7735S and an SD card slot, which plugs into two protoboards
- Bare two-digit 7-segment LCD glass for static drive: segments darken with the RMS voltage, DC is reported; it plugs across two protoboards
- black and white monitor for composite video, and a colour monitor with separate luminance and colour inputs
- cassette player, with a WAV file or a program of the ZX81 as its tape
- bus keeper, which stands for the capacitance of a bus that a circuit counts on
- loudspeaker and piezo disc, which play through the computer
- diodes (1N4148, 1N4001, 1N4007, 1N5817), DB102 bridge, zener, LED, PC817, PS2561, TCET1102, 4N26, TIL111, CNY17-3, 6N137, resistors, capacitors, inductors, potentiometers, toggle, changeover and rotary switches, buttons, rotary encoders with and without a button
- serial terminal, 4-channel oscilloscope, 32-channel logic analyzer, logic probe, voltmeter, ammeter,
  signal generator, two channel function generator, bench supply
