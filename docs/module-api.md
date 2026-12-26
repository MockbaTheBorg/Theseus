# Theseus module API, version 1

Modules must be rebuilt when the SDK changes.

## What a module is

A module is a folder with a `module.json` file and, if needed, native code. The core
contains only primitives: voltage sources, ground, clock, resistor, button and table-driven gates.
Every chip and instrument is a module, found by scanning the `modules` folder.

```
modules/
  cpu/z80/            module.json  z80.cpp ...
  memory/sram628128/  module.json  sram.cpp
  ttl/74ls32/         module.json              (no code)
```

Primitives are generic: a flip-flop or a transistor may become one, a 74LS74 or a 2N2222 may
not. A primitive has no part number, package or datasheet timing; a module supplies those.
Primitives exist for speed as well as convenience. The simulator knows what they do, so it can
work ahead when a run starts: gates are flattened into one table, and clock signals that pass
through buffers are computed from the period instead of simulated edge by edge. Native modules
are called for every change they ask to see.

| Behavior | Use for |
|---|---|
| `gates` | Combinational chips: a list of gates with delays |
| `analog` | Transistors, amplifiers, regulators and the like: a list of devices, see below |
| `native` | Anything else: CPUs, memories, interfaces, instruments |
| `subcircuit` | Parts with a schematic inside, see below |
| `sources` | Batteries and power supplies: a list with `plus` and `minus` pins, `volts` (a number or a parameter) and optionally `on` (a parameter) |

### Subcircuits

A subcircuit is a schematic inside of a part. Its contents belong to the project file, under
`subcircuits`: a title, optionally a footprint and the library part it was made from, the `pins` as
`[number, name, type]`, and a sheet like the main one. A part with the module `sub:KEY` is made of the
contents with that key, so several parts can share them.

A library part with `"behavior": {"subcircuit": true}` has only pins and a footprint. It gets empty
contents of its own when it is placed. The EPM7064S and EPM7128S are such parts: pin N in Theseus is
pin N of the chip, but nothing of the chip itself is simulated.

Before a simulation starts, all contents are put into one circuit. Part `U1` inside of `U5` is called
`U5/U1` there, and so are its nets, unless they are connected to a pin.

## module.json

| Key | Meaning |
|---|---|
| `api` | API version: 1 |
| `name`, `title` | Unique name used in circuits, and a description |
| `pins` | In index order: `name`, package `number`, `type`. `"A[0..15]"` with a list of numbers defines sixteen pins |
| `params` | Parameters with `default`, and optional `values`, `help`, `unit`, and `min` and `max` for numbers such as `"4k7"`. Values outside are refused everywhere. `"menu": true` offers a parameter with `values` in the right-click menu of the part, with `labels` as their texts if given; `"looks": true` marks one that only changes the picture, so it can change while the circuit runs. `"file": true` marks a file name relative to the project; with `"pieces": true` as well, the library adds `offset` and `lanes`, and `load_image(file, memory, piece_of(params.values))` loads only the part of the image that belongs to this chip |
| `behavior` | `{"native": "module.so"}`, `analog`, both, or `gates` with `tplh`, `tphl` and `floating` |
| `logic` | Logic family of the pins, see "Digital pins in analog circuits" |
| `drawer`, `prefix` | Where the part is kept, and the letters of its reference |
| `kicad` | Names of the KiCad symbol and footprint. `tools/import_symbols.py` copies the symbol next to `module.json`; a part without one is drawn as a box. The footprint tells how the part plugs into a protoboard: `DIP-N_W...`, `TO-92`, `TO-220`, `TO-18`, parts with two pins and `_P...mm`, and a few others. Printed boards also know `SOIC`, `SSOP`, `TSSOP`, `TQFP`, `LQFP`, `PLCC`, `PinHeader_2x..` and `IDC-Header_2x..`, `R`/`C`/`L`/`LED`/`D` in sizes 0603, 0805 and 1206, `D_SOD-123`, `D_SMA`, `SOT-23` and `SOT-223`. Parts without one stand beside the board |
| `packages` | Other packages the part comes in, after the footprint of `kicad`, which is the first and the usual one: `[{"footprint": "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm", "numbers": {"A0": 2, "NC": null}}]`. `numbers` gives the pads of the pins whose numbers differ in this package; `null` means the pin has no pad there, and two pins may share a pad, as on an adapter that ties pins together; both then join the net of that pad. When one of them is a `power` or `ground` pin, the pad takes its supply, and the others need no connection on the board, whatever the sheet joins them to: an adapter that ties an input high or low. A module without a footprint in `kicad` takes the first entry of `packages` as its usual one, map included. On a printed board each part chooses its package in Properties, and the board's Packages setting gives every part its first through-hole or surface mount one. A pin that the sheet connects but whose package leaves it without a pad is reported. The schematic and the simulation do not change |

