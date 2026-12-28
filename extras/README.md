# Extras

Demonstration computers, with the tools for their disks. Nothing else in Theseus needs this folder.

- `circuits/searle-z80`: Grant Searle's Z80 computer with BASIC.
- `circuits/searle-cpm`, `circuits/searle-cpm-sio0`, `circuits/searle-cpm-sd`: his CP/M computer.
- `circuits/intel-cpm`: CP/M on an 8080A and on an 8085A, from a CompactFlash card.
- `circuits/basic-52`: an 80C32 with Intel's BASIC-52.
- `circuits/68k-nano`: Matt Sarnoff's 68k nano, a 68000 computer with a CompactFlash card.
- `circuits/minimax8085`: Sergey Kiselev's MiniMax8085, with its monitor and two BASICs.
- `circuits/simple8085`: Tom Nisbet's Simple8085, with the Explorer/85 monitor and Microsoft BASIC.
- `circuits/pmi-80`: Tomas Pavlovic's replica of the PMI-80, an 8080 trainer with a keyboard and a display.
- `circuits/radio-86rk`: Sergey Kiselev's Radio-86RK, an 8080 computer with a screen and a keyboard.
- `circuits/zeta-sbc-v2`: Sergey Kiselev's Zeta SBC V2, a Z80 computer with a floppy drive, which runs RomWBW.
- `circuits/zx81`: the Sinclair ZX81, with its keyboard, a monitor and a cassette player.
- `circuits/tk85`: the Microdigital TK85, a Brazilian ZX81 made of TTL chips, with 48K of RAM.
- `circuits/atari-2600`: the Atari 2600 video game console, with a colour monitor and a joystick.
- `tools/cpm_card.py` and `circuits/searle-cpm-sd/mkimage.py`: the files on a card image, and a new card image.
- `tools/fat16_card.py`: a card image with a FAT16 partition and files, for the 68k nano.

The paths below start at the top folder of Theseus.

## Files that are not part of Theseus

These circuits need ROMs and files that are not part of Theseus. Download them as each section describes. They go
to `extras/local/`, which git does not keep.

| File | From | To |
| --- | --- | --- |
| `ROM.HEX` of `sbc_NascomBasic.zip` | http://searle.x10host.com/z80/SimpleZ80.html | `extras/local/searle/` |
| `z80sbcFiles.zip`, unpacked | http://searle.x10host.com/cpm/index.html | `extras/local/cpm/z80sbcFiles/` |
| `BASIC52.HEX`, version 1.3 | assemble it, or get its HEX file | `extras/local/basic52/` |
| the `code` folder of the 68k nano | https://github.com/74hc595/68k-nano | `extras/local/68k-nano/code/` |
| the MiniMax8085 project | https://github.com/skiselev/minimax8085 | `extras/local/minimax8085/` |
| the Simple8085 project | https://github.com/TomNisbet/Simple8085 | `extras/local/simple8085/` |
| the PMI-80 replica | https://github.com/TomasPavlovicPavlo/PMI-80 | `extras/local/pmi-80/` |
| the Radio-86RK project | https://github.com/skiselev/radio-86rk | `extras/local/radio-86rk/` |
| `RomWBW-v3.6.0-Package.zip`, unpacked | https://github.com/wwarthen/RomWBW/releases | `extras/local/romwbw/` |
| `zx81b.rom`: the improved ROM of the ZX81, 8192 bytes with the CRC-32 522C37B8 | a dump of the ROM | `extras/local/zx81/` |
| `tk85.rom`: the ROM of the TK85, 10240 bytes with the CRC-32 8972D756 | a dump of the ROM | `extras/local/tk85/` |
| `demonatk.bin`: Demon Attack of Imagic, 4096 bytes with the CRC-32 818927C1 | a dump of the cartridge | `extras/local/atari2600/` |

The computer with an SD card and the CP/M computers with an 8080A or an 8085A also need `z80asm` and `python3`.
The 68k nano needs `vasmm68k_mot`, the 68000 assembler of vasm, from its binary releases at
http://sun.hasenbraten.de/vasm/. Put it in the PATH, or give it to CMake with `-DVASM=FILE`.

## Tests

```
cmake -S . -B build -G Ninja -DTHESEUS_EXTRAS=ON
```

adds the tests of this folder to `ctest`. CMake tells which of them it leaves out because their files are missing.

