#!/usr/bin/env python3
"""Draws the symbols of parts that KiCad's libraries do not have, in KiCad's own format.

usage: draw_symbols.py [--force] [NAME...]

Boxes are described by their sides. "~{X}" draws a bar over X, a leading "o" in the shape a bubble and ">" a
clock. An empty string leaves a gap. The pin numbers come from module.json, which also checks that no pin is
missing. Other programs can open the files; KiCad's symbol editor included. A symbol made or edited by hand
is left alone unless --force is given (see symbol_files.py).
"""
import json
import re
import sys

from symbol_files import may_write, shared, take_force

FORCE = take_force(sys.argv)
from pathlib import Path

MODULES = Path(__file__).resolve().parent.parent / "modules"
FONT = "(effects (font (size 1.27 1.27)))"
SHAPES = {"": "line", "o": "inverted", ">": "clock", "o>": "inverted_clock"}



def flash(address_lines, more):
    right = [f"D{i}" for i in range(8)]
    controls = ["~{CE}", "~{OE}", "~{WE}"] + more
    gap = [""] * (address_lines - len(right) - len(controls))
    return ("memory", [f"A{i}" for i in range(address_lines)], right + gap + controls, ["VCC"], ["GND"], 8)


CLOCK = ("parallel", ["AD0", "AD1", "AD2", "AD3", "AD4", "AD5", "AD6", "AD7", "", "~{CS}", "AS", "DS", "R/~{W}"],
         ["~{IRQ}", "SQW", "", "", "", "", "", "", "", "", "", "MOT", "~{RESET}"], ["VCC"], ["GND"], 8)

PUMP = ("power", ["CAP+", "", "CAP-", "", "OSC", "FC", "LV"], ["OUT"], ["V+"], ["GND"], 6)


def dram(address_lines):
    return ("memory", [f"A{i}" for i in range(address_lines)] + ["", "D"],
            ["Q", "", "", "", "~{RAS}", "~{CAS}", "~{W}"] + (["", "NC"] if address_lines != 9 else []), ["VCC"], ["VSS"], 6)


SEGMENTS = [*"abcdefg", "DP"]
DIGIT = ("displays", SEGMENTS, ["COM1", "", "", "", "", "", "", "COM2"], [], [], 10)
DIGITS4 = ("displays", SEGMENTS, ["DIG1", "", "DIG2", "", "DIG3", "", "DIG4"], [], [], 16)