Pin types: `in`, `out`, `tristate`, `bidir`, `open_collector`, `passive`, `power`, `ground`, `nc`, and
`sense` for the inputs of instruments, which disturb nothing and may stay open.
A `power` pin may give its limits, such as `"volts": [4.75, 5.25]`; without them 4.5 to 5.5 V is
assumed. `"isolated": true` marks pins that have nothing to do with the chip's own ground, like the LED
of an optocoupler. `"rests": "high"` or `"low"` marks an input with a pull resistor inside, which may stay open.
`"analog": true` marks a digital pin that the module's own `analog` devices drive too, such as the output of a
DAC on a port pin: its net is always solved as analog.
Delays are `[min, typ, max]` in nanoseconds. Active-low pins have no mark in their name; the
datasheet defines the polarity.

The pin list is repeated in native code, and the loader refuses a module when the two differ.

## Signals

| Level | Meaning |
|---|---|
| `Low`, `High` | Valid |
| `SettlingLow`, `SettlingHigh` | Heading to this value, but not valid yet |
| `Z` | Nothing drives the net |
| `X` | Unknown, or two outputs are fighting |

Settling levels are how access times work. When its address changes, a memory immediately
drives the new data as *settling* and makes it valid after the access time. A CPU that samples
too early still receives the right value, as real chips usually do, and a warning is recorded.
In strict mode it receives corrupted data.

Each output drives with a strength: `Supply` beats `Strong`, which beats `Weak` (a pull-up).
Two strong outputs that disagree for 10 ns or more are reported as a bus conflict.
`others(pin, strength)` gives the level that the other drivers of a pin's net make, without the module's own,
and the strength of the strongest of them. It serves parts that pass a level on, as a resistor between two
buses does.

## Power

Before a run, and whenever a source changes, the core works out the voltage between all supply nets.
A chip runs while each of its `power` pins gets at least 80 % of its lower limit. Otherwise it drives
nothing, and its module receives no calls. When power returns, the module is created anew and
`start()` is called again. Only memories marked `nonvolatile` in `memories()` keep their contents.
A supply net reads as high above 1 V from its ground, and as low otherwise.

## Time

Time is a 64-bit count of picoseconds. Nothing depends on a global clock or a maximum
frequency. Any number of clocks may run together.

Delays come from the datasheet and are chosen by the corner of the run: minimum, typical or
maximum. Datasheets often give maximums only. The other corners are then estimates, and the
module source must say so.

- `Inertial` (default): a new value cancels pending ones, so pulses shorter than the delay vanish.
- `Transport`: pending changes still happen. Use it for clocked outputs and buses.

## Life of a native module

