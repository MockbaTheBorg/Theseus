# Third-party code

Theseus is distributed under the GNU AGPL, version 3 or later (see `LICENSE`). It includes:

| Files | Origin | Author and license | Changes |
|---|---|---|---|
| `modules/**/symbol.kicad_sym` | KiCad symbol libraries 9.0.0, commit `a9012d8971ef2ea3243ffc9f19a5b4f153d8b334` | KiCad library contributors, CC-BY-SA-4.0 with the KiCad libraries exception | Copied by `tools/import_symbols.py`, derived symbols flattened |

KiCad symbols: https://gitlab.com/kicad/libraries/kicad-symbols. Their license, CC-BY-SA 4.0
(https://creativecommons.org/licenses/by-sa/4.0/), covers only those files, and so do any changes made to them; the
exception (https://www.kicad.org/libraries/license/) leaves designs made with them free of it.

The packages for Windows and Linux also carry, unchanged, as dynamic libraries that may be replaced with other
builds of the same version:

- Qt 6 (https://www.qt.io): `Qt6*.dll` on Windows, `lib/` on Linux, and the plugins in their folders, under the
  GNU LGPL 3.0 (`licenses/`). Its sources are at https://download.qt.io/archive/qt/. On Linux `lib/` also has the
  ICU libraries that Qt was built with, under the Unicode license (`licenses/ICU.txt`).

On Windows only:

- The runtime of GCC: `libstdc++-6.dll` and `libgcc_s_seh-1.dll`, under the GNU GPL 3.0 with the GCC Runtime
  Library Exception (`licenses/GCC-runtime.txt`).
- `libwinpthread-1.dll` of MinGW-w64, under the MIT and BSD licenses in `licenses/MinGW-w64.txt`.

The programs of the example projects are made from their sources by the tools that the projects name, so the
library code of those compilers is not included either.

Used by tests but not included: RunCPM (https://github.com/MockbaTheBorg/RunCPM, MIT) and
Frank Cringle's ZEXDOC and ZEXALL.

Datasheets used: Hitachi HD44780U (ADE-207-272(Z)), whose Table 4 gives the characters of `modules/displays/lcd_font.h`; Atmel ATmega328P (7810D) and ATmega8515(L) (2512K), and the AVR Instruction Set
Manual (DS40002198A); Microchip PIC18F2455/2550/4455/4550 (DS39632E); Texas Instruments MSP430G2x31 (SLAS694J), MSP430G2x52 (SLAS722G), MSP430F11x2/F12x2 (SLAS361D) and the MSP430x2xx and x1xx family user's guides (SLAU144K, SLAU049F); Zilog *Z80 Family Data Book* (1989) for the Z84C00, and Motorola
*MC6850/MC68A50/MC68B50*; the Z80 SIO and PIO are from the same Zilog book. Pins and timing of the
LTC1043 are from its Linear Technology datasheet.

`extras/circuits/searle-z80` describes Grant Searle's design
(http://searle.x10host.com/z80/SimpleZ80.html), and so do `extras/circuits/searle-cpm` and
`extras/circuits/searle-cpm-sio0` (http://searle.x10host.com/cpm/index.html). His ROMs and CP/M files are not
included: they may be used for non-commercial purposes only, and they contain Microsoft BASIC and CP/M.
`extras/README.md` tells where to get them.
