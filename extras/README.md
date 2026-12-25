# Extras

Demonstration computers, with the tools for their disks. Nothing else in Theseus needs this folder.

- `circuits/searle-z80`: Grant Searle's Z80 computer with BASIC.
- `circuits/searle-cpm`, `circuits/searle-cpm-sio0`, `circuits/searle-cpm-sd`: his CP/M computer.
- `circuits/intel-cpm`: CP/M on an 8080A and on an 8085A, from a CompactFlash card.
- `circuits/basic-52`: an 80C32 with Intel's BASIC-52.
- `tools/cpm_card.py` and `circuits/searle-cpm-sd/mkimage.py`: the files on a card image, and a new card image.

The paths below start at the top folder of Theseus.

## Files that are not part of Theseus

These circuits need ROMs and files that are not part of Theseus. Download them as each section describes. They go
to `extras/local/`, which git does not keep.

| File | From | To |
| --- | --- | --- |
| `ROM.HEX` of `sbc_NascomBasic.zip` | http://searle.x10host.com/z80/SimpleZ80.html | `extras/local/searle/` |
| `z80sbcFiles.zip`, unpacked | http://searle.x10host.com/cpm/index.html | `extras/local/cpm/z80sbcFiles/` |
| `BASIC52.HEX`, version 1.3 | assemble it, or get its HEX file | `extras/local/basic52/` |

The computer with an SD card and the CP/M computers with an 8080A or an 8085A also need `z80asm` and `python3`.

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