```cpp
#include "theseus/module.h"
using namespace theseus;

enum { D, CLK, Q };
static const char *const kPins[] = {"D", "CLK", "Q"};

class FlipFlop : public Module {
  public:
    explicit FlipFlop(const Params &) {}
    void start() override { sensitive(CLK, Edge::Rise); }
    void on_change() override {
        bool d = sample(D, 1, ns(20), "setup", "D changed too close to the clock");
        drive(Q, d, Delay{5, 13, 25}.at(corner()));
    }
};
THESEUS_MODULE("my-flipflop", FlipFlop, kPins)
```

| Call | When |
|---|---|
| constructor | Parameters are read. Throw on a bad value |
| `start()` | Power is applied. Set sensitivities and first outputs |
| `on_change()` | Sensitive pins changed. All changes of one instant arrive in one call |
| `on_event(tag)` | Time requested with `schedule()` has come |
| `on_input(channel, bytes)` | The user typed, pressed or turned something |

Rules:

1. Keep all state in the object. No globals: a circuit may contain ten of the same chip.
2. Power-up contents are undefined. Fill them with `random()`, which is reproducible.
3. Ask only for the edges that matter, and drop them while idle. This is what makes a
   simulation fast. The 6850 ignores its clock until a start bit arrives.
   A chip that needs only one edge of its clock asks for `Edge::Rise` or `Edge::Fall`: the simulator then
   passes over the other one.
4. Report violations with `warn`, `require` or `sample`. Repeated ones are counted, and the
   worst margin is kept.
5. Never block, and never draw. Send data to the user interface with `emit(channel, bytes)`.

## Programmable chips

Nothing in the API is specific to one CPU:

- A multiplexed bus uses `drive_bus`, `fill_bus` and strobes, as any chip.
- Internal flash, RAM and timers live in the module; `memories()` shows them. Pull-ups are `Weak` drives.
- ADC and comparator pins use `voltage()` and `compare`.
- A CPU may offer to read its memory without the pins, as an option for speed. During a read over the pins,
  `stored_byte(first_data_pin, false)` gives the byte that answers, if it is one of an EPROM or a static RAM with
  its data pins in order; during a write, `stored_byte(first_data_pin, true)` tells whether a RAM takes it. The byte
  may be used until `*version` changes; what else selects memories, the CPU has to watch itself. See `z80.cpp`.
- A CPU whose clock is far above its pin activity runs in batches, and schedules only pin changes and
  peripheral events.

Two optional interfaces serve every chip the same way:

- `memories()` lists memories for viewers and editors.
- `debug()` returns a `CpuDebug`: named registers of any width, the program counter, and an
  instruction counter that gives single-stepping.

`CpuDebug` also gives the program as the chip sees it: `code(address)` is a word of the code space, or -1
where the chip cannot know it (a CPU with external memory remembers what it read from the bus),
`code_size()`, `code_digits()` and `disassemble(address)`, which returns the text and length of one
instruction. Disassemblers live in `modules/cpu/disassemble`. `Instruction::over` marks a call, or an
instruction that repeats itself, which Step over runs to its end; `stepped_over(instruction, {"call", "rst"})`
sets it from the name of the instruction. For breakpoints and steps a CPU calls
`starting(address, instructions())` each time it begins an instruction; the debugger does the rest, and the
call costs one test while no debugger watches. The simulator stops after the event that asked for it, so the
instruction must do its work in a later event. A CPU that does a whole instruction in one event calls
`stop_before(address, instructions())` before it begins, with the count of the instructions done so far: when
it returns true, the CPU leaves the instruction alone until its next clock, and then calls it again, which lets
it pass.

For watchpoints a CPU names its address spaces in `spaces()`, such as `{"memory", "I/O"}`, and calls
`touching(space, address, size, write, value)` for every byte or word that an instruction reads or writes, with
the value, or -1 when a bus brings it later. Fetching the instructions does not count, and neither does what
DMA or other peripherals move. The CPU stops before its next instruction, and `hit` tells which access it was.

## Analog devices

