<picture>
  <source media="(prefers-color-scheme: dark)" srcset="logos/theseus-wordmark-right-light.svg">
  <img alt="Theseus" src="logos/theseus-wordmark-right.svg" width="420">
</picture>

An electronic circuit designer and simulator that works at the level of real pins and real delays, with
the goal that a design which works here also works on the bench. Chips are modules; the program itself
knows only primitives.

- Schematic, protoboard and printed circuit board editors; all three run.
- Event-driven digital engine with the delays of the datasheets, and an analog engine where a circuit needs it.
- CPUs that run their real programs cycle by cycle: Z80, the 8051 family, PICs, AVRs and MSP430s, with a debugger.
- Bench instruments: oscilloscope, logic analyzer, signal generator, bench supply, serial terminal, meters.
- Plots on the schematic: frequency response, DC sweeps, the state of rest and the curves of transistors.
- Build sheets for protoboards, Gerber, drill and KiCad files for boards, and an autorouter.
- Warnings for timing violations, overloads, wrong voltages and wiring errors.

See the [list of devices](docs/devices.md).

<table>
  <tr>
    <td width="50%"><img src="docs/images/schematic.png" alt="Schematic of a Z80 computer while it runs"></td>
    <td width="50%"><img src="docs/images/protoboard.png" alt="The same computer wired on protoboards"></td>
  </tr>
  <tr>
    <td>A Z80 with a PIO runs its program on the schematic: the LEDs light as they would on the bench.</td>
    <td>The same circuit on protoboards, placed and wired by Theseus, ready to build from its build sheet.</td>
  </tr>
  <tr>
    <td><img src="docs/images/pcb.png" alt="Printed circuit board of the same computer"></td>
    <td><img src="docs/images/oscilloscope.png" alt="Oscilloscope with four channels"></td>
  </tr>
  <tr>
    <td>Its printed circuit board, laid out by the router with round corners and teardrops.</td>
    <td>The oscilloscope shows a sweep, its filtered copy, bursts and their trigger.</td>
  </tr>
</table>

## Download

Theseus has no installer. Download the package of a release, extract it into a folder of your own and start the
program there. To remove Theseus, delete the folder.

- Windows: the `.zip`. Start `theseus-gui.exe`.
- Linux: the `.tar.xz`, with Qt in it. Start `theseus-gui`. Help > Theseus in the menu of the desktop adds it to
  the menu, with its icon, and opens `.theseus` files with a double click. The package needs a Linux as new as the
  one it was built on; on older ones, build Theseus as below.

To build the programs of the examples, install the tools that the [manual](docs/manual.md#programs) lists and put
them on the path.

## Build

Needs CMake 3.25, Ninja and a C++20 compiler, on Linux. The graphical program also needs Qt 6.5
(`qt6-base-dev`), and its SVG plugins (`qt6-svg-plugins`) to show its logos; without Qt only the command line is
built. With `libpulse-dev` loudspeakers can be heard.

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

Or, from the top folder, with `make`: `make` builds, `make test` runs the tests, `make examples` makes the
programs of the examples whose sources changed (`make examples-all` all of them), and `make extras` those of
`extras/`. `make help` lists the rest. Settings such as the folders of Qt can be kept in `local/make.mk`.

To make the Linux package, with Qt from the Qt archive of the same version (patchelf is needed too):

```
tools/linux-dist.sh ~/Qt/6.10.2/gcc_64
```

To make the Windows zip on Linux, install MinGW-w64 (`g++-mingw-w64-x86-64-posix`), and Qt for Windows of the
same version as the Qt of Linux, its MinGW build. Then:

```
tools/windows-dist.sh ~/Qt/6.10.2/mingw_64
```

The packages are written into `build-linux` and `build-windows`.

`extras/` has demonstration computers that need ROMs from elsewhere: Grant Searle's Z80 boards with BASIC and
CP/M, and BASIC-52. They are optional: `-DTHESEUS_EXTRAS=ON` adds their tests. See
[extras/README.md](extras/README.md).

## Run

```
build/theseus-gui circuits/examples/ujt-oscillator/ujt-oscillator.theseus
```

Press F5 to run. Rest the mouse at the left edge for the parts drawers and at the right edge for
properties and messages. Shift+F1 lists keys and mouse actions. Started without a project,
`theseus-gui` asks for one. `build/theseus` without arguments lists the command line options.

## Documents

- [Manual](docs/manual.md)
- [Devices](docs/devices.md)
- [Module API](docs/module-api.md)
- [Contributing a part](CONTRIBUTING.md)
- [Third-party code](THIRD_PARTY.md)

## License

GNU AGPL, version 3 or later. See `LICENSE`.
