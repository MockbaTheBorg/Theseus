# Theseus manual

1. [Getting started](#getting-started)
2. [Menus and keys](#menus-and-keys)
3. [Schematics](#schematics)
4. [Connectors](#connectors)
5. [Supplies](#supplies)
6. [Subcircuits](#subcircuits)
7. [Protoboards](#protoboards)
8. [Printed circuit boards](#printed-circuit-boards)
9. [Running a circuit](#running-a-circuit)
10. [Analog circuits](#analog-circuits)
11. [Plots](#plots)
12. [Instruments](#instruments)
13. [Debugger](#debugger)
14. [Programs](#programs)
15. [Chips](#chips)
16. [Example circuits](#example-circuits)
17. [Extras](#extras)
18. [Symbol editor](#symbol-editor)
19. [Command line](#command-line)
20. [Tests](#tests)

## Getting started

Every circuit lives in a project folder. The folder holds:

- a `.theseus` file, which is JSON with one item per line;
- a `memory` folder with the contents of its memory chips;
- the sources of its programs.

To open a project:

```
build/theseus-gui circuits/examples/ujt-oscillator/ujt-oscillator.theseus
```

Started without a project, `theseus-gui` asks for one: a recent project, another one, or a new one in a new folder.

Theseus is not installed. Extract its package into a folder of your own and start `theseus-gui` there, or
`theseus-gui.exe` on Windows. The examples are in its `circuits/examples` folder. To remove Theseus, delete the
folder.

On Linux, Help > Theseus in the menu of the desktop puts Theseus into the menu of the desktop, with its icon, and
`.theseus` files then open in it with a double click. The entry points to the folder Theseus runs from: after
moving the folder, choose it again. Choose it once more to take the entry away.

In the window:

- Rest the mouse at the left edge for the parts drawers.
- Rest it at the right edge for properties and messages.
- Shift+F1 lists all keys and mouse actions.
- F5 runs the circuit that is shown.

Colours are JSON files. Preferences > Colours > Edit these colours makes a copy of your own.

## Menus and keys

The menus follow the order of the work:

- **File**: projects, and Export and Import for other programs and for the factory.
- **Edit**: undo, the clipboard, selecting, moving and turning, locking, properties, finding a part.
- **View**: the schematic, the protoboard and the printed circuit board, zoom, grid, panels and instruments.
- **Place**: what can be put in the view that is shown. Its submenu "While drawing" lists what can be done while a
  wire or a track is on its way.
- **Route** and **Board**: the printed circuit board only. Route lays and tidies tracks and arranges the parts.
  Board has its settings, its copper layers, its net classes and its looks.
- **Simulate**: run, stop, speed and the debuggers.
- **Tools**: the design check, the programs, the wires to cut and the symbol editor.

A right click shows the commands for what is under the mouse, and while drawing, those of the drawing.

Each key does the same in every view. Where a view has no such thing, the key does nothing there, and the
command is not in its menus. Help > Keys and mouse lists the keys as below, with what the mouse does.

File:

| Keys | Command |
| --- | --- |
| `Ctrl+N` | New project |
| `Ctrl+O` | Open |
| `Ctrl+S` | Save |
| `Ctrl+Shift+S` | Save as |
| `Ctrl+E` | Export for this view |
| `Ctrl+Q` | Quit |

Edit:

| Keys | Command |
| --- | --- |
| `Ctrl+Z` | Undo |
| `Ctrl+Shift+Z` `Ctrl+Y` | Redo |
| `Ctrl+X` | Cut |
| `Ctrl+C` | Copy |
| `Ctrl+V` | Paste |
| `Ctrl+D` | Duplicate |
| `Del` | Delete |
| `Ctrl+A` | Select all |
| `M` | Move |
| `R` | Rotate |
| `X` | Mirror |
| `E` | Properties |
| `Esc` | Cancel |
| `Ctrl+F` | Find part |
| `U` | Select the net |
| `Ctrl+L` | Lock or unlock the parts (printed circuit board) |

View:

| Keys | Command |
| --- | --- |
| `Ctrl+1` | Schematic |
| `Ctrl+2` | Protoboard |
| `Ctrl+3` | Printed circuit board |
| `Ctrl+Shift+L` | Reload symbols |
| `Home` | Zoom to fit |
| `Shift+Home` | Zoom to the selection |
| `G` | Grid |
| `Ctrl++` `Ctrl+=` `F1` | Zoom in |
| `Ctrl+-` `F2` | Zoom out |
| `F3` | Parts |
| `F4` | Tools |
| `F6` | Control panel |

Place:

| Keys | Command |
| --- | --- |
| `A` | Part (schematic and protoboard) |
| `W` | Wire (schematic and protoboard) |
| `Shift+W` | Flat wire (protoboard) |
| `/` | Flip wire corner |
| `L` | Label (schematic) |
| `Q` | Pin left open (schematic) |
| `T` | Text |
| `D` | Via (printed circuit board) |
| `H` | Mounting hole (printed circuit board) |
| `N` | Next part of the schematic (protoboard) |
| `P` | VCC (schematic and protoboard) |
| `Shift+P` | GND (schematic and protoboard) |
| `W` | Track (printed circuit board) |
| `V` | Other side (printed circuit board) |
| `Return` `Enter` | End here |
| `Backspace` | Take back the last segment |
| `End` | Finish the track to its pad (printed circuit board) |
| `PgUp` | To the front (printed circuit board) |
| `PgDown` | To the back (printed circuit board) |
| `,` | Narrower track (printed circuit board) |
| `.` | Wider track (printed circuit board) |

Route:

| Keys | Command |
| --- | --- |
| `Ctrl+R` | Route the missing connections (printed circuit board) |
| `Ctrl+Shift+R` | Route all again and move parts (printed circuit board) |

Simulate:

| Keys | Command |
| --- | --- |
| `F5` | Run |
| `Shift+F5` | Stop |
| `Ctrl+F5` | Power off and on |
| `F9` | Compute the plots (schematic) |

Tools:

| Keys | Command |
| --- | --- |
| `F8` | Check design |
| `F7` | Make the programs |

Help:

| Keys | Command |
| --- | --- |
| `Shift+F1` | Keys and mouse |

## Schematics

Take parts from the drawers and wire them on the sheet. Instruments are parts too, in the drawer "Instruments".

- Alt+drag a part to place a copy of it.
- W draws a wire, and so does a click on an open pin. Each click makes a corner; / flips the next one.
- Right click a chip and choose "Place supply pins" to put its supply pins on the sheet.
- The parameters of a part are in its properties. Some also appear in its right-click menu.

While a wire or a track is drawn, the same keys work on the schematic, the protoboard and the printed circuit
board:

- Enter ends it where the mouse is. So does a double click.
- Backspace takes back the last piece.
- Esc drops it.
- A right click opens a menu with all of these.

## Connectors

The drawer "Connectors" has the places where wires join a circuit from outside, and jumpers.

- **Solder pad**: one pin, to solder a wire to. On a printed circuit board it is a round pad with
  a hole, or a test point.
- **Pin header**: one row of 1 to 20 pins, or two rows of 2 to 20.
- **Jumper**: pins with shunts on them, in a row of 2 or 3, or in two rows of 2 to 10.
- **DE-9**: the connector of a serial port, with pins, lying at the edge of the board. Its shell is pin 0.
- **Barrel jack**: the jack for the plug of a power supply: tip, sleeve and the switch that opens when the plug
  goes in.

Pads, headers and these connectors do nothing while the circuit runs: they only join their nets.

### Sizes

A header or a jumper is in the drawer once. Choose its size in its properties: 1x04 is one row of four pins,
2x05 two rows of five. A part keeps its wires on the pins that are still there when its size changes.

Pins in two rows are numbered across: 1 and 2 face each other, then 3 and 4.

### Jumpers

The parameter "shunts" lists the pairs of pins that shunts join, such as `1-2`, or `1-2,5-6` in two rows. Leave
it empty for none.

- A shunt joins its two pins as a wire does, but only while the circuit runs. The schematic and the boards keep
  the two nets apart, so no copper joins them.
- Click a jumper to move a shunt. In one row, a click on an end pin puts the shunt on that pair or takes it off,
  and a click on a middle pin moves it along. In two rows, a click puts a shunt on the pair that was clicked, or
  takes it off.
- The right-click menu of a jumper lists all its places, under Shunts.
- While the circuit runs, moving a shunt starts it again, as if the power were off while you moved it.

### On boards

- On a protoboard, a header of one row plugs in across the strips. Wires may end on its pins, as Dupont wires
  do: they join the strip of the pin.
- A header of two rows would join its pins in the strips. It stands beside the boards, and wires go to its pins.
- On a printed circuit board, headers and jumpers get the usual 2.54 mm footprints, and pads a 2.5 mm round pad.
- For a test point, choose `TestPoint_Pad` of 1.0, 1.5 or 2.0 mm as the package of a solder pad, in its properties
  on the printed circuit board. It is bare copper on one side, without a hole and without solder paste, and is not in
  the file of positions. X puts it on the back. "Packages" of the board does not change it.

## Supplies

A supply symbol has a name, a voltage and the ground it is measured from. Change them in its properties.

- Names such as `+15V`, `-12V` and `3V3` already give the voltage. Other names mean 5 V.
- Grounds with different names are isolated until you connect them.
- Chips must have their supply pins on the sheet.

### Bench supply

The bench supply has two adjustable outputs and a fixed one, all isolated.

- For a positive and a negative supply, connect + of one output to - of another.
- Switching an output off and on restarts the chips on it. Their memories are lost, as on a real board.

Each adjustable output has a current limit, off by default:

- Without a limit the output is ideal and costs nothing.
- With a limit the output holds its voltage (CV) until the load wants more current. Then it holds the current
  (CC) and lets the voltage fall, as a bench supply does into a short.
- The window then shows the voltage and current the circuit gets, and CV or CC.
- A limited output has 10 µF across it, which empties through 100 Ω while the output is off.
- The limit can be turned while the circuit runs. Setting or removing it takes effect at the next start.

### Checks

Theseus reports:

- signals that join circuits with different grounds;
- inputs that get more than their chip's supply;
- supplies outside the limits of the datasheet.

## Subcircuits

A part can have a schematic inside.

To make one:

1. Choose Place > New subcircuit.
2. Choose the pins and a DIP, PLCC or no package.
3. Double click the part. Its contents open in a tab, with the pins at the edges.
4. Place any parts inside, also other subcircuits.

The EPM7064S and EPM7128S are subcircuits with the pins of the real chips.

Rules:

- A copy shares the contents of the original. "Make independent" gives it its own.
- To name a pin after its signal, select it inside, or use "Pins..." in the properties. Wires stay connected.
- "Pins..." also adds and removes pins of your own subcircuits.
- VCC and GND inside are the supply pins of the part. If they are not connected outside, nothing inside works.
- In a subcircuit without supply pins, VCC and GND are the supplies of the main sheet.
- Parts inside keep their own delays and output currents.
- On the command line the parts and nets inside are called `U5/U1` and `U5/CLK`.

A real EPM7064S is programmed separately, with the same logic. Theseus does not simulate its macrocells and
does not check whether the logic fits.

On a protoboard:

- A subcircuit with a DIP package plugs in directly.
- A PLCC chip plugs in after you choose "on an adapter with two rows" in "Pins...". The adapter is a long board
  with rows as far apart as those of a 7400; pin N of the chip is pin N of the adapter.

## Protoboards

A project can be designed on protoboards instead of a schematic. Choose "Protoboard" when you create it.

A schematic gets its boards with View > Build on a protoboard. Then:

- Ctrl+1 shows the schematic and Ctrl+2 the boards.
- F5 runs the one that is shown.

### Boards

- Place > Protoboard has boards of 830, 400 and 170 points, a plate with binding posts, and single terminal
  strips and power rails.
- New boards stand upright. R turns them, and the last choice is kept.
- Boards snap together edge to edge, and then move together: click one and drag it.
- Snapping connects nothing, so rails still need wires between them.
- Right click a board to separate it, or to take it apart into strip and rails.
- Right click a long rail to interrupt it in the middle.

### Parts

- Chips plug into the holes that their pins use on the bench.
- A chip must stand on one strip, because the gap between two real boards does not fit its pins.
- Parts with two leads are placed with two clicks.
- Display modules plug in by their row of pins.
- Instruments and supplies stand beside the board. Wires go to their connectors.
- Alt+drag a part to place a copy of it.

### Wires

- Click a free hole to start a wire: a flexible jumper, or a flat wire with Shift+W.
- Every hole takes one lead. Holes under a chip take none.
- Drag the end of a wire or lead to plug it in elsewhere.
- A flat wire is 22 AWG solid wire with round bends. While drawing it, Shift+click, or click where there is no
  hole, to make a corner.
- Drag a piece of a flat wire to move that piece aside.
- Wires on the same line are shown side by side.

Right click a wire for its length and colour:

- For flat wires the length to cut includes the bare ends.
- For jumpers it is the shortest common size that reaches.
- The digits are colours, as on resistors.

Tools > Wires to cut lists all flat wires and saves them as CSV.

The mouse on a hole or wire marks everything connected to it. Zoom in to read the pin names.

### From a schematic

Orange lines show the connections that are still missing.

- N takes the next part of the schematic.
- "Place the rest for me" and "Wire the rest for me" do it all.
- F8 lists every difference: missing parts and wires, wrong connections, parts the wrong way round.

### Build sheet

File > Export > Build sheet writes everything you need to build the board on the bench. It is a web page to print from
a browser, or a PDF. It has:

1. a picture of the board;
2. the parts to have at hand, and the wire to cut by colour;
3. the steps in the order of the work, each with a box to tick: the boards, the flat wires shortest first, the
   parts from low to high with the holes of their leads, the jumpers, and what stands beside the boards with
   its settings;
4. how the board differs from the schematic, if it does.

The steps say which side of a diode or LED goes where, and give pin 1 and the last pin of each chip.

The resistance and capacitance of the contacts are not simulated.

## Printed circuit boards

View > Make a printed circuit board (Ctrl+3) makes a board from the schematic, with two copper layers.
Every part is placed below the others, and thin lines show the connections still to make.

The board runs with F5, from its copper. A missing track, or one that touches the wrong pad, shows in the
simulation, and F8 lists it.

### Words used here

- A **pad** is the copper that a pin is soldered to. All copper that belongs together is a **net**.
- A **connection** is a pair of pads still to be joined, shown as a thin line.
- A **segment** is one straight piece. A **track** runs from one pad or fork to the next, through its corners and
  vias.
- A **fork** is a place where three or more segments meet. A **via** takes a track to the other side.
- A **jumper** is a piece of wire on the parts side of a board with one layer.

### Settings of the board

Board > Board settings opens the properties with what holds for the whole board. They show it whenever nothing is
selected.

- **Packages**: through-hole or surface mount.
- **Copper layers**: two, one with wire jumpers, or one without.
- **Made**: in a factory (tracks of 0.25 mm, gaps of 0.2 mm) or etched at home (0.5 and 0.4 mm, with teardrops).
  Tracks already on the board keep their width.
- **Round corners** and **teardrops**, see below.
- **Names of the parts on the silkscreen**.

The copper layers and the last three are in the Board menu too.

### One copper layer

All copper is on the back. Parts with leads sit on the front, surface mount parts on the back. Changing the number of
layers takes up all tracks.

- A wire jumper is drawn in grey on the front. It is straight and at least 5 mm long, has a hole at each end, and
  stays clear of parts and other jumpers.
- The router uses a jumper only where a way around would be much longer, or where there is none.
- To lay one by hand, press V while you draw a track, then click where its other hole goes.
- Jumpers carry current in the simulation, and count in the checks, the drill file and the silkscreen.
- On the silkscreen of the front a jumper is a dashed line between its holes, so whoever builds the board sees
  where a wire goes. The Gerber files and the board for KiCad both have it.

Without jumpers, the router may leave connections open. A window then lists their nets and offers jumpers. It means
that no way was found in the time given, not that there is none.

One layer needs more room than two. Arranging the parts leaves three times the space between them if the board has it.
Small circuits fit well; a processor with its memory seldom fits completely.

### Round corners and teardrops

Both change only how the copper is made. The tracks you edit keep their corners.

- Round corners turn each corner between two segments into an arc.
- Teardrops widen a track where it meets a pad, a via or a fork. They hold the track when a hole is drilled a little off.

Each one gets smaller where another net is near, and is left out where there is no room. They show on the screen and are
in the fabrication files, the page to print and the board for KiCad.

### Footprints

The footprints come from the KiCad footprint name of each part: DIP, PLCC (surface mount), pin headers, TO-92,
TO-220, TO-18, TO-3, axial and radial parts with their pitch, trimmers, push buttons and crystals.

A part without a known footprint gets a row of pins, and F8 says so.

### Parts

- R turns a part. X puts it on the other side. Both keep its middle in place.
- A through-hole part on the back has its pins coming out on the front.
- A surface mount part on the back has its pads, solder paste and silkscreen there.
- Drag the edge of the board to resize it, or use Route > Fit the board to the parts.
- Route > Update from the schematic adds parts that are new there.

### Mounting holes

A mounting hole is a hole for a screw that holds the board, with no copper around it.

1. Point where it goes and press H, or use Place > Mounting hole.
2. Select it and press E to choose its screw: M2, M2.5, M3 or M4. "Other" lets you give the hole and the head in mm.
3. Drag it, or select it and press M, to move it. Delete takes it away.

A new hole has the size of the last one placed, and M3 (3.2 mm hole, 6 mm head) at first.

The dashed circle shows where the head of the screw, or its nut or spacer, lies on both sides. Copper keeps its
clearance from that circle, and parts stay out of it:

- arranging the parts and making room move them around the holes, which stay where they are;
- the router, tracks drawn by hand, tightening and copper planes keep away from them;
- Route > Fit the board to the parts leaves room for the heads too.

### Arranging the parts

Route > Arrange the parts moves and turns every part that is not locked, so that the connections get short.

- It takes about 20 seconds. Undo puts the parts back.
- Chips only turn by half a turn, which keeps their rows of pins side by side. They get room for their tracks.
- Each capacitor between two supplies is drawn to the supply pin of a chip, the biggest chips first, so that it
  decouples it.
- Parts stay on their side and inside the board. When they do not fit, nothing changes, and a message gives
  the size the board needs. Drag its edge and arrange again.
- Tracks and vias are removed, because their pads moved.

To keep some parts in place:

1. Put connectors and switches where they belong.
2. Select them and press Ctrl+L, or tick Locked in their properties. Locked parts show a padlock. Ctrl+L again
   unlocks them.
3. Arrange the parts. The rest gather round the locked ones.

A locked part cannot be dragged, turned or mirrored either.

### Drawing tracks

- W starts a track at a pad or at the end of a track.
- Each click lays a piece, straight and then at 45 degrees. / turns the corner the other way.
- V puts a via there and goes on on the other side.
- The track ends on a pad, on another track, with Enter or a double click where the mouse is, or with Esc.
- Backspace takes back the last piece, and its via.
- Page Up and Page Down go to the front or the back, with a via when a track is on its way.
- `,` and `.` make the track narrower or wider. The status line shows its width.
- Points that are not on copper snap to a grid of 1.27 mm. Shift+click does not snap.
- End finishes the track: it goes on, with vias if needed, to the nearest pad of its net that it does not reach yet.

While you draw, a track walks around the copper of other nets on the same side, when that is not much longer.
Otherwise it shoves the other tracks aside.

### Moving tracks

- A track dragged alone moves square to its own direction, in steps of the grid, and keeps its angle.
- A single track that joins it away from pads and vias gets longer or shorter to meet it.
- At a pad, a via or a fork, a new piece joins the old end to the new one.
- A dragged via takes the ends of its tracks along.
- Several selected items move together as they are.
- Del removes what is selected.

A dragged or new track pushes tracks of other nets out of its way. They keep their joints, and push others in
turn. Pads, vias and the board edge do not move:

- A dragged track stops where it last could go.
- A drawn track is laid over the others, and F8 reports it.

Hold Ctrl to turn shoving off.

### The menu of a track

Right click a segment or a via to:

- select its track or its net;
- route its track or its net again, which tells how much shorter or longer it got;
- remove its track or the tracks of its net, which become thin lines again.

### Nets

- The mouse on a pad, track or via marks its whole net and shows its name.
- U selects every track and via of the net of the selection, or of the copper under the mouse. The properties
  then change the width of all its tracks at once.
- Board > Net classes gives nets their own track width and clearance, such as wider supply tracks.
- New tracks take the width of the net they start on. The router, copper planes and F8 follow the net classes too.

### Routing

Route > Route the missing connections lays tracks and vias for every connection still to make.

- Shortest connections first, on a grid of 1.27 mm, at 45 degrees, by the rules of the board.
- Connections with no way there are tried again on grids of 0.635 and 0.3175 mm.
- The front prefers tracks that run across, the back tracks that run along.
- Tracks already on the board stay, so lay important tracks by hand first.
- When a connection finds no way, the router takes up the tracks in its way and lays them again after.
- With all connections laid, the remaining time goes to shorter tracks and fewer vias. A via counts as 7.6 mm
  of track.
- A track joins its net at the nearest copper, also in the middle of another track.
- At the end, runs of track are pulled tight, and sharp corners are cut at 45 degrees where there is room.

Route > Router time sets how long all of this may take: 60 s by default.

When routing takes more than half a second, a window shows how far it got. Stop keeps the board with the most
connections so far.

A connection with no way is left as a thin line, and the status bar names its net. Move parts apart and route
again. Undo takes the whole routing away.

Route > Route all again and move parts takes up every track and also moves and turns parts, where tracks are crowded.

- Locked parts and the edge of the board stay.
- A new placement is kept only when it leaves fewer connections open, or needs less copper.
- It takes the whole router time. Dense boards need several minutes to gain much.

Other commands:

- Route > Tidy the tracks pulls every run of track tight.
- Route > Remove all tracks and vias removes every track and via, those laid by hand too.

### Outside routers

1. File > Export > Board for an outside router writes a Specctra design (.dsn), with the pads, nets, net classes, rules
   and the tracks already there.
2. Route it with the outside router.
3. File > Import > Take the routes of an outside router reads its session (.ses) back. It replaces the tracks and vias of
   the board.

### Copper planes

Place > Add a copper plane covers one side of the board with copper of one net, usually GND.

- The plane keeps the clearance to other copper.
- Pads of its net join it with four spokes, which keep them easy to solder.
- Tracks and vias of its net join it fully.
- A side has one plane.
- Pieces that nothing of its net touches are left out.

The plane is part of the circuit when the board runs and when it is checked. A pad that a track cuts off from
the plane shows as missing, and the router then lays a track for it.

Board > Remove the copper planes removes them.

### Silkscreen

- T puts a text on the silkscreen of the side you work on.
- R turns it, X takes it to the other side, E changes its words and height.
- The references of the parts stand above them.
- What each part is stands inside its outline, such as Z80 or 4.7K, or below it when it does not fit. The properties of
  the board turn this off.
- Texts on the back are mirrored, so that they read right from below.

### Checks

F8 checks the board against the schematic (missing and wrong connections) and against the rules:

- 0.2 mm between copper of different nets;
- tracks of 0.25 mm or more;
- rings of 0.13 mm around via holes;
- 0.3 mm from copper to the edge;
- the widths and clearances of the net classes;
- parts on the same side that lie over each other;
- copper or parts too close to the head of a mounting hole, and mounting holes off the board;
- wire jumpers without a hole at each end, or under a part.

Single rules can be changed in the project file.

### Output files

File > Export > Fabrication files writes, in millimetres:

- Gerber X2 files: copper, solder mask, solder paste and silkscreen of both sides, and the edge;
- an Excellon drill file of the plated holes, and one of the mounting holes (`-NPTH.drl`) if there are any;
- a file of positions for assembly machines: the middle of the pads of each part, its rotation counterclockwise
  and its side, in the columns of KiCad.

A board with one layer has no files for copper, solder mask and paste of the front.

File > Export > Copper to print and etch writes a PDF with the copper in black, one page for each side.

1. Leave "The ink lies against the copper" on for toner transfer, and for film with its printed side on the board.
2. Print it at 100%, without fitting it to the page.
3. Measure the line below the board: it is 50 mm long.

The middle of each pad stays open to guide the drill. A mounting hole is a thin ring the size of its hole.

File > Export > Board for KiCad writes a .kicad_pcb file for KiCad 7 and later, with the parts, pads, tracks, vias,
mounting holes, texts, edge, copper planes and nets.

- Each footprint keeps the name of KiCad's library, but is written as it lies, already turned.
- Updating a footprint from the library in KiCad loses its rotation.
- KiCad fills the planes again when B is pressed.

### Limits

- The router keeps to grids, so it uses more vias than a gridless router.
- Arranging knows nothing of keep-out areas or parts that must sit at the edge. Lock those parts.
- A copper plane covers a whole side.
- The silkscreen font has capitals only.
- `theseus pcb` puts every part on the front, except surface mount parts of a board with one layer.
- Tracks have no resistance.

## Running a circuit

Press F5 to run the circuit that is shown.

- Click switches and buttons. A click turns a rotary switch to its next contact; the mouse wheel turns it both ways.
- Turn potentiometers, rotary encoders and the signal generator with the mouse wheel.
- Simulate > Speed limit sets real time, a part of it, or none. It belongs to the project.

What a circuit writes into an EEPROM is saved in the `memory` folder when the simulation stops. "Restore
original" in the properties brings back the first contents.

### Control panel

A circuit with switches, buttons, potentiometers, encoders or displays gets a front panel when it runs. The
panel also shows its LEDs and meters. View > Panels > Control panel, or F6, opens it at any time.

- Click switches and hold buttons with the mouse.
- Turn knobs with the wheel, or drag them up and down. Double click a potentiometer to type its position.
- Click the cap of an encoder with a button to press it. Drag its rim to turn it.

While the panel has the focus, the keys of buttons hold them down. A keyboard of buttons can be typed on that
way.

If you close the panel, it stays closed in that project until you open it with F6.

To change the panel:

1. Press EDIT.
2. Drag the elements to their places. Drag the corner of a display to change its size.
3. Right click an element to choose its look and colour, to name it or to hide it. A double click asks for the
   name too. Key... gives a button a key of this computer's keyboard, such as A, 1, Return, Space or Shift.
4. Press EDIT again to operate the circuit.

| Element | Looks |
|---|---|
| Potentiometer | small, medium or large knob, trimmer, slider |
| Encoder, rotary switch | small, medium or large knob |
| Switch, changeover switch | toggle, slide, rocker, push button that stays in |
| Button | round, large round, square, small |

ARRANGE puts everything in rows again. Right click > Show brings back what is hidden. The panel is saved with the
project.

#### Presets

A preset keeps the positions of all switches, potentiometers and encoders, also of hidden ones. Buttons, lights
and displays are not part of it. Press PRESETS on the panel:

- Record... keeps the positions of now under a name.
- A click on a name brings its positions back, also while the circuit runs.
- Replace, Rename and Delete change the list.

The name of the preset stands beside the key, with "(changed)" once you move something. Presets are saved with the
project.

An encoder has no position of its own: a preset counts its clicks since the circuit started, and turns it by the
difference. Encoders are left out while the circuit is stopped.

### Parts left out of the simulation

Some parts matter on the board but cost the simulation a lot of time, or nothing that it shows depends on them:
a charge pump for RS-232, a 16 MHz can whose chip keeps its own time, the crystal of a clock chip, a switch for a
battery. Such a part can stay in the design without being simulated.

1. Select the part and open its properties.
2. Turn off "simulate".
3. If something passes through the part, list the pins it joins in "joins", such as `VCCI-VCCO, CE-CEO`. Use the
   names or the numbers of the pins.

Then:

- The sheet draws the part faint. Dashed lines show the pins that the simulation joins.
- The simulation does not load the part, so it costs no time. Pins in "joins" are one net while the circuit
  runs, as with the shunts of a jumper.
- An input that only a left-out part drives gets no warning about floating.
- Protoboards, printed circuit boards, Gerber files and KiCad files have the part, as any other.

The DS1210 is left out of the simulation unless you turn it on, and joins VCCI to VCCO and CE to CEO: the RAM
behind it gets VCC and its select, as while VCC is good.

Decoupling capacitors cost nothing: a capacitor across an ideal supply does not slow the simulation. There is no
need to leave them out.

### Parts only in the simulation

The other way round, some parts stand for something that is not on the board: a terminal on the serial lines, a
floppy drive on its cable. Turn off "board" in their properties.

- Protoboards and printed circuit boards leave the part out. Their checks do not miss it.
- If a board already has the part, its check says so: delete it from the board.
- The simulation of the schematic has the part as before. The simulation of a board does not, as the board has
  no such part.

Instruments and other parts without a footprint get a pin header on a printed circuit board, to plug them in,
unless "board" is off. The floppy drive has "board" off unless you turn it on.

The bus keeper is such a part. Some circuits read a bus just after its driver has let go of it, and count on the
capacitance of the lines to keep the byte. In the simulation a line that nothing drives is unknown. Put a bus
keeper on those lines, with "board" off:

- each of its eight lines keeps the last level that something else gave it, until another driver changes it;
- it drives weakly, so any output wins over it;
- a pull-up or another weak driver also moves it at once, where the real capacitance would take some
  microseconds. Leave such a resistor out of the simulation if the circuit reads the bus in that time.

### Warnings

Theseus reports:

- timing violations, such as data read too early;
- bus conflicts between outputs;
- parts that get too much current, power or voltage;
- reversed electrolytic capacitors;
- regulators without enough input voltage;
- overloaded outputs, and inputs that stay between low and high.

## Analog circuits

Theseus calculates voltages and currents only where a circuit needs them. Purely digital boards run as fast as
without analog parts.

Chip outputs get the voltage and resistance of their logic family. An LED on a chip takes the current it would
take on the bench.

### What to expect

Models:

- Transistors, amplifiers and regulators use simplified models with typical values.
- Temperature is always 25 °C.
- The amplifiers from `LM2904` to `OP270` have the gain, speed, output range and currents of their datasheets,
  but no noise.
- The LM386 is made of the transistors in its datasheet. It gives a little less than the printed gain.
- The CD4046 follows the formulas of its datasheet, within about a third. INHIBIT does not stop its source follower.
- The thresholds and currents of the SN76477 are measured values. The voltage at its resistor pins and the
  effect of PITCH are estimates.
- Analog switches and the CD4066 have a fixed resistance, which is a parameter.
- The ISO102 has no ripple and no noise. The reed relays have typical values of their kind.
- The TQ2 relay picks up and drops out at the voltages of its datasheet, after its typical times. Its contacts
  bounce for about half a millisecond.

Speed:

- Switching regulators run at a fifteenth to a thirtieth of real time, because each pulse is calculated.
- Charge pumps run at a third of real time.
- Bipolar transistors that switch among resistors, diodes and LEDs, with no capacitor or coil in the same
  analog circuit, are solved at once at each change. A display driven through transistors then runs at the speed
  of the logic around it.
- Resistors and keys between logic signals stay digital, so they cost little:
  - a pull-up or pull-down gives its net a weak level;
  - a resistor between two buses that both have drivers passes the level of each side's drivers to the other.
    It beats a pull-up, and gives way to a driver on its own side. This is how a chip overrides what a CPU puts
    on its memory through resistors;
  - a key between two signals, as in a matrix with diodes, does the same while it is pressed.
- Everything that hangs on the output of a regulator is solved together. For a large analog circuit, set `output` of
  a 7805 to `fixed`: it then gives exactly 5 V, and the parts behind it are solved apart, several times as fast. Its
  dropout, current and heat are not simulated.
- Oscillators of some megahertz run at about a hundredth of real time.
- The 78ST105 module is calculated as a whole. It takes the right current, but has no ripple.
- The MC34063 makes 33 kHz with 1 nF, like the parts of most makers.

CMOS:

- Counters, registers and decoders of the CD4000 series get faster with more supply voltage, as in the
  datasheets. Their plain gates keep the delays at 5 V.
- The inverters of the CD4069, the 74HCU04 and the MC14521 (IN2 to OUT2) work as amplifiers where their input
  is analog. The CD4007 is six transistors.
- Gates with buffers only switch. They cannot amplify.
- Oscillators made of two CD4000 gates want resistors of 5 kΩ or more. With less, the weak outputs make them run
  far too fast.

Crystals:

- A crystal in the usual oscillator gives a square wave of the printed frequency at once, at full speed. The
  usual oscillator is one inverter, or two of TTL, with resistors and load capacitors. An exclusive-OR gate with
  its other input high, or an exclusive-NOR gate with it low, counts as an inverter.
- Set its `model` to `physical` for the real resonance. It starts slowly and takes a hundred steps per period.
- Circuits that Theseus does not recognise as oscillators also run the real resonance, and Theseus says so.

Sound:

- A loudspeaker is a plain resistor. The piezo disc is a capacitor without its resonance.
- The `loud` parameter is the voltage that gives full volume.
- Where a circuit runs slower than real time, it sounds lower.

Other:

- The SA32-11SRWA has rows of pins 5 mm apart, which no protoboard takes without shorts. It stands beside the board.

## Plots

A plot is a graph or a table on the schematic. It shows what the circuit does, computed from the models of its
parts, without running it. Its result is saved with the project, so the sheet keeps it when it is printed or
exported.

To add one:

1. Choose Place > Plot, or Plot in the menu of the right mouse button.
2. Click where it goes. It guesses its source and its net: the first generator, and a net called `OUT`.
3. Double click it to choose what it shows, in the properties.
4. Press F9 to compute it.

F9 computes every plot of the sheet, or only the selected ones. Plots never compute by themselves. When the
circuit changes, a plot says "out of date" and its curves fade until F9 computes it again. Moving parts does not
make it out of date.

What a plot can show:

- **Frequency response**: the gain and the phase from a source to some nets, from one frequency to another.
  It marks the peak, the points 3 dB below it and where the gain falls to 1.
- **DC sweep**: the voltages of some nets while the voltage of a source goes from one value to another.
- **At rest**: the voltages of nets, and the currents and power of parts, when nothing changes any more.
- **Curves of a part**: a diode, a transistor or a MOSFET of the sheet, measured alone. A diode shows its current
  against its voltage. A transistor shows its collector current against the collector-emitter voltage, for some
  base currents, and its current gain. A MOSFET shows its drain current against the drain-source voltage, for some
  gate voltages.

Settings:

- `source`: a signal generator or a function generator of the sheet, such as `SG1`. A pin chooses a channel of
  the function generator, such as `FG1.CH2`.
- `output`, `nets` and `parts`: names separated by commas. A net is a label, such as `OUT`, or a pin, such as
  `U1.6`.
- `input`: the net that the gain is measured against. Without it, the output of the source.
- `from`, `to` and `points` set the frequencies or the voltages. Numbers take units such as `10k` or `1M`.
- `title`: the text above the plot.
- Width and height set its size on the sheet.

How it is computed:

- "At rest" means that capacitors are charged and inductors carry a steady current. Sources give their offset.
- The frequency response is that of small signals around the state of rest: a large signal clips and distorts,
  a small one does not. Run the circuit with an oscilloscope to see a large one.
- Supplies stay still. They count as ground for signals.
- Relays, switches and digital outputs stay as they are. Comparators and gates that switch near their threshold
  are not shown well.
- A circuit that oscillates has no state of rest, and the plot says so.
- The DC sweep sets the voltage that the source gives without a load.
- On the sheet of a subcircuit, a plot sees that sheet alone. Its pins lead nowhere, so the sheet needs its own
  source.

The examples `transistor-preamp` and `opamp-filter` have plots.

## Instruments

Instruments are parts in the drawer "Instruments". Use any number of them, and wire them or connect them by
label like any other part.

Their windows open when the simulation starts. Right click the part to open one again.

Each window is the front panel of a bench instrument:

- Turn a knob with the mouse wheel, or by dragging up and down. Hold Ctrl for fine steps.
- Double click a knob to type a value.
- Click a key to switch it, or to step through its choices.

### Oscilloscope

The oscilloscope shows real waveforms in analog circuits. On digital nets the probe adds the voltage to the level.

The screen has ten by eight divisions. All channels share it, each on its own scale:

- VOLTS/DIV and POSITION set the scale of each channel. 0 V is marked at the left edge.
- A channel set to auto, the default, gets a band of its own, and its scale from every record.
- Turning a channel's knob fixes its scale.
- AUTOSET fixes the scales of all channels, and the time base, from what they show.

Trigger:

- The LEVEL knob sets the level. Its mark is at the right edge.
- SET 50% puts the level half way between the lowest and the highest voltage.

Cursors:

- Left click sets cursor A, right click cursor B.
- The column beside the screen shows each channel's measures, its voltage at both cursors and the change from A
  to B.

The MATH key adds a fifth trace made from two channels, such as CH1 − CH2 for the voltage across a part that
touches no ground. Right click it for the whole list.

### Oscilloscope displays

The DISPLAY key chooses what the screen shows:

- Y-T: the voltages over time.
- X-Y: channel 2 over channel 1, for phase shifts and the curves of parts.
- FFT: how strong each frequency is. The column beside the screen lists the three strongest of each channel. More
  time on the screen gives finer frequencies.

Other keys:

- PERSIST sets the afterglow of the screen: how long earlier records stay on it while they fade away. Longer
  settings show jitter and rare events. INFINITE keeps every record until you change a setting of the screen.
- AC, below each channel, takes the mean voltage away. Use it to see the ripple of a supply.

### Logic analyzer

The logic analyzer names its channels after the nets and gives each its own colour. It joins neighbours such as A0,
A1, A2 into a bus and shows its value in hexadecimal. Click the name of a bus to see its bits.

Right click a trace, or its name, for all of its settings. They are saved with the project.

To group traces into a value:

1. Click the name of the first trace.
2. Ctrl+click the names of the others, or Shift+click the last one.
3. Right click one of them and choose Group.

D0 to D7 go by their numbers. Other traces go from top to bottom, the lowest bit first. "Reverse its bits" turns them
round, and "Ungroup" takes the group apart.

To change colours, choose Colour. With several names selected, all of them change.

To trigger on a trace, choose Trigger:

- a single trace can wait for an edge, or be high or low at that moment;
- a bus waits for a value, in which x fits any digit.

A mark beside the name shows what the trigger wants. The conditions add up, with at most one edge. You can also type
them: `M1_N=0 MREQ_N=fall A=0038` finds the Z80 interrupt routine. Addresses change shortly after M1 falls, so
trigger on MREQ when the address matters.

Left click a trace to set cursor A, and Shift+click to set cursor B.

Recording slows the simulation, above all while it waits for a rare trigger. A closed or stopped window costs
nothing.

### Serial, SPI and I2C

The analyzer reads what a serial line, SPI or I2C sends, and writes it on a line below the traces.

1. Press DECODE, or right click a trace and choose Decode.
2. Choose the protocol and its traces. Those whose names fit are already chosen.
3. Right click the new line and choose "Trigger on its start", so that the record begins with a whole message.

What it shows:

- Serial: each character. The baud rate "auto" comes from the shortest pulse; choose the rate if a record has too few
  characters.
- SPI: the bytes on MOSI and MISO, in any of the four modes. Without a select line, a pause starts a new byte.
- I2C: starts, addresses with read or write, data with ACK or NAK, and stops.

Errors are red: a missing stop bit, wrong parity, or an address that nobody answers. "Settings" changes a decoder and
"Remove decoder" takes it away.

### Signal generator

Open it from its menu, or with a double click while the circuit runs.

The display shows the waveform, the frequency, the amplitude and the offset.

- PARAMETER chooses what the big knob changes.
- The arrow keys choose which digit it steps. The bar marks that digit.
- Double click the display to type a value.
- Waveform, frequency, amplitude and offset all change while the circuit runs.

### Function generator

The `function-generator` has two channels with 50 Ω outputs, a sync output and a trigger input. Use the simple
signal generator when a circuit needs only a wave.

The screen shows both channels. Click one, or press CH1 or CH2, to set it. OUTPUT switches a channel on or off.

To set a number:

1. Press the key below its name, or click it on the screen.
2. Turn the knob. The arrow keys choose which digit it steps.
3. Or type the number, on the keypad or the keyboard, and press the key below its unit. Enter takes the basic unit.

WAVEFORM has eight waves:

- SINE, SQUARE with its duty cycle, RAMP with its symmetry, and PULSE with its duty cycle and edges;
- NOISE and PRBS, a pseudo-random sequence of bits. Their frequency is the rate of the values or bits;
- DC, which is the offset alone;
- ARB, a wave from a list, or your own. DRAW opens a window to draw it with the mouse or to import a CSV file.

FUNCTION changes the wave over time:

- MOD: AM, FM, PM, PWM or FSK. PWM needs a square wave or pulse.
- SWEEP: from one frequency to another, in logarithmic or linear steps.
- BURST: some whole cycles, then a pause.
- OFF, below the screen, goes back to the plain wave.

A sweep or burst starts by itself, or waits:

| Trigger | Starts |
|---|---|
| INTERNAL | again and again |
| EXTERNAL | when the input TRIG rises above 1.5 V |
| MANUAL | when you press TRIGGER |
| GATE | bursts only: runs as long as TRIG is high, in whole cycles |

SETUP has the rest:

- LOAD: choose 50 Ω if the circuit ends the line with 50 Ω, so that the voltages on the screen are right. HIGH-Z is for
  all other circuits.
- SYNC: the channel that the sync output follows. It is high for the first half of a cycle, of the modulation or of the
  sweep, and during a burst. Trigger the oscilloscope with it.
- ALIGN: starts both channels again at their phases.
- COPY: gives the other channel the same settings.

The example `function-generator` measures a filter with a sweep.

### Bench supply and terminal

The bench supply shows volts in red and amperes in green, with lamps for constant voltage and constant current.
See [Bench supply](#bench-supply).

The serial terminal shows green, amber or white text, set by its parameter `phosphor`.

Old characters fade away as on a picture tube. Right click the window and choose Persistence to make the
afterglow longer or shorter, or to turn it off. Colour there changes the text as `phosphor` does.

For programs that end their lines with a line feed alone, check "New line on line feed" in the same menu, or set
the parameter `newline`: a line feed then also goes to the start of the line. Programs can also set and clear
this with ESC [20h and ESC [20l. The menu's choices are kept in the project.

To join a terminal to the outside, right click it and choose a bridge:

- "Serial port" joins it to the port in its properties, such as `/dev/ttyUSB0`, or `COM3` on Windows, at the
  baud rate and format of the terminal. On Linux only the usual rates work.
- "Pseudo terminal" makes a serial port for other programs, and a link to it: `ttyTheseus` in the project
  folder by default. Use `picocom -b 115200 ttyTheseus`, a file transfer program or your own script. Windows
  has no pseudo terminals: join the terminal to one of a pair of virtual COM ports, and the program to the
  other.

With a bridge:

- What comes in also goes to the window. What you type in the window also goes out.
- The link goes away when the run ends.
- The computer side has no handshake, and bytes go out at the pace of the circuit. Run near real time for
  programs that wait for answers.

The terminal parameters `pause` (after each character) and `line_pause` (after each line) slow down pasted text.

## Debugger

Simulate > Debugger opens the window of a CPU while the circuit runs. It works with the Z80, the 8080A, the
8085A, the W65C02S, the 6507, the MC68000, the 8051 family, the PIC16F873, the PIC16F84A, the AVRs, the PIC18F4550 and the
MSP430s.

It shows the program around the current instruction, the registers (changed ones in another colour) and any
memory of the circuit.

- Double click a line for a breakpoint, and again to remove it.
- Step (F11) runs one instruction.
- Step over (F10) runs a call, or an instruction that repeats itself such as the Z80's LDIR, to its end and stops
  at the line after it. Any other instruction it runs as Step does, so a jump stops where it lands.
- Run to line (F4) stops at the line chosen.

A chip that stops pauses the whole circuit.

The Watch tab keeps an eye on places in memory. Choose a memory of the circuit, type an address in hexadecimal
and the number of bytes, and press Add. Each time the chip stops, the list shows their values: one byte in
hexadecimal, binary and decimal, several as hexadecimal and text. Values that changed since the last stop are in
another colour. Delete removes the entry chosen.

Watchpoints, in the tab beside it, stop the chip when its program reads or writes an address:

1. Choose the address space: "memory" and "I/O" on the Z80, the 8080A and the 8085A; "memory" on the W65C02S, the 6507
   and the MC68000; "data", "SFR" and "xdata" on the 8051 family;
   "data" on the AVRs and the PIC18; "file registers" on the PIC16; "memory" on the MSP430s.
2. Type the first address in hexadecimal, and the last one for a range.
3. Choose write, read, or read or write, and press Add.

The chip stops after the instruction that did it, and the top of the window tells what was read or written, and
where. Delete removes the watchpoint chosen in the list. The 8051 family does not watch R0 to R7 used by name,
and no chip watches what DMA moves.

Breakpoints, watched places and watchpoints are saved with the project, for each chip. They work in every run, also before
the debugger window is opened.

A Z80, 8080A, 8085A, W65C02S, 6507, MC68000 or 8051 with its program in outside memory knows only the bytes it has read
or written. Lines it has not seen show "?".

## Programs

Tools > Programs lists the sources of a project and the tool that makes each into a HEX or binary file.

To use a program:

1. Add the source in Tools > Programs and choose its tool.
2. Give the output file to the `image` parameter of the chip.
3. Press F5. Sources that changed are built again first, also when only an included file changed.

If the tool reports an error, it appears in the messages, and the run does not start. The simulation never
writes over the outputs of programs.

The examples keep only their sources. Their programs are built the first time they run, so the tools they name
must be installed.

### Tools

- gpasm, pasmo and z80asm. Pasmo also assembles for the 8080A and the 8085A: write their programs with the Z80's
  names of the 8080's instructions, and RIM and SIM as the bytes 20h and 30h. The debugger shows Intel's names;
- ca65 and ld65 of cc65 for the W65C02S. The linker takes its memory map from a file beside the source with the
  same name and `.cfg`, such as `serial.cfg` for `serial.s`; see the example `6502-serial`;
- the assemblers and C compilers of SDCC;
- m68k-gcc for the MC68000: C and assembler with GCC, m68k-elf-gcc where it is installed, otherwise the
  m68k-linux-gnu-gcc of Linux distributions. The linker takes its memory map from a file beside the source with
  the same name and `.ld`, such as `rom.ld` for `rom.c`. The program has no C library and no libgcc: it brings
  its own start, and `memcpy`, `memset`, `__mulsi3`, `__divsi3` and the like if it uses them. See the example
  `68000-computer`;
- avr-gcc for the AVRs: C or assembler, with `#include <avr/io.h>`;
- XC8 for the PIC18F4550: C with `#include <xc.h>`. It needs the device pack of MPLAB X;
- TI's msp430-gcc for the MSP430s: C with `#include <msp430.h>`. It is found on the path or in
  `~/ti/msp430-gcc` (on Windows also `C:\ti\msp430-gcc`), with the support files in its `include` folder;
- a command of your own, with `{source}`, `{output}` and `{stem}` in it. It runs in `sh` on Linux and in
  `cmd` on Windows.

The tools run without a shell, so they must be on the path. XC8 and MPLAB X are also found where their installers
put them. On Windows, add the `bin` folders of the tools to the path, for example in Settings > System > About >
Advanced system settings > Environment Variables, and start Theseus again.

msp430-gcc is run with `-fno-tree-ter`, because version 9.3 at `-Os` loses the zero extension of some 8-bit
results.

### Programs over several chips

One program can be spread over several EPROMs or flash chips. Each chip takes its part of the same file:

- `offset` is the address in the file where the chip begins, such as 0x4000 for the second 27128.
- `lanes` gives one chip the bytes at even addresses and the other the bytes at odd ones, for 16-bit buses.

Such chips are never written back.

## Chips

The [list of devices](devices.md) names every part. This section tells what some of them do, and what is not
simulated.

### Memories

- Flash memories understand the commands of their datasheets, with the times to program and erase.
- Their contents are kept in the file of the `image` parameter, as are those of the 28C256.
- CompactFlash and SD cards keep theirs in the file of `image` too. A file that does not exist yet is a blank
  card, and it is made when the run stops. With no `image`, the card's file is `memory/REF.bin` in the folder
  of the project.
- Write protection and locked boot blocks last until the supply goes off.
- What 12 V does on address pins is not simulated. The 28F020 needs 12 V on VPP.
- The 29F010 erases in a typical one second, so give programs that wait for it time.
- The 2708 has no OE: CS alone turns its outputs on. It needs its +12 V and -5 V.
- The 2364 is a mask ROM: its `image` is what the mask holds, and CS alone turns its outputs on.
- Dynamic memories warn when a row waits too long for its refresh.
- Their bits stay for `holds` seconds, because real chips keep them far longer than the datasheet promises.
  Then they get lost one after the other.

### Z80

The Z80 (Z84C00, grades 4 to 10 MHz) does each machine cycle as the Zilog user manual draws it:

- fetch with refresh;
- memory and I/O reads and writes with their wait states;
- interrupt acknowledge in all three modes, NMI, HALT, BUSRQ and RESET;
- the delays of the datasheet.

It passes ZEXALL, undocumented flags and MEMPTR included. `producer` chooses what SCF and CCF put in the
undocumented flags.

With `bus` set to `direct` a computer with a Z80 runs two to four times as fast while it calculates, and no faster
while it is busy with I/O, such as reading a card bit by bit. The first read of each address then goes over the
pins as always, and shows which memory answers. Later reads of opcodes and data take the byte from that memory
without the pins, in the same number of clocks. Programs see no difference, but:

- the pins stand still during those reads, so instruments do not show them, refresh cycles are missing, and nothing
  checks their timing. Do not use it with dynamic memories, and check a design with `pins`, the usual setting;
- writes, I/O, interrupts and opcodes that begin with ED always use the pins, and so do reads from anything but
  EPROMs and static RAMs, or with wait states;
- after an I/O write, a write that reaches no RAM, a switch or a change of supply the Z80 looks again which memory
  answers, and in any case every 10 ms. A circuit that selects memories in another way, such as by a timer, can
  give it a wrong byte for that long.

Not simulated:

- the special reset by a short RESET pulse;
- the slip of LD A,I and LD A,R when an interrupt comes in the same instruction;
- the flags of an interrupted block repeat;
- IM 0 instructions longer than one byte. Their other bytes come from memory.

### 8080A, 8224 and 8228

The 8080A needs the two clocks of an 8224, and +12 V and -5 V besides 5 V. It does each machine cycle as Intel's
8080 manual draws it:

- the address and the status byte on the data bus after PHI2 rises in T1, with SYNC high;
- DBIN high for reads in T2 and T3, WR low for writes in T3, the data taken as PHI2 rises in T3;
- wait states while READY is low, with WAIT high; HLT, which waits with WAIT high until an interrupt;
- INT, acknowledged with INTA in the status, and RESET;
- HOLD: after T3 HLDA rises and the buses float until HOLD drops, for a DMA controller such as the 8257;
- every opcode, the copies of instructions included, with the states of the manual.

`grade` chooses the timing: 8080A (2 MHz), 8080A-1 (3.1 MHz) or 8080A-2 (2.6 MHz). The chip warns when the clock is
slower than 500 kHz, because its dynamic logic would forget.

The 8224 makes PHI1, PHI2, PHI2 (TTL) and the status strobe from a crystal of nine times the clock. It also
synchronizes RESET and READY.

The 8228 latches the status and gives MEMR, MEMW, I/OR, I/OW and INTA, and drives the data bus of the system.
With INTA pulled up to +12 V through 1 kΩ it answers every interrupt with RST 7 itself.

### 8085A

The 8085A runs from a crystal on X1 and X2, or a clock on X1, and gives CLK at half that frequency. It multiplexes
the low half of the address with the data on AD0 to AD7: a 74LS373 latches it at the falling edge of ALE.

- reads, writes, I/O and interrupt acknowledge with RD, WR and INTA, IO/M, S0 and S1, as the MCS-85 manual draws
  them; wait states while READY is low;
- the bus idle cycles of DAD and of the internal restarts, and HLT, which lets the bus float;
- TRAP, RST 7.5, 6.5 and 5.5 and INTR; RIM and SIM with the interrupt masks, SID and SOD. The interrupt
  inputs are asynchronous: one that changes within the setup time is taken at the next fall of CLK;
- RESET IN, with RESET OUT high meanwhile;
- every opcode, the ones that the datasheet leaves out (such as DSUB, LDHI and JNK) included, with their flags
  V and K.

`grade` chooses the timing: 8085A (3 MHz) or 8085A-2 (5 MHz).

Not simulated: HOLD, which is reported when it rises.

### 8251A

The 8251A USART works in its asynchronous modes:

- 5 to 8 data bits, parity, and 1, 1.5 or 2 stop bits, with the clock divided by 1, 16 or 64;
- the mode and command words, the internal reset, and the status with its error flags;
- TxRDY, RxRDY and TxEMPTY; DTR and RTS; CTS, which holds the transmitter, and DSR in the status;
- break: sent with SBRK, and found as SYNDET when a whole character is zero.

Not simulated: the synchronous modes, which are reported when they would send or receive.

### 8253, 8257 and 8275

The 8253 is the timer of the 82C54, with its six modes and BCD counting. It has no read-back command, and its
clock may be at most 2.6 MHz.

The 8257 DMA controller has four channels:

- it asks the CPU for the bus with HRQ and starts when HLDA comes;
- each transfer takes four clocks: ADSTB latches the high byte of the address from the data bus, then the read
  and write strobes come, with wait states while READY is low;
- verify, read and write transfers, with TC at the last of a block and MARK at every 128th;
- fixed or rotating priority, extended write, stop at TC, and autoload, in which channel 3 reloads channel 2.

The 8275 CRT controller makes the timing of a screen of characters from its character clock:

- the characters of a row, then HRTC for the horizontal retrace; the lines of a row on LC0 to LC3, and VRTC for
  the rows of vertical retrace;
- the code of each character on CC0 to CC6, for a font ROM, with VSP, LTEN, RVV, HLGT, GPA0 and GPA1;
- the rows by DMA, in bursts, while the row before is shown; an underrun blanks the rest of the frame;
- field attributes for blinking, reverse video, underline and highlight; the end of row and screen codes;
- the cursor in its four forms, the light pen, and IRQ at the start of the last row.

Not simulated in the 8275: the graphic character attributes, which show as blanks.

### Floppy disks

The WD37C65 is a floppy disk controller: the commands of the µPD765A, with a data separator and the
registers of a PC AT.

- SPECIFY, SENSE DRIVE STATUS, SENSE INTERRUPT STATUS, SEEK, RECALIBRATE, READ DATA, WRITE DATA, both also
  for deleted data, READ ID and FORMAT A TRACK, in MFM;
- multi-track transfers, skipping of deleted sectors, TC, and the errors of the status registers: missing marks,
  wrong cylinders, CRC errors and overruns;
- transfers by DMA or by the CPU, which polls the main status register;
- the base mode after a reset, and the AT mode after the first write to the Operations Register (LDOR). Then
  DS1, DS2, MO1 and MO2 come from that register, its bit 2 is a soft reset, and TC counts only with DACK;
- the data rate from the Control Register (LDCR): 500, 300 or 250 kb/s.

Not simulated in the WD37C65: READ A TRACK, the SCAN commands, FM, precompensation and the head load times.
Its clocks are not looked at: it keeps its own time, as from 16 MHz on CLK1.

`floppy-drive` is a 3.5" drive with the 34-pin interface of a PC. Its pins have the numbers of that
connector.

- Its disk is an image of a disk that a PC formatted: 720 KB or 1.44 MB. With no `image`, or with `inserted`
  off, the drive is empty.
- The disk keeps flux transitions, so the controller reads and writes it bit by bit.
- What the controller writes stays on the disk as it was written. The sectors that the drive can read back go
  into the image, which is saved when the run stops.
- `select` chooses drive A or B: the jumper of the drive, or the twist of its cable. `protect` protects the
  disk against writing.
- INDEX, TRK00, WPT, RDATA and DSKCHG are open collector: they need pull-up resistors. DSKCHG goes high at the
  first step with a disk in the drive.
- Steps less than 3 ms apart are reported.
- Boards leave it out, as it is on a cable. Turn on "board" to give it a header.

The drive is on the control panel, seen from the front. Its light is on while the drive is selected and its
motor turns. The slot shows whether a disk is in it, and the name of its file is below.

- Click the eject button to take the disk out. The drive first writes it to its file.
- Click the drive elsewhere, or right click it, for a menu:
  - Insert image... puts the disk of a file into the drive.
  - New image... asks for a size and a file, and makes an empty disk there. It is filled with E5, so CP/M
    sees an empty directory on it without formatting it.
  - Eject takes the disk out, as the button does.
  - Write protect opens or closes the window of the disk.

All of this also works while the circuit runs. The drive then tells the controller, on DSKCHG, that its disk
has changed. The project remembers the last disk and whether it is in the drive.

Many programs do not notice a new disk by themselves. Under CP/M 2.2, press Ctrl-C at the prompt after a change,
so that CP/M reads the directory again.

### W65C02S

The W65C02S is the CMOS 6502 of WDC. Each clock is one bus cycle, as the datasheet draws it:

- the address, RWB, SYNC, VPB and MLB change after the falling edge of PHI2; reads take the data at the next
  falling edge, and writes drive it while PHI2 is high;
- every cycle reads or writes, dummy cycles included, at the addresses the chip puts out;
- RDY low stops the CPU in any cycle, reads and writes alike. WAI pulls RDY low until an interrupt;
- IRQB, NMIB, RESB, SOB and BE, and STP;
- every opcode, the bit instructions RMB, SMB, BBR and BBS included. Unused opcodes are NOPs of the sizes and
  cycles that the datasheet gives;
- decimal mode, with valid N and Z flags and its extra cycle.

The timing follows the supply: the column for 5 V (14 MHz), 3.3 V (8 MHz), 2.5 V (4 MHz) or 1.8 V (2 MHz).

Not simulated:

- the one-instruction delay of an interrupt after a taken branch;
- the current that WAI draws when RDY is tied straight to VDD. Use a pull-up resistor, as the datasheet asks.

### 6507

The 6507 is the NMOS 6502 in 28 pins, with 13 address lines and no interrupts. Each clock is one bus cycle:

- PHI2 follows the clock on PHI0. The address and RW change after PHI0 falls; reads take the data at the next
  falling edge, and writes drive it while PHI2 is high;
- every cycle reads or writes, dummy cycles included: the read at the wrong page of an indexed address, and the
  unchanged byte that a read-modify-write instruction writes back before the result;
- RDY low stops the CPU at its next read; writes go on;
- RES low for two clocks, then high, starts the reset sequence;
- every opcode, the undocumented ones included: the stable ones as the NMOS chip does them, the unstable ANE and
  LXA with the constant EE, and the twelve that stop the chip until a reset;
- decimal mode with the flags of the NMOS chip, and the page bug of JMP (a).

`grade` chooses the timing: 1 MHz or 2 MHz. The chip sees addresses up to 1FFFh; the debugger shows them so.

### 6532

The 6532 has 128 bytes of RAM, two 8-bit ports with their direction registers, and a timer. It answers while PHI2
is high, when CS1 is high and CS2 low. RS low selects the RAM; RS high the ports and the timer.

- Port A reads its pins, port B its own outputs where they are outputs. Inputs have pull-ups inside.
- The timer counts down once every 1, 8, 64 or 1024 clocks, as the address of the write chooses. Past zero it sets
  its flag and counts down once a clock, until it is read again.
- An edge of PA7 sets the other flag. Each flag can pull IRQ low.
- RES clears the ports, their direction registers and the interrupt enables. The RAM and the timer keep their
  contents.

### TIA

The TIA makes the picture and the sound of the Atari 2600, and reads its controllers. It counts the clocks of OSC,
228 for each line of the picture, and gives the CPU a third of them on PHI0.

- The registers are those of the Stella programmer's guide. A write counts from the next pixel.
- WSYNC pulls RDY low until the next line begins.
- Two players, two missiles and the ball, with their copies, sizes, reflection, vertical delay and HMOVE; the
  playfield, with its mirror, score mode and priority; and the 15 collision latches.
- The picture comes out as three luminance bits, LUM0 to LUM2, and SYNC, open drain. COL carries the colour: the
  clock itself, later for each hue by the `hue_ns` parameter, and the burst in each blank.
- Two sound channels with their dividers, waveforms and volumes. Each volume closes weighted transistors from AUD0
  or AUD1 to ground.
- I0 to I3 for the paddles, grounded while VBLANK asks; I4 and I5 for the buttons, latched when VBLANK asks.

Not simulated: an HMOVE in the middle of a line moves the objects as one early in the line does, without the
details of the real chip.

### MC68000

The MC68000 does each bus cycle as Motorola's manual draws it, state by state on the clock:

- FC0 to FC2 and the address, then AS, UDS and LDS and R/W; DTACK, looked at in S5, with wait states until it
  comes; BERR, which ends the cycle with a bus error;
- byte and word accesses on the halves of the data bus, read-modify-write for TAS, and an address error for a
  word at an odd address;
- VPA with E and VMA for the peripherals of the 6800, and autovectors when VPA answers an interrupt acknowledge;
  VPA wins over DTACK, so a board may tie DTACK low;
- IPL0 to IPL2, each level looked at twice, with level 7 taken on its edge; vectors from the bus or autovectors;
- RESET and HALT: both low reset the chip, HALT alone stops it between cycles; the RESET instruction pulls RESET
  low, and a double fault pulls HALT low;
- every instruction with its clocks from the manual, and the trace, the exceptions and their stack frames.

`grade` chooses the timing: 8, 10 or 12 MHz.

Not simulated: BR, BG and BGACK, the bus arbitration, which is reported when BR goes low.

### MC68681

The MC68681 DUART has two serial channels, a counter/timer, six inputs and eight outputs:

- 5 to 8 data bits, parity, and 1 or 2 stop bits; the baud rates of both sets of the ACR, or the counter/timer;
- a receive FIFO of three characters, with its errors for each; the commands of the CR, break included;
- the counter/timer as a timer (a square wave on OP3) or as a counter, started and stopped by reads;
- the interrupts of the ISR under the IMR on INTR, and its own vector, from the IVR, when IACK is low;
- DTACK and INTR as open drain outputs; X1 and X2 for a crystal of 3.6864 MHz, or a clock on X1.

Not simulated, and reported when they are used: clocks from the IP pins, the local and remote loopback and
multidrop modes, the special functions of the outputs, and the automatic RTS and CTS.

### Logic array of the ZX81

The 2C184E is the logic array of the Sinclair ZX81. It makes the clock of the CPU, the picture, and reads the
keys and the tape.

- Its oscillator runs at `frequency`, 6.5 MHz, from the resonator on OSC. The CPU gets half of it on CLK.
- ROMCS is low for memory cycles below 4000h and RAMCS for those with A14 high. The ROM and the RAM repeat up to
  FFFFh.
- It shows the display file by letting the CPU run it. A fetch with A15 high, while the CPU does not halt, is a
  character when bit 6 of its byte is low. The chip then puts a NOP on the data bus, before the CPU's side of
  the resistors.
- In the refresh after it, it puts the row of the character's font on A0 to A8. It shifts that byte of the ROM
  out at 6.5 MHz, inverted when bit 7 of the character is set.
- A line lasts 207 clocks of the CPU. Its sync takes the last 15, and so does NMI while the NMI generator runs.
  A line counter counts the lines.
- IN from a port with A0 low reads the keys on KBD0 to KBD4, USA on D6 and the tape on D7. While the NMI
  generator is off, it also starts the vertical sync and holds the line counter at 0.
- OUT to any port ends the vertical sync. With A0 low it starts the NMI generator, with A1 low it stops it.
- VIDEO gives about 0 V for sync, 2.5 V for black and 5 V for white. Saving to tape uses the same pin.
- TAPE has CMOS levels, and a resistor of 10 kΩ to ground inside.

Not simulated in the 2C184E: the resonator, which is not solved, and the back porch of the later 2C210E.

### GAL16V8

The GAL16V8 takes the JEDEC file (.jed) that GAL assemblers make, as its parameter `image`:

- the simple, complex and registered modes that SYN and AC0 choose;
- each output's product terms, its XOR bit, and the first term as its enable where the mode has one;
- in the registered mode, the flip-flops clocked by pin 1, their outputs turned on by pin 11 low, and their
  setup time; at power-up their outputs are high;
- inputs that float read high, as the chip's pull-ups make them.

`speed` chooses the grade: 25, 15 or 10 ns. Without a file the chip is blank and drives nothing.

### TL16C550

The TL16C550 UART is the 16550 with FIFOs of 16 characters:

- 5 to 8 data bits, parity (even, odd or stuck), and 1 or 2 stop bits; the divisor latch, with the clock on XIN
  or a crystal on XIN and XOUT;
- the FIFOs, with their trigger levels and the timeout of four characters; without them, one character each way;
- the interrupts in the order of the data sheet on INTR, and the line and modem status with their changes;
- DTR, RTS, OUT1 and OUT2, CTS, DSR, DCD and RI, and the loopback mode;
- the chip selects, the read and write strobes of both polarities, and ADS, which holds the address;
- TXRDY and RXRDY in DMA modes 0 and 1.

The receiver works as if RCLK were tied to BAUDOUT, as it usually is: BAUDOUT is not driven, and RCLK is not
looked at.

### 8051 family

The 80C31, 80C32 and 87C51 do each bus cycle as their datasheets draw it.

- The 80C31 is the Philips one, with timer 2. Set `timer2` to false for others, such as Intel's.
- Not simulated: the strong pull-up that helps ports 1 to 3 for two clocks, the ONCE mode and the protection of
  the EPROM. The oscillator starts at once after power-down.

The Atmel chips keep their program in flash, given as `image`:

- The AT89C52 is a plain 8052 with 8K.
- The AT89S52 adds the second data pointer at 84h, and the watchdog (WDTRST: 1Eh and then E1h start it).
- The AT89C51RC2 has 32K and the counter array (PCA): capture, compare, toggling, 8-bit PWM and its watchdog,
  at P1.2 to P1.7.
- The AT89C51RC2 also has a watchdog with WDTPRG, and 1K of RAM inside that MOVX reaches (AUXR chooses how much).
- In X2 mode, set by CKCON or by the parameter `x2`, a cycle has six clocks and all parts run twice as fast.

Not simulated on the Atmel chips: the bits of CKCON that keep one part at the slower speed, the reset pulse that
a watchdog puts out at RST, programming through the pins and the boot ROM.

### PIC16F873 and PIC16F84A

The PIC16F873 takes the HEX file of its assembler or compiler, with the configuration word and the contents of
the EEPROM. Its `type` is 16F873A, with comparators, or 16F873 without them.

It has:

- all its timers and both PWM outputs;
- the asynchronous USART, SPI, and I2C as master and as slave;
- the A/D converter, the watchdog and sleep;
- writes of a program into its own flash.

The flash goes back to the HEX file at the next start. The EEPROM is kept.

Not simulated: the synchronous USART, I2C slaves with 10-bit addresses, the reference voltage at RA2, code
protection, programming through the pins, the debugger and brown-outs.

The PIC16F84A is the same core with 1K words of flash, 68 bytes of RAM, 64 bytes of EEPROM, timer 0, the
watchdog and sleep. Its EEPROM interrupt is EEIE in INTCON and EEIF in EECON1, as on the real chip.

### ATmega328P and ATmega8515

They run one cycle for each edge of their clock, with the cycles of the AVR instruction set manual. What an
instruction writes to a port reaches the pin at the end of its last cycle.

The `image` is the Intel HEX of `avr-objcopy -O ihex` on the ELF file:

- the EEPROM comes with it, at 810000h;
- the fuses that the program gives with `FUSES` come with it, at 820000h;
- `lfuse`, `hfuse` and `efuse` override them, as avrdude would write them.

A new chip runs from its internal oscillator divided by 8, at 1 MHz. The fuses choose a crystal, an external
clock, CKDIV8, CKOUT, the start-up times, BOOTRST and the boot size, and WDTON.

Both chips have:

- the ports with pull-ups, and the external and pin change interrupts;
- the timers with all their PWM modes and input capture;
- the asynchronous USART, SPI as master and slave, and the analog comparator;
- the EEPROM, the watchdog and the sleep modes.

The 328P also has the ADC, timer 2 and the TWI as a master. The 8515 has the external memory bus with ALE, its
wait states and the bus keeper.

Not simulated: SPM, lock bits, the synchronous USART, TWI slaves, timer 2 with a watch crystal, the brown-out
detector, debugWIRE, OSCCAL and an external RC oscillator. Pins are read without the delay of the synchronizer.

### PIC18F4550

The PIC18F4550, and the PIC18LF4550 with `type`, run four Q states for each instruction cycle. They have the full
instruction set, and the extended one when XINST is set.

The `image` is the Intel HEX of XC8 or gpasm: flash, the ID words, the configuration words at 300000h and the
EEPROM at F00000h.

The configuration chooses the clock:

- a crystal or an external clock;
- the PLL that makes 96 MHz from a 4 MHz input, with a warning when PLLDIV does not give 4 MHz;
- the CPU dividers, the internal oscillator block, and timer 1 as clock;
- two-speed start-up and the fail-safe monitor.

The PLL locks 2 ms after the oscillator start-up timer.

It has:

- priority interrupts with the fast stack, and the 31-level stack with STVREN;
- table reads and writes with flash erase and write, and the EEPROM;
- timers 0 to 3;
- CCP1 and CCP2 with capture, compare, the special event and PWM;
- the enhanced PWM of CCP1: half and full bridge, dead band, auto-shutdown;
- the 10-bit ADC with its acquisition time, the comparators with their voltage reference, and the HLVD;
- the EUSART: asynchronous, with 16-bit baud rates, break and wake-up;
- the MSSP as SPI master and slave, and as I2C master and 7-bit slave;
- the watchdog, sleep and the idle modes.

The F part warns when its supply is below 4.2 V.

Not simulated: USB, the streaming parallel port, the synchronous EUSART, auto-baud, 10-bit I2C addresses, the
brown-out reset, the CVREF output pin, OSCTUNE, code protection, writes to the configuration words and the
in-circuit debugger. The SPI master samples in the middle of the bit, whatever SMP says.

### MSP430

The MSP430G2231, G2452, F1122, F1222, F2132 and F1612 share one core. Each edge of MCLK is one CPU cycle, with
the cycle counts of the user guides.

The `image` is the Intel HEX of `msp430-elf-objcopy -O ihex`, with the vectors at FFE0h and, if the program has
it, information memory.

Clocks:

- the DCO, with its typical frequencies by RSEL, DCO and MOD;
- the 12 kHz VLO of the G2 chips;
- LFXT1 from what arrives at XIN: a watch crystal, a fast crystal on the F1 chips, or a digital clock;
- XT2 on the F1612;
- MCLK, SMCLK and ACLK with their dividers. The low power modes stop what they stop.

The calibration bytes of the G2 chips and the F2132 come from the same DCO model: CALBC1_1MHZ, and also 8, 12
and 16 MHz on the G2452 and F2132.

All chips have the ports with edge interrupts, Timer_A with its modes, output units and capture inputs, the
watchdog as watchdog and interval timer, and the flash controller with its keys, timing generator and segment
A lock.

By chip:

- G2: pull resistors on the ports, and the USI as SPI and I2C master and slave.
- G2231 and G2452: the ADC10 with both references, the temperature sensor and the data transfer controller.
- G2452: Comparator_A+.
- F1222: USART0 as a UART with its modulation, and as SPI master.
- F2132: two Timer_A, USCI_A0 as a UART (with oversampling) or SPI master and slave, and USCI_B0 as SPI or I2C
  master and slave.
- F1612: USART0 and USART1, the hardware multiplier, Timer_B7 with its compare latches and counter lengths,
  ports 4 to 6, and the RAM mirror at 200h.
- F1612: the ADC12 with its sequences, triggers and reference on VREF+, and two DAC12s with real analog
  outputs, grouping and timer triggers.
- F1612: the DMA controller with all its modes and triggers.

Not simulated:

- the pin oscillators of the G2 ports, the external DCO resistor and the comparator filter;
- the USART SPI slave and I2C mode;
- the grouped compare latches and TBOUTH of Timer_B;
- the settling time and offset of the DAC12. Its output is not held below AVCC; a warning tells;
- DMA transfers in the middle of an instruction. They wait for its end;
- ENNMI, the supply voltage supervisor and the oscillator fault interrupt (OFIFG is set);
- the brown-out reset, JTAG and the bootstrap loader;
- the USCI IrDA, automatic baud rate, multiprocessor modes, 10-bit I2C addresses and I2C multi-master mode.

The F1122 and F1222 come in SOIC, the F2132 in TSSOP and the F1612 in LQFP-64. On a protoboard they sit on an
adapter to a DIP.

### Clocks

The DS1287 and DS12C887 start with the time of your computer, or with that of their `time` parameter. They go
on while the circuit has no supply.

They start as chips that have been in use: running, with BCD and 24 hours.

The DS1302 talks over three wires: CE, SCLK and I/O. It also starts with the time of your computer or of
`time`, and it keeps its 31 bytes of RAM in `image`.

- Commands, single bytes and bursts of the clock or the RAM, as in the datasheet;
- CH in the seconds stops the clock, and WP in the control register blocks writes;
- 12 or 24 hours, and the day of the week that the program set.

Not simulated in the DS1302: its crystal, which can be left out, and the trickle charger, which only keeps the
byte written to it. The time starts again from `time` at each run.

### Cassette player

`cassette-player` plays a tape from a file into the tape input of a computer. OUT is high or low, as the signal
on the tape is above or below its middle, behind 100 Ω.

- A WAV file of 8 or 16 bits plays its first channel.
- A .p file is a program of the ZX81, as SAVE writes it. The player makes the signal of the ZX81 from it.
- The tape plays from its start as soon as it is in, and stops at its end.
- Boards leave it out, as it is on a cable. Turn on "board" to give it a jack.

The player is on the control panel. Click it, or right click it, for a menu: Insert image... puts in a tape and
plays it; Eject takes it out. On the command line, `--insert CAS1=FILE` does the same.

`extras/tools/zx81_p.py` makes a .p file from a BASIC listing in text.

### Video monitor

`video-monitor` is a black and white monitor for composite video. Its input is 75 Ω, or more with the `ohms`
parameter.

- The lowest level of the signal is the sync tip. Less than 0.15 V above it is sync, 0.3 V above it black and
  1 V above it white.
- A sync pulse of up to 16 µs ends a line. A longer one is the vertical sync.
- The picture shows all that lies between the sync pulses: each line across `dots` dots, and as many rows as
  there were lines.

Right click it to choose the colour of the phosphor: white, green or amber.

### Colour monitor

`colour-monitor` has separate inputs for the luminance, Y, and the colour carrier, C, such as the TIA gives.

- Y works as the black and white monitor's input. The parameters `black` and `white` set those levels above the
  sync tip.
- C is a square wave of about 3.58 MHz. Its edges in the first 8 µs after a sync pulse are the burst. Later ones
  give the hue by how late they come after the burst, as in NTSC. Where C stays still, the picture is grey.

### LCDs

`lcd-character` is the usual module with an HD44780, from 8x2 to 40x2 characters. The `size` parameter chooses.

- Right click an LCD to choose its size or its colour: green with dark dots, blue with white dots, or grey.
- The colour also changes while the circuit runs.
- `lcd-128x64` has two KS0108. `lcd-5110` is the one of the Nokia 5110.

As on real LCDs:

- Contrast depends on the voltage between VDD and VO. Without a voltage near 0 V at VO nothing shows.
- An LCD that no program has set up shows dark boxes in its first row.
- Writes that come while the controller is busy are lost, with a warning.

The dots have no inertia. All characters are those of the ROM with Japanese letters (A00). The 5x10 font is
drawn as the 5x8 one.

`lcd-i2c` is the same LCD behind the usual backpack with a PCF8574 at 27h, or 38h to 3Fh for a PCF8574A:

- P0 is RS, P1 R/W, P2 E, P3 the backlight, and P4 to P7 the data.
- The trimmer of the backpack is the parameter `contrast`. Turn it with the mouse wheel.

`oled-128x32` is the small OLED with an SSD1306 at 3Ch.

- Like the real one, it stays dark until a program switches on its charge pump.
- Its memory starts with noise.
- Scrolling is not simulated.

Both I2C modules have pull-up resistors on SDA and SCL, as most boards do. Set `pullups` to false for one without.

On protoboards the LCDs, the 5110 and the OLED plug in by their row of pins, and their boards lie above the
others. The LCD with the backpack stands beside the boards and is wired to its four pins.

## Example circuits

The examples are in `circuits/examples`. Open one, press F5, then click switches and turn knobs.

All the instruments:

- `instruments`: every instrument, fed by the others. What you type in the terminal comes back to it, and shows on
  the oscilloscope and the logic analyzer. A clock starts the bursts of the function generator, on a second
  oscilloscope.

- `function-generator`: a sweep through a filter, and bursts, on an oscilloscope.

Plots:

- `transistor-preamp`: a common emitter stage with a 2N3904, with its frequency response, its state of rest and
  the curves of its transistor.
- `opamp-filter`: a fourth-order low-pass filter of 1 kHz with a TL072, with its frequency response and a DC sweep
  that shows how far its output reaches.

Analog and logic:

- voltage dividers, a transistor astable, a Colpitts oscillator, a UJT oscillator;
- an op-amp, a comparator, voltage regulators;
- an LED chaser, a running light with an NE558, CMOS oscillators;
- an address decoder inside an EPM7064S;
- `jumper-address`: three shunts set the address of a 74LS138, and one of eight LEDs lights;
- `keypad`: a 74C923 with 16 keys;
- `lcd-counter`: a bare static LCD that counts at 2 Hz from 00 after an RC power-on reset. Two CD4543s drive it,
  with the backplane on their phase inputs;
- `phase-locked-loop`: two CD4046;
- `sound-effects`: a siren with an SN76477;
- `sound-lab`: a demo board with every function of the SN76477 on switches and knobs, after the circuit on its
  Wikipedia page, with presets for a few sounds;
- `ltc1043-switch`: an LTC1043 as a changeover switch for analog signals, driven at COSC;
- `speaker-booster`: a TL072 with an HA5002 inside its loop, to drive an 8 Ω speaker.

Z80:

- `z80-ctc-lamps`: a small Z80 computer with a CTC, an 82C55 and a ULN2003. Its program `lamps.asm` runs on
  interrupts.
- `z80-pio-leds`: a Z80 that moves a light over eight LEDs through a PIO. Its program is `leds.asm`.

8080A and 8085A:

- `8080-serial`: an 8080A with its 8224 and 8228, RAM, a ROM and an 8251A. It greets the terminal and sends back
  what you type, in capitals. Its program is `serial.asm`.
- `8085-serial`: the same with an 8085A, whose serial port is SID and SOD, timed by the program.

CP/M runs on both, from a CompactFlash card: see `extras/circuits/intel-cpm` in [extras/README.md](../extras/README.md).

MC68000:

- `68000-computer`: an MC68000 at 8 MHz with two 27C256s and two 62256s, an MC68681 DUART for the terminal and
  the clock, and a CompactFlash card. Its program `rom.c` is a monitor: D shows memory, M changes it, G runs a
  program, T tells the time, and B starts a small BASIC. The BASIC keeps its programs on the card:
  1. Type FORMAT once, to make a file system on the blank card.
  2. Type SAVE "NAME", LOAD "NAME", DIR and DEL "NAME" to keep, get, list and delete programs.
  3. Type BYE to go back to the monitor.

  The card's file is `memory/CF1.bin`.

W65C02S:

- `6502-serial`: a W65C02S with RAM, a ROM and a 68B50 serial port. It greets the terminal and sends back what you
  type, in capitals. Its program is `serial.s`.

8051:

- `87c51-lights`: an 87C51 alone, with its program `lights.asm` in its own EPROM.
- `rc2-breathing`: five LEDs that the counter array of an AT89C51RC2 dims.
- `dac1600-pwm`: an AT89S52 that writes and reads the registers of a DAC1600 from a terminal.

PIC:

- `pic-voltmeter`: a PIC16F873 that shows the voltage of a potentiometer with four digits.
- `pic-clock`: a PIC16F873 with a character LCD.
- `pic-scope`: a small oscilloscope on a graphic LCD.
- `pic-i2c`: an LCD with a backpack and an OLED on one I2C bus.
- `pic84-chaser`: a light chaser with a PIC16F84A.
- `pic18-meter`: a voltmeter with a PIC18F4550 at 48 MHz, an I2C LCD and a terminal.

AVR:

- `avr-meter`: a voltmeter with an ATmega328P, an I2C LCD and PWM.
- `rgb-tester`: a tester for a WS2812B chain and plain RGB LEDs.
- `tft-sd`: the 1.8 inch TFT board with its SD card on an ATmega328P at 3.3 V, showing a picture from the card.
- `relay-matrix`: see below.

MSP430:

- `msp430-meter`: a voltmeter with an MSP430G2452, an I2C OLED and PWM.

### Relay matrix

`relay-matrix` has 32 TQ2 relays that join 8 point pairs of a 7805 circuit to a bench supply, a voltmeter, an
ammeter and a scope. An ATmega328P sets them through 74HC595s and ULN2003s.

Its program `matrix.c` takes from a terminal the setup of the probe wires, the rails of the circuit and the
instruments. It refuses every relay that would short a source or set two sources against each other.

## Extras

The Searle Z80 computers, CP/M and BASIC-52 are demonstrations, kept apart in `extras/`. They need ROMs and
files that are not part of Theseus. [extras/README.md](../extras/README.md) tells where to get them, how to run
the computers, how to make and change their disk images, and how to write one to a real SD card.

Nothing else needs that folder. Its tests are built with `-DTHESEUS_EXTRAS=ON`.

## Symbol editor

`build/theseus-symbols [MODULE]` shows and edits the symbol of a module.

The window has three parts:

- Left: the symbols that several modules share (`modules/symbols`, see [the module API](module-api.md)), the
  primitives that gate chips are drawn from, and the modules by folder. Each shared symbol lists the modules
  that use it. Modules without a symbol of their own are grey.
- Middle: the KiCad text of the symbol.
- Right: the drawing, as the schematic shows it. It follows the text as you type. Text that does not parse keeps
  the last good drawing and says why.

Below the drawing are the problems:

- pins of module.json that are not drawn;
- drawn pins that module.json does not have;
- pins drawn twice;
- pins off the 1.27 mm grid.

Pins match by number. Grey notes name pins whose names differ from module.json, bars over names aside. That is
allowed, since the drawing may follow the datasheet.

Controls:

- The mouse on a pin shows its number, name, place, direction and length, as the file writes them (millimetres,
  y up). A click on it finds it in the text.
- The wheel zooms, the right or middle button pans, F fits.
- Unit picks one unit or all of them side by side.
- Turn (Ctrl+R) and Mirror (Ctrl+M) show the placed part.
- Box from module.json (Ctrl+B) starts a plain symbol from the pins: inputs on the left, the rest on the right,
  supplies at the top and bottom.
- Save (Ctrl+S) writes the file in the module's source folder, and its copy in `build/modules`, which Theseus
  reads.
- In Theseus, View > Reload symbols (Ctrl+Shift+L) shows the new symbol without opening the project again.
- A file changed by another editor is read again, unless there are unsaved edits.

The toolbar shows the generator that the file names:

- `theseus_import_symbols`: copied from KiCad's libraries by `tools/import_symbols.py`;
- `theseus_draw_symbols`: drawn by `tools/draw_symbols.py`;
- `theseus_symbols`: made or edited by hand.

Saving marks the file `theseus_symbols`, and asks first when the file was made by something else. The two
scripts write only files that are new or that name them as generator, so they never overwrite a symbol made by
hand. `--force` makes them do it anyway.

`theseus-symbols --check [MODULE...]` prints the problems of the symbols, of all modules when none is named.

## Command line

`build/theseus` without arguments lists all commands and options.

Running:

- `theseus run PROJECT` runs a circuit. `--board` runs its protoboard, `--pcb` its printed circuit board.
- `--live` connects the terminal to your console. Ctrl-] quits.
- `--corner max` uses worst-case delays.
- `--strict` corrupts data on timing violations.
- `--set X1.frequency=12000000` changes any part.
- `--set-live RV1.position=20` changes a part between steps of the run.
- `--measure NET=TIME` prints the lowest, highest and mean voltage, and the frequency, of a net.
- `--look DS1` prints what an LCD shows.
- `--insert FD1=FILE` puts a disk into a drive, and `--eject FD1` takes it out. `--save FD1=FILE` keeps what
  the circuit wrote on it.
- `--vcd FILE` records all signals for GTKWave. Analog nets are in the scope `volts` as real numbers, sampled
  every microsecond (`--vcd-step` changes it) and written when they move by a millivolt.

For example:

```
build/theseus run circuits/examples/ujt-oscillator/ujt-oscillator.theseus --run 50ms --measure B1=50ms
```

Building:

- `theseus build PROJECT` builds the programs of a project. `theseus run` does it too, before it starts.
- `theseus board PROJECT NEW_PROJECT` places and wires a schematic on protoboards.
- `theseus pcb PROJECT NEW_PROJECT` places the parts on a printed circuit board. `--layers 1`, `--no-jumpers`
  and `--home` set one copper layer, no wire jumpers and tracks to etch at home.
- `theseus arrange PROJECT NEW_PROJECT` arranges them. When the project has no board yet, or with `--grow`, the
  board gets as big as they need.
- `theseus route PROJECT NEW_PROJECT` routes them. `--seconds N` sets the router time, `--move-parts` lets parts
  move to make room.
- `theseus gerber PROJECT FOLDER` writes the fabrication files.
- `theseus kicad PROJECT FILE.kicad_pcb` writes the board for KiCad.
- `theseus dsn PROJECT FILE.dsn` and `theseus ses PROJECT FILE.ses NEW_PROJECT` go to an outside router and back.
- `theseus plot PROJECT [NEW_PROJECT]` computes the plots of all sheets and prints what they show. With a second
  project, it writes the results there.

The graphical program:

- `theseus-gui --image FILE --run MS PROJECT` draws a sheet into a picture after running it for a while.
- `theseus-gui --sheet FILE PROJECT` writes the build sheet of a protoboard.

## Tests

Run all tests with `ctest --test-dir build`.

- `engine`: delays, edges, drive strengths, conflicts and wiring errors.
- `design`: symbols, connections, protoboards, project files, and the design check of the PIO board.
- `subcircuits`: shared and nested contents, pins that change, pinouts of the Altera chips, and random logic
  that must do the same inside a chip as outside.
- `analog`, `parts`: devices against calculated values, and typical circuits with every analog part.
- `example-*`: the circuits in `circuits/examples` and the PIO board.
- `wire-*`, `board-*`: some of these circuits on protoboards that Theseus has wired itself.
- `pcb-*`: a divider that runs from the copper of its board, fabrication files, and the parts of the PIC18 meter
  placed on a board that keeps the rules.
- `gui`: draws and runs circuits in the real window, with mouse and keys, without a display.
- `z80`: the clocks of the Z80 instructions on the pins, against the Zilog user manual.
- `direct_bus`: a Z80 that switches memory banks and changes its own code, with `bus` set to `direct` and to `pins`.
- `abuse`: random circuits, parts with open, shorted or reversed pins, random ROM contents.
  `build/tests/test_abuse build/modules circuits 300 SEED` tries others.
- `boards`: random protoboards and damaged project files. The GUI test also clicks and types at random; set
  `MISCHIEF=60` for 60 rounds.

Tests that need outside tools or files:

- `avr-atmega328p`, `avr-atmega8515`: a program works out checksums of 8, 16 and 32-bit arithmetic, sorting and
  strings, and the simulated computer must agree. Also the EEPROM, a timer interrupt and 1 kHz from timer 1.
  `avr-periph` tries the USART, SPI, INT0, pin change, sleep, the watchdog and the comparator; `avr-xmem` the
  external memory bus. They need avr-gcc.
- `pic18f4550`: the same checksums (`tests/check/` is shared) on the PIC18F4550 at 48 MHz through the PLL, with
  the EEPROM, floating point, interrupts of both priorities and 5 kHz PWM. Needs XC8 and the device pack of
  MPLAB X.
- `msp430*`: the same checksums and the peripherals of each MSP430: flash writes, low power modes, timers, PWM,
  the ADCs, the DACs, the DMA, and serial ports talking to a 24C04 and to a second MSP430. They need TI's
  msp430-gcc.
- `i8080-states`: the states of every opcode of the 8080 and the 8085, with conditions taken and not taken.
- `i8080-check-*`, `i8085-check-*`: a computer with an 8080A, and one with an 8085A, at the fastest and the
  typical timing: interrupts, HLT, SID and SOD, and the 8251A. Needs pasmo.
- `w65c02s-check`: a program checks the results and flags of each group of W65C02S instructions, interrupts and
  WAI included, on a computer with a 68B50. Needs ca65 and ld65.
- `z80-lockstep`: random code compared with RunCPM's Z80 after every instruction. Needs RunCPM next to this
  project's parent folder, or `-DRUNCPM_DIR=...`.

The tests of the Searle computers, CP/M and BASIC-52 are in `extras/`, and are added with
`-DTHESEUS_EXTRAS=ON`. See [extras/README.md](../extras/README.md).

`build/tests/test_z80_zex build/modules ZEXALL.COM` runs the full instruction exerciser. It takes a long time on
all cores, so it is not part of `ctest`.

`build/tests/test_i8080_exercise PROGRAM.COM [8085]` runs a CP/M program that tests the 8080's instructions, such
as an instruction exerciser, on the 8080 or the 8085. It prints what the program prints through BDOS functions 2
and 9, and fails when that has "ERROR" or "FAIL" in it.

`build/tests/test_w65c02s_steps FOLDER` runs the W65C02S through tests of one instruction each, and compares every
bus cycle. FOLDER holds a JSON file per opcode, `00.json` to `ff.json`: an array of tests, each with the registers
and memory before (`initial`) and after (`final`), and the cycles between (`cycles`, as `[address, value, "read"
or "write"]`).

`build/tests/test_m6502_steps FOLDER` does the same for the NMOS 6502 of the 6507, with files of the same kind.