`behavior.protoboard` lets a module on a row of pins, such as an LCD, plug into a protoboard: `pins` lists the pin
numbers along the header, `down` makes it run downwards instead of to the right, `more` adds further headers as `{"pins": [...], "at": [x, y]}` with the place of their first pin in pitches from pin 1, and `board` gives the board in mm:
`{"size": [w, h], "pin1": [x, y], "window": [left, top, right, bottom]}` from its top left corner, with the display in
the window. With `param`, `boards` gives one such board for each value of that parameter.
`modules/serial/i2c_target.h` is the I2C bus for chips that answer to an address.

`behavior.analog` is a list of devices. Each has a `type`, the `pins` it connects to, and values; a value
such as `"$ohms"` is taken from the parameter of that name. A name in `pins` that is not a pin of the
part makes a node inside it.

```json
"behavior": {
  "analog": [{"type": "npn", "pins": ["C", "B", "E"], "is": 6.7e-15, "bf": 300, "vaf": 74}]
}
```

| Type | Pins | Values |
|---|---|---|
| `resistor` | two | `ohms`, `watts` |
| `potentiometer` | end, wiper, end | `ohms`, `position` in percent |
| `crystal` | two | `hertz`, `q`, `load` in farads |
| `capacitor` | two | `farads`, `volts` (limit), `polar` |
| `inductor` | two | `henries`, `ohms` |
| `diode` | anode, cathode | `is`, `n`, `rs`, `cj`, `tt`, `breakdown`, `max_amperes`, `watts`; or `volts` at `amperes` instead of `is`; `series`: ohms of a resistor in the same body; `"light": true` makes it glow, fully at 10 mA |
| `coupler` | anode, cathode, collector, emitter | those of `diode`, and `ratio`, `delay` in seconds; `shift`: a photodiode gives current down to so many volts below zero |
| `npn`, `pnp` | collector, base, emitter | `is`, `bf`, `br`, `vaf`, `ikf`, `ise`, `ne`, `cje`, `cjc`, `tf`, `tr`, `breakdown`, `max_amperes`, `watts` |
| `nmos`, `pmos` | drain, gate, source | `vto`, `kp`, `lambda`, `cgs`, `cgd`, `is`, `max_amperes`, `max_gate`, `watts` |
| `clamps` | pin, negative and positive supply | the protection diodes of a CMOS input |
| `ujt` | emitter, base 1, base 2 | `rbb`, `eta`, `is`, `n`, `rs`, `modulation`, `transit` |
| `opamp` | plus, minus, output, positive and negative supply | `gain`, `bandwidth`, `slew`, `low_swing`, `high_swing`, `ohms`, `max_amperes`, `offset`, `bias`, `input_ohms`, `supply`, `low_input`, `high_input`, `least`: volts of supply |
| `comparator` | as `opamp`; open collector | `offset`, `bias`, `response`, `max_amperes`, `ohms`, `supply`, `high_input`; `high_ohms` makes the output push-pull |
| `regulator` | input, output, common | `volts`, `dropout`, `ohms`, `max_amperes`, `common_amperes`, `watts`, `max_input`, `negative`; `efficiency` of a converter that takes less current than it gives |
| `shunt` | cathode, anode, reference | `volts`, `spread`, `siemens`, `delay`, `saturation`, `bias`, `max_amperes`, `max_volts`, `watts` |
| `current` | from, to | `amperes`, and `needs`: the volts below which the current ends |
| `switch` | two | `ohms`, `off_ohms`, `max_amperes`, and `control`: the pin that closes it while high; or `position` and `at`: closed while the parameter `position` is the number `at` |
| `mirror` | reference pin, common | keeps the reference pin at `volts` behind `ohms`, or at the pin `follow` plus `volts`, and copies the current that leaves it; `outputs` is a list of `{"pins": [from, to], "ratio", "needs", "drop", "control"}`, where `needs` is the voltage below which a copy fades and `control` the pin that switches it; the voltage of the pin `by` scales the copies, from nothing at `by_none` to all at `by_full` |
| `transfer` | input, its common, output, its common | `gain`, `volts` to add, `ohms`; repeats a voltage elsewhere without a connection |
| `generator` | plus, minus | `shape`, `hertz`, `amplitude`, `offset`, `ohms` |
| `meter` | two | `ohms`, `unit` (`V` or `A`) |
| `compare` | two | `out`: a pin that is high while the first is above the second; `volts` to add, `hysteresis` |