- `searle`: the drawn Searle boards against their netlists. Needs no ROM.
- `searle-basic-*`: boots BASIC with minimum, typical and maximum delays. Needs the ROM.
- `basic-52-*`: BASIC-52 finds the baud rate, calculates, and stores and runs a program. Needs `BASIC52.HEX`.
- `searle-cpm-*`: formats a card, installs CP/M and boots it, with the SIO/2, and with the SIO/0 on both ports.
  Needs the files from Searle's page.
- `searle-cpm-sd-*`: makes an SD card image, boots CP/M from it and writes files, from the schematic and from
  the protoboard. Needs the files from Searle's page.
- `cpm-8080`, `cpm-8085`: make a card image, boot CP/M on the 8080A and the 8085A computers, and write files.
  Need the files from Searle's page.
- `68k-nano-*`: assembles the ROM of the 68k nano and a program, makes a card with them, tests the RAM and runs
  the program from the card, with minimum, typical and maximum delays. Needs the 68k nano's code and vasm.
- `minimax8085-*`: MON85 starts and Tiny BASIC runs a program with minimum, typical and maximum delays; IMSAI
  8K BASIC calculates; and the monitor answers at 9600 baud with the other clock of the GAL16V8. Need the
  MiniMax8085 project.
- `simple8085-*`: the monitor greets and Microsoft BASIC calculates, with minimum, typical and maximum delays.
  Need the Simple8085 project.
- `pmi-80-*`: the monitor greets on the display and answers a key, with minimum, typical and maximum delays;
  `pmi-80-program` types a program on the keys, runs it and reads its result. Need the PMI-80 replica.
- `radio-86rk-*`: the monitor greets on the screen with minimum and typical delays; `radio-86rk-keys` types a
  command on the keys and reads the dump it shows. Need the Radio-86RK project.
- `zeta-sbc-v2-*`: RomWBW starts CP/M from its ROM disk, which lists its files, with minimum, typical and
  maximum delays; `zeta-sbc-v2-floppy` boots CP/M from a floppy, saves a file and finds it;
  `zeta-sbc-v2-swap` puts a disk into the empty drive while CP/M runs, reads it, and takes it out. Need RomWBW.
- `zx81-*`: the ZX81 shows its cursor with minimum, typical and maximum delays; `zx81-keys` types PRINT 1+1 on
  the keys and reads the answer; `zx81-tape` loads a program from a tape and runs it. Need the ROM of the ZX81.
- `tk85-*`: the same on the TK85. Need the ROM of the TK85. They take several minutes each, as the TK85 first
  tests its 48K of RAM.
- `atari-2600-*`: Demon Attack shows its logo with minimum, typical and maximum delays; `atari-2600-reset` starts
  a game with RESET and reads the score. Need Demon Attack.
- `wire-*`, `board-*`, `pcb-searle-cpm-sio0*`: these computers on protoboards that Theseus has wired itself, and
  the SIO/0 computer on a board that Theseus has arranged and routed.

The `gui` test then also draws the Searle computers, and runs them where their ROMs are there.

## Searle Z80 with BASIC

1. Download `sbc_NascomBasic.zip` from http://searle.x10host.com/z80/SimpleZ80.html.
2. Put `ROM.HEX` in `extras/local/searle/`.
3. Put a copy named `U6.hex` in `extras/circuits/searle-z80/memory/`.
4. Open the board and press F5:

   ```
   build/theseus-gui extras/circuits/searle-z80/searle-z80.theseus
   ```

5. Click the reset button SW1 on the sheet.

On the command line (Ctrl-] quits):

```
build/theseus run extras/circuits/searle-z80/circuit.json --press RESET=1ms --live
```

## Searle CP/M computer

1. Download `z80sbcFiles.zip` from http://searle.x10host.com/cpm/index.html.
2. Unpack it in `extras/local/cpm/z80sbcFiles/`.
3. Copy `hexFiles/ROM.HEX` to `extras/circuits/searle-cpm/memory/U4.hex`.
4. Open `extras/circuits/searle-cpm/searle-cpm.theseus`, press F5 and click the cold reset button SW1.

The card is empty. Format it and install CP/M as Searle's page describes, by pasting the HEX files into the
terminal. Use the files for a 64 MB card.

Or let the command line do it:

```
H=extras/local/cpm/z80sbcFiles/hexFiles
build/theseus run extras/circuits/searle-cpm/circuit.json --press COLD=1ms --expect console --send " " \
  --expect ">" --send-file $H/FORM64.HEX --expect "complete" --expect ">" --send "G5000\r" \
  --expect "Formatting complete" --expect ">" --send-file $H/CPM22.HEX --expect "complete" --expect ">" \
  --send-file $H/CBIOS64.HEX --expect "complete" --expect ">" --send-file $H/PUTSYS.HEX \
  --expect "complete" --expect ">" --send "G5000\r" --expect "transfer complete" --expect ">" \
  --save CF1=extras/circuits/searle-cpm/memory/CF1.bin
```

Then type a space and `X` `Y` to start CP/M.

- Files written to the card are kept when the simulation stops.
- The command line keeps nothing unless `--save` tells it to.
- The command line needs `--set CF1.image=FILE` to use a card.

`extras/tools/cpm_card.py` lists the files on a card image, and copies files to and from it. Stop the simulation
first, because it writes the image when it ends.

```
extras/tools/cpm_card.py extras/circuits/searle-cpm/memory/CF1.bin put C ws/*
```

`extras/circuits/searle-cpm-sio0` is the same computer with a Z80 SIO/0. The SIO/0 has RxDB on pin 28, and one
clock pin, 27, for both directions of port B. The software needs no change.

Theseus warns that TxC is too fast. Searle clocks the SIO with 7.3728 MHz, a cycle of 136 ns, while Zilog
promises only 250 ns for the 8 MHz part. Such boards do work, but beyond the datasheet.

## Searle CP/M with an SD card

`extras/circuits/searle-cpm-sd` is the SIO/0 computer with an SD card in place of the CompactFlash card.

The card sits in the slot of the 1.8 inch ST7735 TFT board, with J1 open so that the board's regulator makes
3.3 V. The board has 1K in series with each card line, so 5 V logic can drive them.

The SPI port is made of five chips on free I/O ports of the 74LS138:

- Writing port 10h loads U12 (74LS165), whose QH is MOSI.
- Writing port 18h gives one SCK pulse through U11 (74HCT04). On its falling edge U12 shifts. The rising edge of
  SCK_N copies what U13 (74HC595) took from MISO to its outputs.
- Reading port 10h puts U13 on the data bus.
- Bit 0 written to port 20h is CS, kept in U14 (74LS74), which a cold reset sets. D2 lights while the card is
  selected.
- U10 (74LS32) qualifies the decoder with IORD and IOWR.
- Two gates of U11 bring MISO up to CMOS levels for U13. R11 pulls MISO up while the card does not drive it.

The ROM (`rom.asm`) and the BIOS (`bios.asm`, with `sd.asm`) are written for Theseus. They are not Searle's,
and the ROM has no monitor and no BASIC.

- The ROM waits for a space on either port, starts the card, loads CCP and BDOS from its first blocks, copies
  the BIOS to E600h and starts it.
- The BIOS keeps Searle's disk layout: sixteen 8 MB drives, A: to P:, with 512-byte blocks.
- `extras/tools/cpm_card.py` works on these images too.

To make the card:

1. Download `z80sbcFiles.zip` as for the CP/M computer above.
2. Run `theseus build`, or press F5. It makes `memory/card.img` with `mkimage.py` from CP/M and the programs in
   z80sbcFiles.zip, when the image is not there yet.
3. To start again from a clean card, remove the image.

To copy the image to a real card:

```
dd if=memory/card.img of=/dev/sdX bs=512 conv=sparse
```

## CP/M on the 8080A and the 8085A

`extras/circuits/intel-cpm` has two CP/M computers with the same memory, ports and programs:

- `cpm-8080`: an 8080A with its 8224 clock generator and 8228 system controller, at 2.048 MHz.
- `cpm-8085`: an 8085A at 3.072 MHz, with a 74LS373 for the low half of the address and four OR gates that make
  the strobes of memory and I/O.

Both have:

- 64K of RAM in two 62256, and a 27128 boot ROM that answers reads at 0000h to 3FFFh after a reset;
- an 8251A at ports 00h and 01h, at 19200 baud, for the terminal;
- a CompactFlash card at ports 10h to 17h;
- a 74LS74 that switches the ROM off at the first OUT to port 18h.

The ROM (`rom.asm`), the BIOS (`bios.asm`) and the card driver (`cf.asm`) are written for Theseus. They use only
the instructions of the 8080, so the same files serve both computers.

