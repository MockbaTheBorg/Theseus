# Contributing a part

A new chip, processor or instrument comes as a pull request with one module in it. These rules make it look
and behave like the modules that are already there, so that it can be taken as it is. They are written for
people and for programs that write code alike. The [module API](docs/module-api.md) tells how a module works;
this page tells how ours are made.

## What is accepted

- One part, or one family of parts that share their code, in one pull request.
- Code written for Theseus from the maker's datasheets and manuals. Do not copy, translate or adapt code from
  other simulators or emulators, whatever their license. Reading their documents for facts is fine; their code
  is not.
- Only text that you may give under the GNU AGPL 3.0 or later, as the rest of Theseus.
- Symbols from the KiCad libraries, copied by `tools/import_symbols.py`, or drawn with `theseus-symbols`.

Not accepted:

- Build outputs, programs in HEX or binary, ROM images, firmware or operating systems written by others,
  datasheets in PDF.
- Changes to `core/`, `sdk/` or the module API in the same pull request. Ask for them first, in an issue of
  their own.
- Code that needs a library besides the C++ standard library and the SDK, or that calls the operating system.
  Modules must build on Linux and Windows as they are.

## The files

A module is one folder, `modules/<family>/<part>/`, named after the part number in small letters:
`modules/ttl/74ls74/`, `modules/cpu/atmega328p/`.

| File | What it holds |
|---|---|
| `module.json` | Name, title, drawer, pins with their numbers, parameters, KiCad symbol and footprint, packages |
| `<part>.cpp` | The native code, if the part needs it; a gate-only chip has none |
| `symbol.kicad_sym` | The symbol, so the part is not drawn as a plain box |

Chips of one family share a header beside their folders, as `modules/cpu/avr.h` serves the ATmega328P and the
ATmega8515. Each chip then keeps only its own pins and sizes in its folder. Use an existing family header when
the part belongs to one, instead of writing a second copy. The instruction set of a family whose chips differ in
their peripherals, such as the AVRs, lives in a core of its own, `modules/cpu/avr_core.h`, which each kind of
chip builds on.

## module.json

- `name` is the part number in small letters; `title` says what it is in a few plain words.
- `drawer` is one of the drawers already used, such as `TTL 74xx`, `CPUs` or `Interface`; `prefix` is the
  usual letter of the reference, `U` for chips.
- Pins come in the order of the native code, with the numbers of the datasheet's usual package. Power pins give
  their limits (`"volts"`) and supply current (`"amperes"`) from the datasheet.
- `kicad` names the symbol and the footprint of the usual package; `packages` lists the others it is sold in.
- `logic` gives the logic family of the pins.
- Each parameter has a `default` and a `help` text written for the user, and `min`, `max` or `values` where
  they apply.

## The code

Start each source file the way the others start:

```cpp
// 74LS74A: two D flip-flops with preset and clear, at the rising clock edge. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS119); the shortest delays are estimates. PRE and CLR are active low and act at once;
// with both low, both outputs are high, and which one wins when they return together cannot be known.
```

That is: the part and what it is, the license, the documents it was written from by name and number, what it
does in words a user can check, and, under "Left out:", what it does not simulate.

How the code behaves:

- Pin by pin. The part sees only its pins and drives only its pins, at the times the datasheet gives. A CPU
  reads its memory through the bus pins like the real one, and peripherals act on the pins they own.
- Timing in `[min, typ, max]` from the datasheet, chosen by `corner()`. Estimates are said to be estimates.
- Violations the datasheet forbids, such as setup and hold times, too fast a clock or a short pulse, are checked
  with `require` and `sample` and reported as warnings with a short key and a plain sentence.
- What a real chip leaves unknown at power-up, such as registers and memory, comes from `random()`. Nothing else
  may be random, so a run with the same `--seed` gives the same result.
- No global or static state that changes: two copies of the part in one circuit must not see each other.
- A feature that is not simulated says so with `warn("not-simulated", ...)` when a program or a circuit uses it,
  instead of doing something wrong in silence.

How the code looks:

- C++20, four spaces, lines up to 120 characters.
- Types in `CamelCase`, functions and variables in `snake_case`, members end in `_`, constants start with `k`.
- Everything of the part in an anonymous namespace, then `THESEUS_MODULE("name", Class, kPins)`.
- Comments in plain English that say why, not what the next line does. Names of registers and bits as the
  datasheet writes them.

## Processors and microcontrollers

On top of the rules above:

- The program comes from an `image` parameter, an Intel HEX file read with `theseus/image.h`, as the free
  assembler or compiler of the chip writes it. Fuses and configuration words that the HEX carries are taken
  from it, and parameters may override them, with the values a programmer would write.
- Cycles as the manual counts them, with the clock as the datasheet allows.
- `debug()` returns a `CpuDebug` with the registers, the program counter and the instruction counter, and the
  CPU calls `starting()` or `stop_before()` at the start of each instruction, so that the debugger can step it
  and stop at breakpoints.
- `spaces()` names its address spaces, and every read and write of an instruction goes through `touching()`, so
  that watchpoints work.
- `memories()` lists its flash, RAM, EEPROM and registers for the viewers.
- A disassembler in `modules/cpu/disassemble/<family>.h` writes the instructions as the free assembler of the
  chip takes them. `disassemble()` passes its result through `stepped_over()` with the names of the calls and of
  the instructions that repeat themselves, so that Step over runs past them.
- If the chip needs a tool that Theseus does not run yet, add it to `firmware/firmware.cpp`, found on the path,
  and name it in the manual under Programs.

## Tests

Every module comes with tests, and `make test` passes with them, with no new warnings.

- Logic chips: cases in `tests/parts.cpp`, written from the function table of the datasheet, edges and
  forbidden states included.
- Processors: a test program in `tests/<family>/`, built by the free tools of the chip during the build when
  they are installed and skipped when they are not. It runs every instruction group and every peripheral the
  module has, and checks the results, the flags and the cycle counts against the manual.
- Analog parts: the values of the datasheet's electrical characteristics, in `tests/analog.cpp`.
- `theseus-symbols --check` finds no problem in the new symbol, and the module passes the abuse test, which
  treats every part badly on its own.

## Documents

- Add the part to the list in `docs/devices.md`.
- A processor or a complex chip gets a section under Chips in `docs/manual.md`: what it runs, what form its
  program takes, what it simulates and what it leaves out.
- An example in `circuits/examples/<name>/` is welcome: the project and the sources of its program, never the
  program built from them.
- Write for the users of Theseus: short paragraphs, lists and steps, and nothing about how the part was made.

## Sign-off

Each commit carries a sign-off line, which `git commit -s` adds:

```
Signed-off-by: Your Name <you@example.com>
```

With it you state that:

1. You wrote the contribution yourself, or have the right to give it, and it holds nothing taken from code
   under other terms.
2. You give it under the GNU AGPL 3.0 or later, as the rest of Theseus.
3. You also give the holder of the copyright of Theseus, who keeps the repository at
   https://github.com/MockbaTheBorg/Theseus, and anyone that holder passes this right on to, a worldwide,
   royalty-free, non-exclusive and irrevocable license to use, copy, change and hand out the contribution, and
   to license it under other terms as well, commercial ones included.
4. You keep the copyright of your contribution, and may use it as you like.
5. You know that the contribution and the sign-off, with your name and address, are kept in public for good.

Use your real name. A pull request without a sign-off on every commit cannot be taken.

## The pull request

- One commit or a few, each with a message that says what changed for the user.
- In the description: the part, the documents used, what is left out, and how it was tested.

Before sending it, check:

- [ ] The module folder holds `module.json`, the code if needed, and `symbol.kicad_sym`.
- [ ] The header comment names the sources and what is left out.
- [ ] No code from other simulators or emulators, and no binaries or ROMs.
- [ ] Builds on Linux; uses only the C++ standard library and the SDK.
- [ ] Tests added, and `make test` passes.
- [ ] `docs/devices.md` lists the part; the manual has its section if it needs one.
- [ ] Every commit has its `Signed-off-by` line.