Units are volts, amperes, ohms, farads, henries, seconds and watts without prefixes. Names of transistor
and diode values are those of SPICE.

Chips that mix both worlds have `native` and `analog`. `"internal": ["HIGH", "LOW"]` adds pins to the native
code that the part does not have outside; `compare` drives them, and `switch` obeys them. The NE555, the
CD4066 and the LTC1043 are small examples.

Native code can also read voltages. `watch_voltage(pin, true)` asks for calls of `on_voltage()` whenever a
voltage has moved, and `voltage(pin)` reads it. `is_analog(pin)` tells whether the net is solved at all.
A pin with devices that the code must read has the type `sense`.

`"display": {"type": "segments", "digits": 4, "area": [x, y, x, y]}` shows digits inside of the symbol, in hundredths
of a millimetre from its origin. The diodes with `"light": true` are the segments a to g and the point of each digit, in
the order of the list; `"shapes": ["bc", ...]` names the segments of each digit, `.` the point, for digits that lack some, such as the 1 of a clock. With the type `rgb` the area glows in the mix of three brightnesses, red, green and blue, from 0 to 255: those of the first three diodes with `"light": true`, or the same message on the channel `light` from native code. With the type `dots` the part answers the input `look` by a message on the channel `frame`:
columns (two bytes, the low one first), rows, width and height of a character or 0, backlight, and then the darkness
of each dot from 0 to 255, row by row. If the input has a byte, a part may send a `text` instead. The type `pixels` is a colour screen, such as a TFT: the same `frame`, with 0 for the character size and three bytes, red, green and blue, for each dot. Native code may emit 16-bit samples, 48000 for each second, on the channel `sound`.

Other keys of `behavior`: `"wheel": {"param", "step", "min", "max"}` lets the mouse wheel turn a parameter
while the circuit runs. `"turns": true` makes the wheel send its clicks to the input `turn` as text, such as `-2`,
and `"press": true` makes a click send 1 and 0 to the input `press`. `"either": true` marks parts that have a digital and an analog form, such as a
resistor.

`"selector": {"param", "contacts": ["A", "C"], "stop"}` makes a switch with several positions: a click or the wheel
sets the parameter `param` from 1 to the number of contacts, and the sheet turns the lever of the symbol, its last
line of two points, to that contact. `stop` names a parameter that ends the turn earlier.

`"instead": {"param": "output", "behavior": {"fixed": {...}}}` replaces the whole `behavior` while the parameter has
that value. The 7805 becomes a source that way.

`"oscillators": [{"in": "OSC1", "out": "OSC2"}]` names the inverters inside of native chips that can drive a
crystal; add `"biased": true` when the chip has the resistor between them. Inverting `gates` and `unbuffered`
inverters need no entry.

### Symbols

`"kicad": {"symbol": "Library:Name"}` names a symbol that `tools/import_symbols.py` copies. `"names"` and
`"shapes"` in the same entry correct its pins. Parts that KiCad does not have are drawn by
`tools/draw_symbols.py`, in the same format; a symbol from KiCad's editor, saved as `symbol.kicad_sym` beside
`module.json`, works too. Without any symbol the part is a plain box.

The `Reference` and `Value` properties of a symbol place the part's reference and value, with their size,
`justify` and `hide`, as in KiCad. The texts turn with the part but still read from left to right. A part turned a
quarter, and a unit of supply pins, place them by themselves: above and below the body.