# name: folder, left, right, top, bottom, width in steps of 2.54 mm. A pin is "NAME" or "NAME|shape".
BOXES = {
    "ula2c184e": ("programmable", ["A14", "A15", "", *(f"D{i}" for i in range(8)), "", "~{RD}", "~{WR}", "~{MREQ}",
                                   "~{IORQ}", "~{M1}", "~{HALT}", "", "OSC", "~{USA}", "TAPE"],
                  [*(f"A{i}" for i in range(9)), "", "~{ROMCS}", "~{RAMCS}", "~{NMI}", "CLK", "VIDEO", "",
                   *(f"KBD{i}" for i in range(5))], ["VCC"], ["GND"], 12),
    "cassette_player": ("storage", [], ["OUT"], [], ["GND"], 6),
    "bus_keeper": ("primitives", [f"D{i}" for i in range(8)], [], [], [], 6),
    "rom2364": ("memory", [f"A{i}" for i in range(13)], [*(f"D{i}" for i in range(8)), "", "", "", "", "~{CS}"],
                ["VCC"], ["GND"], 8),
    "msp430f1612": ("cpu", ["RST|o", "", "XIN", "XOUT", "XT2IN", "XT2OUT", "", "TCK", "TMS", "TDI", "TDO", "", "VREF+",
                            "VEREF+", "VREF-", ""] + [f"P6.{i}" for i in range(8)] + [""] + [f"P5.{i}" for i in range(8)],
                    [f"P{p}.{i}" if i < 8 else "" for p in range(1, 5) for i in range(9)][:-1],
                    ["DVCC", "AVCC"], ["DVSS", "AVSS"], 16),
    "cd4024": ("cmos", ["CLK|o>", "", "RESET"], [f"Q{i}" for i in range(1, 8)], ["VDD"], ["VSS"], 6),
    "cd4094": ("cmos", ["DATA", "CP|>", "STROBE", "", "OE"], [f"Q{i}" for i in range(8)] + ["", "QS1", "QS2"],
               ["VDD"], ["VSS"], 8),
    "cd4511": ("cmos", ["A", "B", "C", "D", "", "LE", "BI|o", "LT|o"], list("abcdefg"), ["VDD"], ["VSS"], 6),
    "74ls164": ("ttl", ["A", "B", "", "CLK|>", "CLR|o"], ["QA", "QB", "QC", "QD", "QE", "QF", "QG", "QH"], ["VCC"], ["GND"], 6),
    "74hc4094": ("ttl", ["DATA", "CP|>", "STROBE", "", "OE"], [f"Q{i}" for i in range(8)] + ["", "QS1", "QS2"],
                 ["VCC"], ["GND"], 8),
    "mc10116": ("analog", ["AIN", "AINN", "", "BIN", "BINN", "", "CIN", "CINN", "", "VBB"],
                ["AOUT", "AOUTN", "", "BOUT", "BOUTN", "", "COUT", "COUTN"], ["VCC1", "VCC2"], ["VEE"], 8),
    "mc10125": ("analog", ["AIN", "AINN", "", "BIN", "BINN", "", "CIN", "CINN", "", "DIN", "DINN", "", "VBB"],
                ["AOUT", "", "", "BOUT", "", "", "COUT", "", "", "DOUT"], ["VCC"], ["GND", "VEE"], 8),
    "mc10531": ("analog", ["D1", "CE1", "S1", "R1", "", "CC", "", "D2", "CE2", "S2", "R2"],
                ["Q1", "Q1N", "", "", "", "", "", "Q2", "Q2N"], ["VCC1", "VCC2"], ["VEE"], 8),
    "tda1543": ("sound", ["BCK", "WS", "DATA"], ["AOL", "AOR", "", "VREF"], ["VDD"], ["GND"], 6),
    "ucc3581": ("power", ["VC", "DCMIN", "ISEN", "", "SYNC", "EN", "", "RT1", "RT2", "CT", "SS"],
                ["OUT", "", "GT", "", "REF"], ["VDD"], ["GND"], 8),
    "cd4008": ("cmos", ["A1", "A2", "A3", "A4", "", "B1", "B2", "B3", "B4", "", "CIN"],
               ["S1", "S2", "S3", "S4", "", "", "", "", "", "", "COUT"], ["VDD"], ["VSS"], 6),
    "cd4035": ("cmos", ["J", "~{K}", "", "D1", "D2", "D3", "D4", "", "P/~{S}", "CLK|>", "T/~{C}", "RESET"],
               ["Q1", "Q2", "Q3", "Q4"], ["VDD"], ["VSS"], 6),
    "cd4515": ("cmos", ["D1", "D2", "D3", "D4", "", "STROBE", "", "INHIBIT"],
               [f"S{i}|o" for i in range(16)], ["VDD"], ["VSS"], 8),
    "mc14521": ("cmos", ["IN1", "OUT1", "", "IN2", "OUT2", "", "VDD'", "VSS'", "", "RESET"],
                [f"Q{i}" for i in range(18, 25)], ["VDD"], ["VSS"], 8),
    "sram2114": ("memory", [f"A{i}" for i in range(10)], ["D0", "D1", "D2", "D3", "", "", "", "", "~{CS}", "~{WE}"],
                 ["VCC"], ["GND"], 6),
    "flash39sf010": flash(17, []),
    "flash39sf040": flash(19, []),
    "flash29f010": flash(17, []),
    "flash29c010": flash(17, []),
    "flash29ee010": flash(17, []),
    "flash49f002": flash(18, ["~{RESET}"]),
    "flash29c51002": flash(18, []),
    "flash28f020": flash(18, ["VPP"]),
    "sa32": DIGIT,
    "digit_anode": DIGIT,
    "digit_cathode": DIGIT,
    "digits4_anode": DIGITS4,
    "digits4_cathode": DIGITS4,
    "digits4_cathode_9mm": DIGITS4,
    "digits3_cathode_9mm": ("displays", SEGMENTS, ["DIG1", "", "DIG2", "", "DIG3", "", "", "NC"], [], [], 14),
    "lcd_static_2digit": ("displays", [f"{s}1" for s in SEGMENTS] + ["", "COM1"], [f"{s}2" for s in SEGMENTS] + ["", "COM2"], [], [], 12),
    "hdsp_5721": ("displays", [f"{s}1" for s in SEGMENTS] + ["", "CA1"], [f"{s}2" for s in SEGMENTS] + ["", "CA2"], [], [], 12),
    "lcd_character": ("displays", ["RS", "R/~{W}", "E", "", *(f"D{i}" for i in range(8))], ["VO", "", "", "", "", "", "", "", "", "LEDA", "LEDK"],
                      ["VDD"], ["VSS"], 16),
    "lcd_128x64": ("displays", ["~{RST}", "D/~{I}", "R/~{W}", "E", "CS1", "CS2", "", *(f"D{i}" for i in range(8))],
                   ["VO", "VEE", "", "", "", "", "", "", "", "", "", "", "", "LEDA", "LEDK"], ["VDD"], ["VSS"], 16),
    "lcd_i2c": ("displays", ["", "", "", "SDA", "", "SCL", "", "", "", "", ""], [], ["VCC"], ["GND"], 16),
    "oled_128x32": ("displays", ["", "SDA", "", "SCL", ""], [], ["VCC"], ["GND"], 14),
    "tft_st7735": ("displays", ["~{CS}", "~{RESET}", "A0", "SDA", "SCK", "", "LED", "", "", "", "", "", "", "~{SD_CS}", "SD_MOSI", "SD_MISO", "SD_SCK"], [], ["VCC"], ["GND"], 22),
    "sd_card": ("storage", ["~{CS}", "DI", "CLK", "", "DO"], ["DAT1", "DAT2"], ["VDD"], ["VSS1", "VSS2"], 12),
    "lcd_5110": ("displays", ["~{RST}", "~{CE}", "D/~{C}", "DIN", "CLK", "", "BL"], [], ["VCC"], ["GND"], 14),
    "dram4164": dram(8),
    "dram41256": dram(9),
    "hm50256": dram(9),
    "m511000": dram(10),
    "mt8806": ("analog", ["X0", "X1", "X2", "X3", "", "AX0", "AX1", "AY0", "AY1", "AY2", "", "DATA", "STROBE", "CS", "RESET"],
               [f"Y{i}" for i in range(8)], ["VDD"], ["VSS", "VEE"], 8),
    "mp7512": ("analog", ["S1", "S2", "", "S3", "S4", "", "A1", "A2"], ["OUT1", "", "", "OUT2", "", "NC5", "NC6", "NC8"],
               ["VDD"], ["GND", "VSS"], 6),
    "iso102": ("analog", ["VIN", "GADJ", "", "REF1", "OFS", "OADJ", "", "VCC1", "VEE1", "COM1"],
               ["VOUT", "", "C1", "C2", "", "REF2", "DCOM", "VCC2", "VEE2", "COM2"], [], [], 10),
    "sn76477": ("analog", ["SLFR", "SLFC", "", "VCOR", "VCOC", "EXTVCO", "PITCH", "VCOSEL", "", "NRES", "NCLK", "NFR", "NFC", "",
                           "INHIBIT"],
                ["OUT", "FB", "AMP", "", "ATTACK", "DECAY", "ADC", "", "OSR", "OSC", "", "ENV1", "ENV2", "", "MIXA", "MIXB", "MIXC"],
                ["VCC", "VREG"], ["GND"], 10),
    "aqv257": ("opto", ["A", "", "K", "", "NC"], ["D1", "", "S", "", "D2"], [], [], 6),
    "tir1000": ("serial", ["16XCLK|>", "RESET", "", "U_TXD", "U_RXD"], ["IR_TXD", "", "IR_RXD"], ["VCC"], ["GND"], 8),
    "nvt2008": ("analog", [f"A{i}" for i in range(1, 9)], [f"B{i}" for i in range(1, 9)], ["VREFA", "VREFB", "EN"], ["GND"], 10),
    "643-1": ("opto", ["IN+", "", "IN-"], ["OUT+", "", "OUT-"], [], [], 6),
    "mc14489": ("displays", ["DIN", "CLK", "~{EN}", "", "DOUT", "", "RX"],
                list("abcdefgh") + [""] + [f"BANK{i}" for i in range(1, 6)], ["VDD"], ["VSS"], 8),
    "74c923": ("cmos", ["Y1", "Y2", "Y3", "Y4", "Y5", "", "OSC", "KBM"],
               ["A", "B", "C", "D", "E", "", "DA", "~{OE}", "", "X1", "X2", "X3", "X4"], ["VCC"], ["GND"], 8),
    "dac1600": ("parallel", [f"IO{i}" for i in range(1, 11)] + ["", "FA1", "FA2", "FA3", "", "~{CS}", "IS", "", "CC"],
                ["VO", "SP", "", "LD1", "LD2", "LD3", "MB1", "MB2", "MO", "", "MI", "SD", "CM1", "CM2", "CM3", "UP1", "DN1", "",
                 "SW1", "SW2", "SW3", "SW4", "SW5", "SW6"], ["VCC", "VDD"], ["GND"], 10),
    "z80ctc": ("parallel", ["D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "", "CS0", "CS1", "~{CE}", "~{M1}",
                            "~{IORQ}", "~{RD}", "~{RESET}", "CLK|>"],
               ["CLK/TRG0", "ZC/TO0", "", "CLK/TRG1", "ZC/TO1", "", "CLK/TRG2", "ZC/TO2", "", "CLK/TRG3", "", "", "",
                "", "~{INT}", "IEI", "IEO"], ["VCC"], ["GND"], 10),
    "z80dart": ("serial", ["D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "", "~{CE}", "C/~{D}", "B/~{A}", "~{M1}",
                           "~{IORQ}", "~{RD}", "~{RESET}", "CLK|>", "", "~{INT}", "IEI", "IEO"],
                ["RXDA", "~{RXCA}", "TXDA", "~{TXCA}", "~{RTSA}", "~{CTSA}", "~{DTRA}", "~{DCDA}", "~{RIA}",
                 "~{W}/~{RDYA}", "", "RXDB", "~{RXTXCB}", "TXDB", "~{RTSB}", "~{CTSB}", "~{DTRB}", "~{DCDB}",
                 "~{RIB}", "~{W}/~{RDYB}"], ["VCC"], ["GND"], 12),
    "ds12c887": CLOCK,
    "ds1287": CLOCK,
    "ha5002": ("analog", ["IN", "", "V2+", "V2-"], ["OUT", "", "NC3", "NC5"], ["V1+"], ["V1-"], 6),
    "78st105": ("power", ["VIN"], ["VOUT"], [], ["GND"], 8),
    "max660": PUMP,
    "max665": PUMP,
    "tl499": ("power", ["IN1", "", "IN2", "", "SWIN", "", "ICTRL"], ["OUT", "", "", "", "", "", "REF"], [],
              ["GND", "PGND"], 8),
    "ne558": ("analog", ["TRA", "TIMA", "", "TRB", "TIMB", "", "TRC", "TIMC", "", "TRD", "TIMD", "", "~{RESET}", "CV"],
              ["OUTA", "", "", "OUTB", "", "", "OUTC", "", "", "OUTD"], ["VCC"], ["GND"], 8),
    "75c189": ("serial", ["1A", "1CONT", "", "2A", "2CONT", "", "3A", "3CONT", "", "4A", "4CONT"],
               ["1Y|o", "", "", "2Y|o", "", "", "3Y|o", "", "", "4Y|o"], ["VCC"], ["GND"], 8),
    "26s12": ("ttl", ["I0", "I1", "I2", "I3", "", "~{E1}", "~{E2}"],
              ["~{B0}", "~{B1}", "~{B2}", "~{B3}", "", "Z0", "Z1", "Z2", "Z3"], ["VCC"], ["GND"], 8),
    "ds8836": ("ttl", ["1A", "1B", "", "2A", "2B", "", "3A", "3B", "", "4A", "4B"],
               ["1Y|o", "", "", "2Y|o", "", "", "3Y|o", "", "", "4Y|o"], ["VCC"], ["GND"], 8),
    "cd4512": ("cmos", ["D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "", "A", "B", "C", "", "INH", "DIS"],
               ["Z"], ["VDD"], ["VSS"], 6),
    "cd4015": ("cmos", ["DATA_A", "CLK_A|>", "RESET_A", "", "", "", "DATA_B", "CLK_B|>", "RESET_B"],
               ["Q1A", "Q2A", "Q3A", "Q4A", "", "", "Q1B", "Q2B", "Q3B", "Q4B"], ["VDD"], ["VSS"], 8),
    "8212": ("parallel", [f"DI{i}" for i in range(1, 9)] + ["", "~{DS1}", "DS2", "MD", "STB", "~{CLR}"],
             [f"DO{i}" for i in range(1, 9)] + ["", "", "", "", "~{INT}"], ["VCC"], ["GND"], 8),
    "8080a": ("cpu", ["RESET", "PHI1|>", "PHI2|>", "", "READY", "HOLD", "INT", "", "SYNC", "DBIN", "~{WR}", "WAIT",
                      "HLDA", "INTE"],
              [f"A{i}" for i in range(16)] + ["", *(f"D{i}" for i in range(8))], ["VCC", "VDD"], ["VSS", "VBB"], 10),
    "8085a": ("cpu", ["X1|>", "X2", "CLK", "", "~{RESET_IN}", "RESET_OUT", "READY", "HOLD", "HLDA", "",
                      "TRAP", "RST7.5", "RST6.5", "RST5.5", "INTR", "~{INTA}", "", "SID", "SOD"],
              [*(f"AD{i}" for i in range(8)), *(f"A{i}" for i in range(8, 16)), "", "ALE", "IO/~{M}", "S0", "S1",
               "~{RD}", "~{WR}"], ["VCC"], ["VSS"], 12),
    "mc68000": ("cpu", ["CLK|>", "", "~{RESET}", "~{HALT}", "", "~{DTACK}", "~{BERR}", "~{VPA}", "", "~{IPL0}",
                        "~{IPL1}", "~{IPL2}", "", "~{BR}", "~{BGACK}", "~{BG}", "", "E", "~{VMA}", "", "FC0", "FC1",
                        "FC2", "", "~{AS}", "~{UDS}", "~{LDS}", "R/~{W}"],
                [*(f"A{i}" for i in range(1, 24)), "", *(f"D{i}" for i in range(16))], ["VCC1", "VCC2"],
                ["GND1", "GND2"], 14),
    "74198": ("ttl", ["A", "B", "C", "D", "E", "F", "G", "H", "", "SR", "SL", "", "S0", "S1", "", "CLK|>", "CLR|o"],
              ["QA", "QB", "QC", "QD", "QE", "QF", "QG", "QH"], ["VCC"], ["GND"], 8),
    "8257": ("parallel", [*(f"D{i}" for i in range(8)), "", "~{CS}", "~{IOR}", "~{IOW}", "CLK|>", "RESET", "READY",
                          "HLDA", "", *(f"DRQ{i}" for i in range(4))],
             [*(f"A{i}" for i in range(8)), "", "~{MEMR}", "~{MEMW}", "AEN", "ADSTB", "HRQ", "TC", "MARK", "",
              *(f"~{{DACK{i}}}" for i in range(4))], ["VCC"], ["GND"], 10),
    "8275": ("parallel", [*(f"D{i}" for i in range(8)), "", "A0", "~{CS}", "~{RD}", "~{WR}", "", "CCLK|>", "",
                          "~{DACK}", "LPEN"],
             [*(f"CC{i}" for i in range(7)), "", *(f"LC{i}" for i in range(4)), "", "VSP", "LTEN", "RVV", "HLGT",
              "GPA0", "GPA1", "LA0", "LA1", "", "HRTC", "VRTC", "DRQ", "IRQ"], ["VCC"], ["GND"], 10),
    "wd37c65": ("storage", [*(f"DB{i}" for i in range(8)), "", "~{RD}", "~{WR}", "~{CS}", "A0", "", "~{DACK}", "TC",
                            "DMA", "IRQ", "", "~{LDOR}", "~{LDCR}", "RST", "", "CLK1|>", "CLK2|>", "DRV", "PCVAL"],
                ["~{DS1}", "~{DS2}", "~{MO1}", "~{MO2}", "", "~{STEP}", "~{DIRC}", "~{HS}", "~{HDL}", "~{RWC}", "",
                 "~{WE}", "~{WD}", "", "~{RDD}", "~{IDX}", "~{TR00}", "~{WP}"], ["VCC"], ["GND"], 12),
    "floppy_drive": ("storage", ["~{DRVSA}", "~{MOTEA}", "~{DRVSB}", "~{MOTEB}", "", "~{DIR}", "~{STEP}", "~{SIDE1}",
                                 "", "~{WGATE}", "~{WDATA}", "", "DENSEL"],
                     ["~{INDEX}", "~{TRK00}", "~{WPT}", "~{DSKCHG}", "", "~{RDATA}"], [], [], 10),
    "eprom2716": ("memory", [f"A{i}" for i in range(11)], [f"D{i}" for i in range(8)] + ["", "~{CE}", "~{OE}"],
             ["VCC", "VPP"], ["GND"], 8),
    "eprom2732": ("memory", [f"A{i}" for i in range(12)], [f"D{i}" for i in range(8)] + ["", "~{CE}", "~{OE}"],
                  ["VCC"], ["GND"], 8),
    "eprom2708": ("memory", [f"A{i}" for i in range(10)], [f"D{i}" for i in range(8)] + ["", "~{CS}", "PROGRAM"],
             ["VCC", "VDD", "VBB"], ["GND"], 8),
    "8224": ("cpu", ["XTAL1", "XTAL2", "TANK", "", "~{RESIN}", "RDYIN", "SYNC"],
             ["PHI1", "PHI2", "PHI2TTL", "OSC", "", "RESET", "READY", "~{STSTB}"], ["VCC", "VDD"], ["GND"], 10),
    "8228": ("cpu", [*(f"D{i}" for i in range(8)), "", "~{STSTB}", "DBIN", "~{WR}", "HLDA", "BUSEN"],
             [*(f"DB{i}" for i in range(8)), "", "~{MEMR}", "~{MEMW}", "~{I/OR}", "~{I/OW}", "~{INTA}"],
             ["VCC"], ["GND"], 10),
    "mc68681": ("serial", [*(f"D{i}" for i in range(8)), "", "RS1", "RS2", "RS3", "RS4", "", "~{CS}", "R/~{W}",
                           "~{DTACK}", "~{IACK}", "~{INTR}", "~{RESET}", "", "X1/CLK|>", "X2"],
                [*(f"IP{i}" for i in range(6)), "", *(f"OP{i}" for i in range(8)), "", "TXDA", "RXDA", "", "TXDB",
                 "RXDB"], ["VCC"], ["GND"], 12),
    "8251a": ("serial", [*(f"D{i}" for i in range(8)), "", "~{CS}", "C/~{D}", "~{RD}", "~{WR}", "RESET", "CLK|>"],
              ["TXD", "~{TXC}|>", "TXRDY", "TXEMPTY", "", "RXD", "~{RXC}|>", "RXRDY", "SYNDET", "",
               "~{DTR}", "~{RTS}", "~{DSR}", "~{CTS}"], ["VCC"], ["GND"], 10),
    "w65c02s": ("cpu", ["~{RESB}", "PHI2|>", "", "~{IRQB}", "~{NMIB}", "RDY", "~{SOB}", "BE", "", "PHI1O", "PHI2O", "",
                        "SYNC", "~{VPB}", "~{MLB}", "RWB", "", "", "NC"],
                [f"A{i}" for i in range(16)] + ["", *(f"D{i}" for i in range(8))], ["VDD"], ["VSS"], 10),
    "6507": ("cpu", ["~{RES}", "PHI0|>", "", "RDY", "", "PHI2", "RW"],
             [f"A{i}" for i in range(13)] + ["", *(f"D{i}" for i in range(8))], ["VCC"], ["VSS"], 10),
    "6532": ("parallel", [*(f"D{i}" for i in range(8)), "", *(f"A{i}" for i in range(7)), "", "RS", "CS1", "~{CS2}",
                          "RW", "PHI2|>", "~{RES}", "~{IRQ}"],
             [*(f"PA{i}" for i in range(8)), "", *(f"PB{i}" for i in range(8))], ["VCC"], ["VSS"], 10),
    "tia": ("displays", ["OSC|>", "PHI0", "PHI2", "", *(f"D{i}" for i in range(8)), "", *(f"A{i}" for i in range(6)),
                         "", "~{CS0}", "CS1", "~{CS2}", "~{CS3}", "RW", "RDY"],
            ["SYNC", "LUM0", "LUM1", "LUM2", "BLK", "COL", "DEL", "", "AUD0", "AUD1", "", *(f"I{i}" for i in range(6))],
            ["VCC"], ["VSS"], 10),
    "dm2504": ("ttl", ["D", "CP|>", "~{S}", "~{E}", "", "NC10", "NC15", "NC22"],
               [f"Q{i}" for i in range(11, -1, -1)] + ["", "Q11_N", "DO", "~{CC}"], ["VCC"], ["GND"], 8),
}


def pin(name, number, x, y, angle, kind, shape="line", length=2.54):
    return (f'\t\t\t(pin {kind} {shape}\n\t\t\t\t(at {x:g} {y:g} {angle})\n\t\t\t\t(length {length:g})\n'
            f'\t\t\t\t(name {json.dumps(name)} {FONT})\n\t\t\t\t(number "{number}" {FONT})\n\t\t\t)\n')


def line(points, width=0.0, fill="none"):
    xy = " ".join(f"(xy {x:g} {y:g})" for x, y in points)
    return f"\t\t\t(polyline (pts {xy}) (stroke (width {width:g}) (type default)) (fill (type {fill})))\n"


def circle(x, y, r, fill="none"):
    return f"\t\t\t(circle (center {x:g} {y:g}) (radius {r:g}) (stroke (width 0) (type default)) (fill (type {fill})))\n"


def box(x0, y0, x1, y1):
    return (f"\t\t\t(rectangle (start {x0:g} {y0:g}) (end {x1:g} {y1:g}) (stroke (width 0.254) (type default))"
            " (fill (type background)))\n")


def write(folder, name, units, reference, value, hide=""):
    title = re.sub(r"^(flash|sram|rom|ula)", "", name).upper()
    body = "".join(f'\t\t(symbol "{title}_{u}_1"\n{content}\t\t)\n' for u, content in units)
    target = MODULES / folder / name / "symbol.kicad_sym"
    if shared(target.parent / "module.json") or not may_write(target, "theseus_draw_symbols", FORCE):
        return
    target.write_text(
        '(kicad_symbol_lib\n\t(version 20241209)\n\t(generator "theseus_draw_symbols")\n'
        f'\t(symbol "{title}"\n\t\t(pin_names (offset 1.016){hide})\n'
        f'\t\t(property "Reference" "U" (at {reference[0]:g} {reference[1]:g} 0) {FONT})\n'
        f'\t\t(property "Value" "{title}" (at {value[0]:g} {value[1]:g} 0) {FONT})\n{body}\t)\n)\n')


def module_pins(folder, name):
    text = (MODULES / folder / name / "module.json").read_text()
    pins = {}
    for p in json.loads(re.sub(r"(?m)^\s*//.*$", "", text))["pins"]:
        if bus := re.fullmatch(r"(.*)\[(\d+)\.\.(\d+)\]", p["name"]):
            for i, number in enumerate(p["number"], int(bus[2])):
                pins[f"{bus[1]}{i}"] = {**p, "number": number}
        else:
            pins[p["name"]] = p
    return pins


def draw_box(name):
    folder, left, right, top, bottom, width = BOXES[name]
    pins = module_pins(folder, name)
    kinds = {"in": "input", "out": "output", "tristate": "tri_state", "bidir": "bidirectional",
             "open_collector": "open_collector", "power": "power_in", "ground": "power_in"}
    half, rows = width // 2 * 2.54, max(len(left), len(right))
    up = (rows + 1) // 2 * 2.54 + 2.54
    down = up - (rows + 3) * 2.54
    out = [box(-half, up, half, down)]

    def add(entry, x, y, angle):
        text, _, shape = entry.partition("|")
        p = pins.pop(re.sub(r"~\{(.*?)\}", r"\1", text))
        out.append(pin(text, p["number"], x, y, angle, kinds.get(p["type"], "passive"), SHAPES[shape], 5.08))

    for side, x, angle in ((left, -half - 5.08, 0), (right, half + 5.08, 180)):
        for i, entry in enumerate(side):
            if entry:
                add(entry, x, up - (i + 2) * 2.54, angle)
    for side, y, angle in ((top, up + 5.08, 270), (bottom, down - 5.08, 90)):
        for i, entry in enumerate(side):
            add(entry, i * 2.54, y, angle)
    if pins:
        sys.exit(f"{name}: no place for {sorted(pins)}")
    write(folder, name, [(1, "".join(out))], (-half + 1.27, up + 1.27), (half - 1.27, down - 1.27))


def transistor(y, p_channel):
    """Gate on the left, channel and its leads on the right, with the bulk inside of the chip."""
    up = 1 if p_channel else -1  # towards the source
    out = line([(-1.27, y + 1.9), (-1.27, y - 1.9)], 0.254)
    for c in (-1.9, 0, 1.9):
        out += line([(-0.6, y + c + 0.6), (-0.6, y + c - 0.6)], 0.254)
    out += line([(-0.6, y + 1.9), (2.54, y + 1.9)]) + line([(-0.6, y - 1.9), (2.54, y - 1.9)])
    out += line([(-0.6, y), (1.27, y)])
    tip, back = (1.1, 0.1) if p_channel else (-0.5, 0.5)
    out += line([(tip, y), (back, y + 0.45), (back, y - 0.45), (tip, y)], 0, "outline")
    out += line([(2.54, y + 1.9 * up), (2.54, 7.62 * up)])
    out += circle(-1.65, y, 0.35) if p_channel else ""
    out += line([(-3.81, y), (-2.0 if p_channel else -1.27, y)])
    return out


def draw_cd4007():
    """Three units, a P and an N transistor each, as in the datasheet."""
    pins = {p: str(v["number"]) for p, v in module_pins("cmos", "cd4007").items()}
    units = []
    for unit, gate, drains, p_source, n_source in ((1, "G1", ("P1D", "N1D"), "VDD", "VSS"),
                                                   (2, "G2", ("P2D", "N2D"), "P2S", "N2S"),
                                                   (3, "G3", ("D3",), "P3S", "N3S")):
        out = box(-5.08, 7.62, 5.08, -7.62) + transistor(5.08, True) + transistor(-5.08, False)
        out += line([(-5.08, 0), (-3.81, 0)]) + line([(-3.81, 5.08), (-3.81, -5.08)]) + circle(-3.81, 0, 0.3, "outline")
        out += pin(gate, pins.pop(gate), -7.62, 0, 0, "passive")
        out += pin(p_source, pins.pop(p_source), 2.54, 10.16, 270, "passive")
        out += pin(n_source, pins.pop(n_source), 2.54, -10.16, 90, "passive")
        if len(drains) == 2:
            for name, y, channel in ((drains[0], 2.54, 3.18), (drains[1], -2.54, -3.18)):
                out += line([(2.54, channel), (2.54, y), (5.08, y)]) + pin(name, pins.pop(name), 7.62, y, 180, "passive")
        else:
            out += line([(2.54, 3.18), (2.54, -3.18)]) + line([(2.54, 0), (5.08, 0)]) + circle(2.54, 0, 0.3, "outline")
            out += pin(drains[0], pins.pop(drains[0]), 7.62, 0, 180, "passive")
        units.append((unit, out))
    assert not pins
    write("cmos", "cd4007", units, (-5.08, 8.89), (-5.08, -8.89), " (hide yes)")


for wanted in sys.argv[1:] or [*BOXES, "cd4007"]:
    draw_cd4007() if wanted == "cd4007" else draw_box(wanted)