- The ROM sets up the 8251A, tells on which processor it runs, starts the card, loads CCP and BDOS from its first
  blocks, copies the BIOS to E600h and starts it.
- The BIOS keeps Searle's disk layout: sixteen 8 MB drives, A: to P:, with 512-byte blocks.
- `extras/tools/cpm_card.py` works on these images too.

To make the card:

1. Download `z80sbcFiles.zip` as for the CP/M computer above.
2. Run `theseus build`, or press F5. It makes `memory/card.img` with `../searle-cpm-sd/mkimage.py` from CP/M and
   the programs in z80sbcFiles.zip, when the image is not there yet.
3. To start again from a clean card, remove the image.

CP/M comes with ASM, the assembler of the 8080, and DDT, its debugger: both run on these computers.

## BASIC-52

`extras/circuits/basic-52` is an 80C32 with the BASIC that Intel sold inside the 8052AH-BASIC. Intel later gave
its source away.

1. Assemble version 1.3, or get its HEX file, and copy it to `extras/local/basic52/BASIC52.HEX`.
2. Press F5 and wait a second.
3. Type a space in the terminal. BASIC measures the length of that character to find the baud rate, and answers
   with READY.

BASIC clears all of its RAM after each line of a program. That takes 0.45 s, and what is typed meanwhile is
lost. To paste programs, set the terminal parameters `pause` and `line_pause`. On a real board, set the same in
the terminal program.