Modules that look the same share one file: `"symbol": "lm2904"` draws the module with
`modules/symbols/lm2904.kicad_sym`, and its own `symbol.kicad_sym`, if any, is not used. Pins still match by
number, so the shared drawing must have every pin of each module that uses it. The scripts leave shared symbols
alone; they are kept by hand, in `theseus-symbols` or any editor. `theseus-symbols --check` reports a shared
symbol that no module uses.

Chips made of plain gates or amplifiers are drawn from primitives: one unit, such as one NAND gate, in
`modules/symbols/primitives`, made by `tools/import_symbols.py` from a unit of a KiCad symbol. Its pins are
numbered by role, the inputs from top to bottom and then the outputs. `"symbol": {"use": "nand2"}` draws the
chip with one copy for each unit and a supply unit from `power.kicad_sym`:

- `"units"` gives the pins of each unit in role order, by name or number. Modules with `gates` need none: each
  gate is a unit, its inputs and then its output.
- `"power"` gives the supply pins, positive first; by default the first pin of type power and the first of
  type ground. `[]` leaves the supply unit out. The supply unit shows the names that module.json gives.
- Pins of type `nc` that no unit and no supply list name are hidden in unit 1.
- `"names": true` shows the pin names of module.json in every unit, for primitives whose pins have names,
  such as an oscillator; by default only the supply unit does.
- `"power_use"` names the drawing of the supply unit, `power` by default; amplifiers use `opamp-power` and
  `comparator-power`, as in `{"use": "opamp", "power_use": "opamp-power", "units": [["3", "2", "1"],
  ["5", "6", "7"]], "power": ["8", "4"]}`.

A CMOS and a TTL chip with the same gates share one drawing this way, whatever their pin numbers.

The `generator` of a symbol file tells where it comes from: `theseus_import_symbols` and
`theseus_draw_symbols` for the two scripts, `theseus_symbols` for symbols made or edited by hand. A script
writes only files that are new or that name it, unless it is given `--force`.

### Which nets are analog

The loader decides. A net is analog when an analog device is connected to it, except where a digital form
gives the same answer: pull-up and pull-down resistors, and capacitors across a supply. All other nets
stay in the digital engine and cost nothing extra.

### Digital pins in analog circuits

A digital output on an analog net is a voltage behind a resistance, and an input reads the net through its
thresholds. Both come from the logic family: `"logic": "hct"` in `module.json` names one from
`modules/logic_families.json`. An object changes single values, `"logic": {"family": "cmos", "max_low": 0.002}`,
and a pin can have a `logic` object of its own. An output that gives more than `max_low` or `max_high`
is reported, and so is an input that stays between its limits.

An `open_collector` pin with `"stands": 30` may be pulled up to 30 V, whatever the supply of the chip is.

### Inverters without buffers

Chips such as the CD4069 are fast logic in one circuit and amplifiers in the next. `unbuffered` in `behavior`
lists such inverters:

```json
"unbuffered": {
  "inverters": [{"in": "1A", "out": "1Y", "plus": "VDD", "minus": "VSS"}],
  "vto": 1.5, "kp_n": 0.0007, "kp_p": 0.0007, "lambda": 0.06, "cgs": 1.5e-12, "cgd": 6e-13, "load": 4e-11
}
```

Where the input of one is on an analog net, or a resistor joins its input and output, the loader replaces it by
two transistors with these values and leaves out its gate. Native code goes on reading the input, but no longer
drives the output. All other inverters stay digital.

## User interface channels

| Channel | Direction | Content |
|---|---|---|
| `tty` | both | Raw bytes. VT100 emulation belongs to the interface, not to the module |
| `press` | in | 1 closes a button, 0 opens it |
| `look` | in | The window asks a probe or an LED for news, several times per second |
| `reading`, `light` | out | Answers: what a probe measured; the brightness of an LED since the last question, one byte |
| `frame` | out | Contents of a display, as an answer to `look` |