To join a real terminal program, use a pseudo terminal bridge (see
[Bench supply and terminal](../docs/manual.md#bench-supply-and-terminal)). From the command line:
`--set TERM1.bridge=pty --speed 1`.

## 68k nano

`extras/circuits/68k-nano` is Matt Sarnoff's 68k nano, drawn from its KiCad files:

- a 68000 at 12 MHz, two 28C256s for 64K of ROM and two AS6C4008s for 1 MB of RAM;
- a TL16C550 UART for the terminal, at 57600 baud;
- a CompactFlash card in 16-bit True IDE mode;
- a 74HC139 and a 74HC14 as all of its glue logic;
- the buttons RESET (SW1) and ENTER (SW2), and lamps for power, the ROM's LED, the card and HALT.

The plug for the real-time clock is left out: the ROM tells that it finds no clock.

1. Download the 68k nano from https://github.com/74hc595/68k-nano and copy its `code` folder to
   `extras/local/68k-nano/code/`.
2. Assemble the ROM into the folder of the circuit:

   ```
   mkdir -p extras/circuits/68k-nano/memory
   cd extras/local/68k-nano/code
   vasmm68k_mot -esc -DF_CPU=12000000 -DBAUD=57600 -m68000 -nowarn=2028 -Fbin -o ../../../circuits/68k-nano/memory/rom.bin rom.asm
   ```

3. Assemble a program the same way, such as `fizzbuzz.asm` into `fizzbuzz.bin`, and make a card with it. In the
   top folder of Theseus:

   ```
   python3 extras/tools/fat16_card.py extras/circuits/68k-nano/memory/CF1.bin 16 extras/local/68k-nano/code/fizzbuzz.bin
   ```

4. Open the circuit and press F5. The ROM tests the RAM, finds the card and shows its prompt.
5. Type `?` and Enter for the commands. `.L` lists the files on the card; the name of a file runs it.
6. FIZZBUZZ.BIN waits for ENTER: click SW2 on the sheet.

A file named STARTUP.BIN runs at once after a reset, unless ENTER is held down meanwhile.

The ROM sends a line feed alone at the end of each line, so the terminal's parameter `newline` is on.

The ROM uses no interrupt but that of a break on the serial line. Programs that use the UART's interrupts get
warnings of bus conflicts on D0 to D7. They are real: while the 68000 acknowledges an
interrupt, its address selects both the RAM and the card, and both put a byte on D0 to D7.

From the command line, give the card with `--set CF1.image=FILE`.

## MiniMax8085

`extras/circuits/minimax8085` is Sergey Kiselev's MiniMax8085, drawn from its KiCad files:

- an 80C85A with a 6.144 MHz crystal, so the CPU clock is 3.072 MHz;
- a 74HC573 for the low address byte, a 27C128 ROM and a 62256 RAM;
- an 82C51A USART for the terminal, at 19200 baud;
- a GAL16V8 for the address decode and the clock of the USART, from the project's own fuses;
- JP3, which chooses that clock: 1-2 for 19200 baud, 2-3 for 9600.

Left out: the RS-232 drivers, the DS1210 that keeps the RAM alive on a battery, and the extension bus.

1. Download the project from https://github.com/skiselev/minimax8085 to `extras/local/minimax8085/`.
2. Copy its ROM and the fuses for a 3.072 MHz clock into the folder of the circuit:

   ```
   mkdir -p extras/circuits/minimax8085/memory
   cp extras/local/minimax8085/software/mon85-tinybasic-8kbasic.bin extras/circuits/minimax8085/memory/rom.bin
   cp extras/local/minimax8085/SPLD/Mini8085-3.072MHz.jed extras/circuits/minimax8085/memory/glue.jed
   ```

3. Open the circuit and press F5. MON85 greets the terminal with its prompt `C>`.
4. Type `?` and Enter for its commands. `G 1000` starts Tiny BASIC, `G 1800` IMSAI 8K BASIC.

The RAM comes up with random contents, so type NEW first in 8K BASIC.

SID goes only to the header P2, as on the real board. It floats, and Theseus warns about that.

## Simple8085

`extras/circuits/simple8085` is Tom Nisbet's Simple8085, drawn from its KiCad schematic:

- an 8085A with a 6.144 MHz crystal, a 74LS573 for the low address byte;
- RAM from 0000 to 7FFF in a 62256, ROM from 8000 to FFFF in a 28C256;
- a flip-flop that chooses the ROM everywhere from reset until the first read with A15 high, so the jump at
  8000 runs at reset;
- a serial port bit-banged on SID and SOD at 9600 baud, with an LED on SOD. J1 is the FTDI adapter.

1. Download the project from https://github.com/TomNisbet/Simple8085 to `extras/local/simple8085/`.
2. Copy its ROM into the folder of the circuit:

   ```
   mkdir -p extras/circuits/simple8085/memory
   cp extras/local/simple8085/hardware/rom-image.bin extras/circuits/simple8085/memory/rom.bin
   ```

3. Open the circuit and press F5. After the reset press the space bar: the monitor greets with its prompt `.`.
4. Type `B` and Enter for Microsoft BASIC, and Enter at its two questions.

The program reads the serial port only while it waits for a key, so a key that comes while it still writes
can be lost. Type at your own pace.

Two warnings are real:

- SOD drives the LED with more current than the 8085A allows.
- BASIC reads port F0, where this board has nothing, so the data bus floats.

## PMI-80

`extras/circuits/pmi-80` is Tomas Pavlovic's replica of the PMI-80, drawn from its schematic:

- an 8080A with an 8224 and a 10 MHz crystal, so the CPU runs at 1.11 MHz, and an 8228;
- the monitor in a 2708 at 0000, a socket for a user 2708 at 0400, and 1K of RAM in two 2114s at 1C00;
- an 8255 for the display and the keyboard, and a second one for the user;
- nine digits, driven through seven PNP transistors and a decoder, and 25 keys.

Left out: the tape interface and the two connectors. The decoder MH1082 takes its inputs inverted, so a 74LS145
behind four inverters stands for it. A 74LS138 stands for the 3205.

1. Download the replica from https://github.com/TomasPavlovicPavlo/PMI-80 to `extras/local/pmi-80/`.
2. Copy its monitor into the folder of the circuit:

   ```
   mkdir -p extras/circuits/pmi-80/memory
   cp extras/local/pmi-80/Firmware/MONITOR.rom extras/circuits/pmi-80/memory/monitor.bin
   ```

3. Open the circuit and press F5. The control panel shows the display and the keys. After about half a second
   the display greets with "PMI-80".
4. Press any key for the prompt `?`. The README of the replica explains the commands.

For example, to store 42 at 1C10 with a program:

1. Press M, 1, C, 0, 0 and =. Then type 3E = 42 = 32 = 10 = 1C = 76 =.
2. Press RE, then any key, then EX, 1, C, 0, 0 and =.
3. Press RE, then any key, then M, 1, C, 1, 0 and =. The display shows 42.

These warnings are real:

- RDYIN of the 8224 is left open on the board.
- The 8255 sinks more base current from the transistors than it may, and the decoder more current from the
  segments.
- A key pressed in a column that is not chosen gives its row a voltage between the levels.

## Radio-86RK

`extras/circuits/radio-86rk` is Sergey Kiselev's remake of the Radio-86RK, drawn from its KiCad files:

- an 8080A with an 8224 and a 16 MHz crystal, so the CPU runs at 1.78 MHz;
- 32K of RAM, and the monitor in a 2716 at F800;
- an 8275 CRT controller fed by an 8257 DMA controller, and the font in a second 2716. A 7492 divides the 16 MHz
  into dots and characters, and a 74198 shifts the dots out to the video transistor Q1;
- a monitor M1 on the video output, which shows 64 characters in 25 rows;
- an 8255 for the keyboard of 67 keys in a matrix with diodes, an 8253 for the sound, a second 8255 for the user,
  and an 8251A.

Left out: the cassette and RS-232 interfaces, the DC-DC converter, the -5 V regulator, the reset supervisor and
the connectors. Supplies give +12 V and -5 V. A resistor holds the receive input of the 8251A idle, and another
holds the tape input low. A resistor and a capacitor make the power-on reset. The coupling capacitor of the video
output is left out: the monitor takes the signal straight from R2. The small capacitor in series with the crystal
is left out too.

1. Download the project from https://github.com/skiselev/radio-86rk to `extras/local/radio-86rk/`.
2. Copy its monitor and font into the folder of the circuit:

   ```
   mkdir -p extras/circuits/radio-86rk/memory
   cp extras/local/radio-86rk/Software/radio-86rk-monitor-video-attr.bin extras/circuits/radio-86rk/memory/monitor.bin
   cp extras/local/radio-86rk/Software/radio-86rk-font.bin extras/circuits/radio-86rk/memory/font.bin
   ```

3. Open the circuit and press F5. The control panel shows the screen and the keys. After about a fifth of a
   second the screen shows the name of the computer and the prompt `-->`.
4. Type on the keys of the panel, or on this computer's keyboard while the panel has the focus. The README of the
   project explains the commands.

The keys on the panel are in the rows of the matrix. Each has a key of this computer's keyboard: letters, digits
and signs are themselves, Return is ВК, Backspace is ЗБ, Shift is СС, Ctrl is УС, Alt is РУС/ЛАТ and F12 resets.
A key that needs Shift on this computer's keyboard also presses СС.

For example, type `DF800,F80F` and Return: the monitor shows the first bytes of its ROM.

These warnings are real:

- The monitor reads D000 to DFFF, where nothing answers, to look for an extension.
- The 7404 and the 7486 give the video transistor and the sound transistor more base current than they may.
- LPEN of the 8275 is left open on the board.

At the maximum delays the 74198 loads its dots one dot late: the delays of the 7492 and the 7408 add up to more
than half a dot, so the letters lose a column.

## Zeta SBC V2

`extras/circuits/zeta-sbc-v2` is Sergey Kiselev's Zeta SBC V2, drawn from its KiCad netlist:

- a Z80 at 8 MHz, with 512 KB of flash in an SST39SF040 and 512 KB of RAM;
- a memory map of four banks of 16 KB, each of which shows any page of the flash or the RAM. Two 74LS670 keep
  the pages; after a reset the first page of the flash is in all four banks;
- a 16550 UART at 38400 baud, a Z80 CTC for a timer and the interrupts, and an 8255;
- a WD37C65 floppy disk controller, with FD1, a 3.5" drive of 1.44 MB, on its cable;
- a DS1302 clock with its battery, on the bits of port 70h.

All the parts of the board are on the sheet, so its printed circuit board would be complete. Some of them are
left out of the simulation, which draws them faint:

- the DS1210 that keeps the RAM on the battery: the simulation joins VCC to the RAM and its select to the
  decoder;
- the MAX202 and its pump capacitors: the terminal TERM1 sits on the TTL side of the UART;
- the 16 MHz can of the floppy disk controller: the model keeps its own time;
- the crystal of the DS1302, which keeps the time of the simulation.

The connectors are on the sheet too. FD1 is the drive on the cable of P5, and TERM1 the terminal on the TTL side
of the UART: only the simulation has them, and boards leave them out. The mounting holes are a part of the
printed circuit board, not of the sheet.

1. Download the RomWBW package from https://github.com/wwarthen/RomWBW/releases and unpack it to
   `extras/local/romwbw/`.
2. Copy its ROM and a floppy image into the folder of the circuit:

   ```
   mkdir -p extras/circuits/zeta-sbc-v2/memory
   cp extras/local/romwbw/Binary/ZETA2_std.rom extras/circuits/zeta-sbc-v2/memory/rom.bin
   cp extras/local/romwbw/Binary/fd144_cpm22.img extras/circuits/zeta-sbc-v2/memory/floppy.img
   ```

3. Open the circuit and press F5. The terminal shows the RomWBW banner, the devices it found, and then
   `Boot [H=Help]:`. This takes about 8 seconds of simulated time.
4. Type `C` and Enter for CP/M 2.2 from the ROM, or `2` and Enter for CP/M from the floppy. `H` lists the other
   choices.

Without `floppy.img` the drive is empty, and everything else works. What CP/M writes on the floppy goes back into
`floppy.img` when the simulation stops, or when the disk comes out.

The control panel has the PWR and HALT LEDs, the reset button, which F12 presses, and the floppy drive FD1:

- Its button takes the disk out.
- A click on the drive puts in another disk, or a new one.
- Under CP/M from the ROM the floppy is drive C:. After a change, press Ctrl-C at the prompt.

With JP1 open, RomWBW looks for its console on the parallel port.

The simulation runs at about a third of real time.

These warnings are real:

- While RomWBW looks for a ParPortProp on the 8255, it reads the parallel port with nothing on it.
- RomWBW writes once into the flash while it starts, and the flash ignores it.
- At power-up, before the reset clears the 74LS174, its outputs start a short transfer to the DS1302.

At the maximum delays the select of the CTC changes too close to its clock.

## ZX81

`extras/circuits/zx81` is the Sinclair ZX81, drawn from Sinclair's circuit:

- a Z80A at 3.25 MHz, the 8K ROM in a 2364, and 1K of RAM in two 2114;
- the 2C184E logic array, which makes the clock and the picture, and reads the keys and the tape;
- the data bus of the memories behind 470 Ω and their address lines A0 to A8 behind 1 kΩ, so that the logic array
  can put a NOP before the CPU and the row of a character before the ROM;
- TR1, which holds the CPU in a wait state while NMI is low, unless it halts;
- INT joined to A6, so that the R register ends each line of the picture;
- the keyboard of 40 keys: A8 to A15 select its rows through diodes, and KBD0 to KBD4 read them.

Left out: the regulator, the clock transistor TR2, which the logic array's CLK replaces, the modulator and the
tape output. R35 and the monitor M1 take the modulator's place. CAS1 is a cassette player on the tape input.

1. Put the ROM of the ZX81 in `extras/local/zx81/zx81b.rom`.
2. Copy it into the folder of the circuit:

   ```
   mkdir -p extras/circuits/zx81/memory
   cp extras/local/zx81/zx81b.rom extras/circuits/zx81/memory/zx81.rom
   ```

3. Open the circuit and press F5. After about a second the cursor K shows at the bottom of the screen.
4. Type on the keys of the panel, or on this computer's keyboard while the panel has the focus. Letters, digits
   and the point are themselves, Return is NEWLINE, Space is SPACE and Shift is SHIFT. The ZX81 shows its
   keywords as you type: P in the K mode is PRINT.

To load a program from a tape:

1. Make a .p file from a listing in text, or take one that SAVE wrote:

   ```
   printf '10 PRINT "HELLO"\n20 PRINT 6*7\n' > hello.txt
   python3 extras/tools/zx81_p.py hello.txt hello.p
   ```

2. Type `LOAD ""` and NEWLINE: J, then SHIFT and P twice for the quotes.
3. Click the cassette player and insert the file. The picture breaks up while it loads, and the report 0/0 shows
   when it is done.
4. Type `RUN` and NEWLINE: R in the K mode is RUN.

On the command line, `--insert CAS1=hello.p` puts in the tape.

The simulation runs at about a fifth of real time. A program of 1K takes some 5 seconds of simulated time to load.

This warning is real: the reset of the CPU rises slowly through its resistor and capacitor.

## TK85

`extras/circuits/tk85` is the Microdigital TK85, drawn from a circuit of the board. It does what the logic array of
the ZX81 does with 74LS chips:

- a Z80A at 3.25 MHz, from a crystal of 6.5 MHz on an exclusive-OR gate and a flip-flop;
- 10K of ROM in a 2764 and a 2716, at 0000h to 27FFh;
- 48K of RAM in eight 4164 at 4000h to FFFFh, with their address multiplexers. Fetches by M1 above 8000h see
  4000h to 7FFFh, where the display file is;
- the data bus of the memories behind 470 Ω and A3 to A8 behind 1 kΩ, as on the ZX81;
- a 74LS373 that keeps the character from its fetch, a 74LS157 that puts the line counter on A0 to A2 in the
  refresh, the 74LS165 that shifts the row out, and a latch that inverts it;
- a counter of 207 clocks for each line, the NMI generator and the sync;
- the keyboard of 40 keys, read through a 74LS365, and the tape input.

Left out: the power supply, the sound chip and its amplifier, the tape output, the expansion connector and the
jumpers. R22 to R25 and T2 make the composite video, and the monitor M1 shows it. CAS1 is a cassette player on
the tape input.

Some parts on the board make short pulses or hold a level with their capacitance, which the simulation does
otherwise:

- C2 passes the clock of 6.5 MHz to the shift register.
- IC51 and IC52 make the load pulse of C3 and R5.
- IC50 does what D10 and D28 do to the selects of the ROMs.
- BK1 keeps the byte on the CPU's data bus after the ROM lets go of it, until the shift register has loaded it.
- R20 is left out: it would pull D6 up before the shift register loads.

These parts are drawn faint, or are only in the simulation.

1. Put the ROM of the TK85 in `extras/local/tk85/tk85.rom`.
2. Split it into its two chips:

   ```
   head -c 8192 extras/local/tk85/tk85.rom > extras/local/tk85/2764.ic2
   tail -c 2048 extras/local/tk85/tk85.rom > extras/local/tk85/2716.ic3
   ```

3. Copy them into the folder of the circuit:

   ```
   mkdir -p extras/circuits/tk85/memory
   cp extras/local/tk85/2764.ic2 extras/local/tk85/2716.ic3 extras/circuits/tk85/memory/
   ```

4. Open the circuit and press F5. The TK85 tests its RAM first: the cursor K shows after about 6 seconds of
   simulated time.
5. Type as on the ZX81. Programs on tape load as on the ZX81.

The simulation runs at about a thirtieth of real time.

As drawn, the line counter starts each row of characters one line late: the top line of a character shows at
its bottom. Most characters have blank top and bottom lines, so it shows in inverse characters and graphics.

These warnings are real:

- the reset of the CPU rises slowly through its resistor and capacitor;
- IC23 sinks more current than its datasheet allows through R6, IC16 sources too much through D22 and R9, and
  IC20 gives too much into the resistors on its outputs;
- with maximum delays, the data bus changes as IC5 closes at the end of a fetch.

## Atari 2600

`extras/circuits/atari-2600` is the Atari 2600 video game console, drawn from Atari's schematic of the CX2600:

- a 6507 at 1.19 MHz, the clock of the TIA divided by three;
- the TIA, with its oscillator of 3.58 MHz, the picture and the sound;
- the 6532, with 128 bytes of RAM, the joysticks on port A and the console switches on port B;
- a cartridge of 4K at 1000h to 1FFFh, in a 2732 that A12 selects through a 74LS04;
- the four outputs of the picture through CD4050 buffers into resistors that add them up, and the fire buttons
  through the other two buffers;
- the two controller jacks, with the resistors and capacitors of the paddles.

Left out: the power supply and the RF modulator. The monitor M1 takes the luminance from the resistors and the
colour carrier straight from COL; the delay network on DEL is the `hue_ns` parameter of the TIA. LS1 plays the
sound. X1 stands for the oscillator of two transistors and a crystal. The 6507 runs above its 1 MHz grade, as in
the console, so it has the 2 MHz grade here. These parts are drawn faint, or are only in the simulation:

- the capacitors on the inputs, the picture and the switches;
- BK1, which keeps the byte on the data bus when the TIA drives only D6 and D7;
- the joystick, K1 to K5, plugged into J1.

1. Put the cartridge in `extras/local/atari2600/demonatk.bin`.
2. Copy it into the folder of the circuit:

   ```
   mkdir -p extras/circuits/atari-2600/memory
   cp extras/local/atari2600/demonatk.bin extras/circuits/atari-2600/memory/cartridge.bin
   ```

3. Open the circuit and press F5. The game shows its logo and plays by itself.
4. Press F2 for RESET to start a game, and F1 for SELECT to choose another. The arrow keys move the joystick, and
   Space fires. The switches on the panel are the colour switch and the two difficulty switches.

Other cartridges of 4K work the same way. A cartridge of 2K has to be put in twice, one copy after the other.

The simulation runs at about real time.
