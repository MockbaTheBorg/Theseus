add_executable(test_engine engine.cpp)
target_link_libraries(test_engine PRIVATE theseus_core)
add_test(NAME engine COMMAND test_engine ${CMAKE_BINARY_DIR}/modules)

add_executable(test_analog analog.cpp)
target_link_libraries(test_analog PRIVATE theseus_core)
add_test(NAME analog COMMAND test_analog)

add_executable(test_parts parts.cpp)
target_link_libraries(test_parts PRIVATE theseus_core)
add_test(NAME parts COMMAND test_parts ${CMAKE_BINARY_DIR}/modules)

add_executable(test_chips chips.cpp)
target_link_libraries(test_chips PRIVATE theseus_core)
add_test(NAME chips COMMAND test_chips ${CMAKE_BINARY_DIR}/modules)

add_executable(test_mcs51 mcs51.cpp)
target_link_libraries(test_mcs51 PRIVATE theseus_core)
add_test(NAME mcs51 COMMAND test_mcs51 ${CMAKE_BINARY_DIR}/modules)
add_executable(test_direct_bus direct_bus.cpp)
target_link_libraries(test_direct_bus PRIVATE theseus_core)
add_test(NAME direct_bus COMMAND test_direct_bus ${CMAKE_BINARY_DIR}/modules)
add_executable(test_pic16 pic16.cpp)
target_link_libraries(test_pic16 PRIVATE theseus_core)
add_test(NAME pic16 COMMAND test_pic16 ${CMAKE_BINARY_DIR}/modules)
add_executable(test_lcd lcd.cpp)
target_link_libraries(test_lcd PRIVATE theseus_core)
add_test(NAME lcd COMMAND test_lcd ${CMAKE_BINARY_DIR}/modules)

add_executable(test_design design.cpp)
target_link_libraries(test_design PRIVATE theseus_design)
add_test(NAME design COMMAND test_design ${CMAKE_BINARY_DIR}/modules ${CMAKE_SOURCE_DIR}/circuits/examples/z80-pio-leds)
set_tests_properties(design PROPERTIES PROCESSORS 8) # it routes on 8 threads, and has a limit of time for that
add_executable(test_one_layer one_layer.cpp)
target_link_libraries(test_one_layer PRIVATE theseus_design)
add_test(NAME one_layer COMMAND test_one_layer ${CMAKE_BINARY_DIR}/modules ${CMAKE_SOURCE_DIR}/circuits)
add_executable(test_build build.cpp)
target_link_libraries(test_build PRIVATE theseus_firmware)
add_test(NAME build COMMAND test_build)

add_executable(test_subcircuit subcircuit.cpp)
target_link_libraries(test_subcircuit PRIVATE theseus_design)
add_dependencies(test_subcircuit theseus)
add_test(NAME subcircuits COMMAND test_subcircuit ${CMAKE_BINARY_DIR}/modules)

add_executable(test_abuse abuse.cpp)
target_link_libraries(test_abuse PRIVATE theseus_design)
add_test(NAME abuse COMMAND test_abuse ${CMAKE_BINARY_DIR}/modules ${CMAKE_SOURCE_DIR}/circuits 80)

add_executable(test_board board.cpp)
target_link_libraries(test_board PRIVATE theseus_design)
add_test(NAME boards COMMAND test_board ${CMAKE_BINARY_DIR}/modules ${CMAKE_SOURCE_DIR}/circuits)

if(TARGET theseus_gui_parts)
  add_executable(test_gui gui.cpp)
  set_target_properties(test_gui PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}) # beside the themes
  target_link_libraries(test_gui PRIVATE theseus_gui_parts Qt6::Test)
  # With the extras the window also draws the Searle computers, and runs them where their ROMs are there.
  if(THESEUS_EXTRAS)
    set(gui_searle searle=${CMAKE_SOURCE_DIR}/extras/circuits/searle-z80)
  endif()
  add_test(NAME gui COMMAND test_gui ${CMAKE_BINARY_DIR}/modules ${CMAKE_SOURCE_DIR}/circuits/examples/z80-pio-leds ${gui_searle})
  add_executable(test_debugger debugger.cpp)
  target_link_libraries(test_debugger PRIVATE theseus_gui_parts)
  add_test(NAME debugger COMMAND test_debugger ${CMAKE_BINARY_DIR}/modules ${CMAKE_SOURCE_DIR}/circuits)
  set_tests_properties(debugger PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  set_tests_properties(gui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# The instruction-level Z80 of RunCPM (https://github.com/MockbaTheBorg/RunCPM) is the oracle.
set(RUNCPM_DIR ${CMAKE_SOURCE_DIR}/../../RunCPM/RunCPM CACHE PATH "Folder with RunCPM's cpu1.h")
if(EXISTS ${RUNCPM_DIR}/cpu1.h)
  add_library(z80_oracle STATIC z80_oracle.c)
  target_include_directories(z80_oracle SYSTEM PRIVATE ${RUNCPM_DIR})
  set_target_properties(z80_oracle PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
  target_compile_options(z80_oracle PRIVATE -w)
  add_executable(test_z80_lockstep z80_lockstep.cpp)
  target_link_libraries(test_z80_lockstep PRIVATE theseus_core z80_oracle)
  add_dependencies(test_z80_lockstep modules_cpu_z80)
  add_test(NAME z80-lockstep COMMAND test_z80_lockstep ${CMAKE_BINARY_DIR}/modules 1500000)
else()
  message(STATUS "RunCPM not found: Z80 lockstep test skipped")
endif()

if(NOT WIN32) # it runs the exercisers side by side in processes of their own
  add_executable(test_z80_zex z80_zex.cpp)
  target_link_libraries(test_z80_zex PRIVATE theseus_core)
  add_dependencies(test_z80_zex modules_cpu_z80)
endif()
# Not part of ctest: it takes a long time. See README.md.

add_executable(test_w65c02s_steps w65c02s_steps.cpp)
target_link_libraries(test_w65c02s_steps PRIVATE theseus_core)
add_executable(test_m6502_steps m6502_steps.cpp)
target_link_libraries(test_m6502_steps PRIVATE theseus_core)
# Not part of ctest: they need test files that are not in this project.

# Every example runs without warnings, and one of its nets does what it should.
# The programs of the projects are made from their sources, not kept in git. One test makes them all
# before the tests that run them, so that two tests never make the same program at once.
file(GLOB_RECURSE projects ${CMAKE_SOURCE_DIR}/circuits/*.theseus)
add_test(NAME programs COMMAND sh -c "for p in \"$@\"; do ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> build \"$p\" || exit 1; done" sh ${projects})
set_tests_properties(programs PROPERTIES FIXTURES_SETUP programs FAIL_REGULAR_EXPRESSION "error")
function(small_example name expected)
  add_test(NAME example-${name} COMMAND theseus run ${CMAKE_SOURCE_DIR}/circuits/examples/${name}/${name}.theseus --run 20ms ${ARGN})
  set_tests_properties(example-${name} PROPERTIES PASS_REGULAR_EXPRESSION "${expected}" FAIL_REGULAR_EXPRESSION "warning:;error:")
endfunction()
small_example(voltage-dividers "mean 1\\.66" --measure LOADED=1ms)
small_example(transistor-astable "1\\.[789][0-9]* Hz" --measure C2=5s)
small_example(colpitts-oscillator "1\\.1[6-9][0-9]*e\\+06 Hz" --measure COLLECTOR=20us)
small_example(ujt-oscillator "2[4-6][0-9]\\.?[0-9]* Hz" --measure EMITTER=20ms)
small_example(opamp-inverting "-4\\.9[0-9]* to 4\\.9[0-9]* V.* 1000 Hz" --measure OUT=10ms)
small_example(transistor-preamp "-0\\.1[23][0-9]* to 0\\.1[34][0-9]* V" --run 1s --measure OUT=20ms)
small_example(opamp-filter "-0\\.9[0-9]* to 0\\.9[0-9]* V" --measure OUT=10ms)
# The plots on the sheets of the examples, computed again.
add_test(NAME plots-transistor-preamp COMMAND theseus plot ${CMAKE_SOURCE_DIR}/circuits/examples/transistor-preamp/transistor-preamp.theseus)
set_tests_properties(plots-transistor-preamp PROPERTIES PASS_REGULAR_EXPRESSION
                     "peak 22\\.[0-9] dB at [12][0-9]\\.[0-9] kHz.*3 dB at 3[0-9]\\.[0-9] Hz.*Q1.C: 5\\.[89][0-9] V.*hFE 1[0-9][0-9]")
add_test(NAME plots-opamp-filter COMMAND theseus plot ${CMAKE_SOURCE_DIR}/circuits/examples/opamp-filter/opamp-filter.theseus)
set_tests_properties(plots-opamp-filter PROPERTIES PASS_REGULAR_EXPRESSION "OUT: [^\n]*3 dB at 9[0-9][0-9] Hz.*10\\.[0-9] V to 10\\.[0-9] V")
small_example(function-generator "SWEEP: -?[12]\\.[^\n]* to [12][^\n]*\nBURST: -1\\.5[^\n]* to 1\\.5[^\n]*\nSYNC: [^\n]* 50 Hz" --measure SWEEP=20ms --measure BURST=20ms --measure SYNC=100ms)
small_example(comparator " 2 Hz" --measure OUT=2s)
small_example(voltage-regulators "mean 4\\.99[0-9]* V.*mean 6\\.5" --measure +5V=1ms --measure ADJ_OUT=1ms)
small_example(led-chaser " 7\\.[01][0-9]* Hz" --measure CLOCK=2s)
small_example(decade-counter "UQD: [^\n]* 1\\.0[0-9]* Hz[^\n]*\nTQA: [^\n]* 0\\.5[0-9]* Hz" --measure UQD=2s --measure TQA=12s)
small_example(address-decoder "ROM_CS_N: 0\\.2[^\n]*\nRAM_CS_N: 3\\.5[^\n]*\nRAM_CS_N: 0\\.2" --set-live SW1.closed=true --set-live SW2.closed=true
              --set-live SW3.closed=true --measure ROM_CS_N=1ms --measure RAM_CS_N=1ms --set-live SW1.closed=false --run 1ms --measure RAM_CS_N=1ms)
small_example(jumper-address "Y4: 0\\.[0-9]*[^\n]*\nY1: 3\\.5" --measure Y4=1ms --measure Y1=1ms)
add_test(NAME example-jumper-address-moved COMMAND theseus run ${CMAKE_SOURCE_DIR}/circuits/examples/jumper-address/jumper-address.theseus
         --set JP1.shunts=3-4,5-6 --run 1ms --measure Y4=1ms --measure Y1=1ms)
set_tests_properties(example-jumper-address-moved PROPERTIES PASS_REGULAR_EXPRESSION "Y4: 3\\.5[^\n]*\nY1: 0\\."
                     FAIL_REGULAR_EXPRESSION "warning:;error:")
small_example(cmos-oscillators " 64[0-9]\\.?[0-9]* Hz.* 24[0-9]\\.?[0-9]* Hz" --measure SCHMITT=50ms --measure DIV16=100ms)
small_example(quad-timer " 1\\.3[0-9]* Hz" --run 50ms --press SW1=50ms --measure OUT3=4s)
small_example(87c51-lights "Pattern 1.*Pattern 2" --expect "Pattern 1" --run 100ms --press SW2=20ms --expect "Pattern 2")
small_example(6502-serial "W65C02S ready.*HELLO" --expect "ready" --send "hello\\r" --expect "HELLO")
small_example(8080-serial "8080A ready.*HELLO" --expect "ready" --send "hello\\r" --expect "HELLO")
small_example(8085-serial "8085A ready.*HELLO" --expect "ready" --run 5ms --send "hello\\r" --expect "HELLO")
small_example(68000-computer "68000 monitor.*\n1\r\n4\r\n9\r\n16\r\n25\r\nOK.*SQ\\.BAS +[0-9]+\r\n1 file" --expect "> " --send "b\\r"
  --expect "OK" --send "10 for i=1 to 5:print i*i:next\\r" --send "format\\r" --expect "OK" --send "save \"sq\"\\r"
  --expect "OK" --send "new\\r" --send "load \"sq\"\\r" --expect "OK" --send "run\\r" --expect "25" --send "dir\\r"
  --expect "file")
small_example(z80-ctc-lamps "0\\.6[34][0-9]* Hz.*61\\.0[0-9]* Hz" --measure K0=4s --measure INT_N=100ms)
small_example(crystals " 2 Hz.* 244\\.[0-9]* Hz" --measure TWO_HERTZ=3s --measure SLOW=100ms)
small_example(keypad "A: 0 to 0[^\n]*\nB: [2-5][^\n]*\nC: [2-5][^\n]*\nD: 0 to 0" --press SW7=20ms --measure A=1ms --measure B=1ms --measure C=1ms --measure D=1ms)
small_example(phase-locked-loop " 4[78][0-9][^\n]*\nFAST[^\n]* 7[67][0-9][0-9]" --run 300ms --measure REF=50ms --measure FAST=20ms)
small_example(pic-voltmeter "1\\.796 V.*DS1: -bc----\\. abc----- abcd-fg- a-cdefg-" --run 300ms --expect "V" --look DS1)
small_example(pic-clock "Theseus \\*     \n  00:00:01\\.2" --run 1300ms --look DS1)
small_example(pic-scope "█" --run 200ms --look DS1)
small_example(avr-meter "AVR voltmeter *\n2\\.99[0-9] V" --run 600ms --look DS1)
# The relay matrix: the supply powers the 7805 through it, the voltmeter reads 5 V, the ammeter closes the load,
# and the relays that would short a source or set two against each other are refused.
set(matrix_steps --expect "8x4" --send "WIRE 1H VIN\\r" --expect ">WIRE 1H VIN: " --send "WIRE 1L DGND\\r" --expect ">WIRE 1L DGND: " --send "WIRE 2H VOUT\\r" --expect ">WIRE 2H VOUT: " --send "WIRE 2L DGND\\r" --expect ">WIRE 2L DGND: " --send "WIRE 3H VOUT\\r" --expect ">WIRE 3H VOUT: " --send "WIRE 3L LOAD\\r" --expect ">WIRE 3L LOAD: " --send "WIRE 4H VIN\\r" --expect ">WIRE 4H VIN: " --send "WIRE 4L VOUT\\r" --expect ">WIRE 4L VOUT: " --send "RAIL VOUT DGND\\r" --expect ">RAIL VOUT DGND: " --send "EARTH DGND\\r" --expect ">EARTH DGND: " --send "INST 1 SUPPLY\\r" --expect ">INST 1 SUPPLY: " --send "INST 2 VOLT\\r" --expect ">INST 2 VOLT: " --send "INST 3 AMP\\r" --expect ">INST 3 AMP: " --send "INST 4 SCOPE EARTH\\r" --expect ">INST 4 SCOPE EARTH: " --send "CLOSE 5 2\\r" --expect ">CLOSE 5 2: " --send "CLOSE 1 1\\r" --expect ">CLOSE 1 1: " --send "CLOSE 2 2\\r" --expect ">CLOSE 2 2: " --send "CLOSE 3 1\\r" --expect ">CLOSE 3 1: " --send "CLOSE 3 3\\r" --expect ">CLOSE 3 3: " --send "CLOSE 4 3\\r" --expect ">CLOSE 4 3: " --send "CLOSE 4 4\\r" --expect ">CLOSE 4 4: " --send "CLOSE 2 4\\r" --expect ">CLOSE 2 4: " --send "INST 4 NONE\\r" --expect ">INST 4 NONE: " --send "SHOW\\r" --expect ">SHOW: " --run 20ms --measure I2H=5ms --measure LOAD=5ms)
small_example(relay-matrix "CLOSE 5 2: REFUSED, the point is not set up.*CLOSE 1 1: OK.*CLOSE 3 1: REFUSED, instrument 1 would fight another source.*CLOSE 3 3: OK.*CLOSE 4 3: REFUSED.*CLOSE 4 4: REFUSED, rail VOUT would be shorted.*CLOSE 2 4: OK.*INST 4 NONE: REFUSED, open every relay.*I4 SCOPE EARTH: P2.*I2H: 5\\.00[0-9]* to.*LOAD: 4\\.99" ${matrix_steps})
small_example(pic18-meter "PIC18 voltmeter *\n2\\.99[0-9] V.*PWM: [^\n]* 4\\.68[0-9]*e\\+04 Hz" --run 400ms --look DS1 --measure PWM=5ms)
small_example(pic-i2c "I2C: LCD \\+ OLED *\n00[0-9][0-9]" --run 600ms --look DS1 --look DS2)
# The light runs over 14 steps of 128 x 256 us, so each LED blinks at 2.18 Hz; the PCA makes PWM at 11.0592 MHz / 4 / 256.
small_example(pic84-chaser "L0: [^\n]* 2\\.1[5-9][0-9]* Hz" --run 100ms --measure L0=1500ms)
small_example(rc2-breathing "L0: [^\n]* 1\\.08e\\+04 Hz" --run 300ms --measure L0=20ms)
small_example(sound-effects " 4\\.0[0-9]* Hz" --measure SLFC=2s --measure SPEAKER=10ms)
# The siren goes up and down at 5.7 Hz. Position 5 of SW9 makes it softer, and position 2 of SW20 to SW22 silent.
small_example(sound-lab "SLFC: [^\n]* 5\\.7[0-9]* Hz[^\n]*\nSPEAKER: 1\\.0[0-9]* to 2\\.8[0-9]* V[^\n]*\nSPEAKER: 2\\.0[0-9]* to 2\\.8[0-9]* V[^\n]*\nSPEAKER: (2\\.[0-9]*) to 2\\.[0-9]* V, mean 2\\.[0-9]* V\n" --measure SLFC=700ms --measure SPEAKER=200ms --set-live SW9.position=5 --run 50ms --measure SPEAKER=200ms --set-live SW20.position=2 --set-live SW21.position=2 --set-live SW22.position=2 --run 200ms --measure SPEAKER=50ms)
small_example(ltc1043-switch "OUT: [^\n]* 1000 Hz[^\n]*\nLED: 1\\.8[^\n]*\nOUT: [^\n]* 300 Hz[^\n]*\nLED: 0\\.6" --measure OUT=10ms --measure LED=5ms --set-live SW1.closed=true --run 5ms --measure OUT=10ms --measure LED=5ms)
small_example(dac1600-pwm "read back 256 lamps 2 switches 101000[^\n]*\n[^\n]*SPF: [^\n]*mean 1\\.0" --set-live SW2.closed=true --expect "duty? " --send "256\\r" --expect switches --run 300ms --measure SPF=50ms)
small_example(i2s-sine "L: 2\\.3[0-9]* to 4\\.8[0-9]* V[^\n]* 55[0-9]\\.?[0-9]* Hz[^\n]*\nR: 2\\.3" --measure L=5ms --measure R=5ms)
# The blue bar comes after the display woke up; the picture comes from the card.
small_example(tft-sd "38;2;0;0;255m" --run 600ms --look DS1)
small_example(lcd-counter "DS1: -bc----- abcdef--" --run 5s --look DS1)
small_example(speaker-booster "OUT: -1\\.[45][0-9]* to 1\\.[45][0-9]* V[^\n]* 1000 Hz" --measure OUT=5ms)
# The light stays at one LED for 79 ms, and the button turns it round.
small_example(z80-pio-leds "1\\.[56][0-9]* Hz" --run 100ms --press SW2=20ms --measure LED1=2s)

# Printed circuit boards: a divider that runs from its copper, the files for the factory, and parts of a sheet put
# on a new board without touching each other.
add_test(NAME pcb-divider COMMAND theseus run ${CMAKE_CURRENT_SOURCE_DIR}/pcb/divider.theseus --pcb --measure MID=1ms)
set_tests_properties(pcb-divider PROPERTIES PASS_REGULAR_EXPRESSION "MID: 2\\.5 to 2\\.5 V")
add_test(NAME pcb-gerber COMMAND theseus gerber ${CMAKE_CURRENT_SOURCE_DIR}/pcb/divider.theseus ${CMAKE_BINARY_DIR}/pcbs/divider)
set_tests_properties(pcb-gerber PROPERTIES PASS_REGULAR_EXPRESSION "divider-F_Cu\\.gbr.*divider-Edge_Cuts\\.gbr.*divider\\.drl")
# The router lays every connection of a small board by the rules, and the copper runs the program.
add_test(NAME pcb-route COMMAND sh -c "mkdir -p ${CMAKE_BINARY_DIR}/pcbs && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> route ${CMAKE_SOURCE_DIR}/circuits/examples/pic18-meter/pic18-meter.theseus ${CMAKE_BINARY_DIR}/pcbs/pic18-routed.theseus 2>&1 && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${CMAKE_BINARY_DIR}/pcbs/pic18-routed.theseus --pcb --run 400ms --look DS1")
set_tests_properties(pcb-route PROPERTIES PASS_REGULAR_EXPRESSION "routed 28 connections, 0 left.*PIC18 voltmeter *\n2\\.99[0-9] V" FAIL_REGULAR_EXPRESSION "Clearance|Edge|Wrong connection|warning:|error:")
add_test(NAME pcb-place COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> pcb ${CMAKE_SOURCE_DIR}/circuits/examples/pic18-meter/pic18-meter.theseus ${CMAKE_BINARY_DIR}/pcbs/pic18-meter.theseus && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> gerber ${CMAKE_BINARY_DIR}/pcbs/pic18-meter.theseus ${CMAKE_BINARY_DIR}/pcbs/pic18-meter > pcb-place.out 2>&1; grep -q 'Net VCC: these are not connected' pcb-place.out && ! grep -E '^(Wrong connection|Clearance|Edge):|lies over|footprint' pcb-place.out")

# The same circuits on protoboards that Theseus has wired itself.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/boards)
function(board_example name expected)
  get_filename_component(short ${name} NAME)
  set(made ${CMAKE_BINARY_DIR}/boards/${short}.theseus)
  add_test(NAME wire-${short} COMMAND theseus board ${CMAKE_SOURCE_DIR}/circuits/${name}/${short}.theseus ${made})
  set_tests_properties(wire-${short} PROPERTIES FIXTURES_SETUP ${short})
  add_test(NAME board-${short} COMMAND theseus run ${made} --board ${ARGN})
  set_tests_properties(board-${short} PROPERTIES FIXTURES_REQUIRED ${short} PASS_REGULAR_EXPRESSION "${expected}")
endfunction()
board_example(examples/comparator " 2 Hz" --measure OUT=2s)
board_example(examples/lcd-counter "DS1: -bc----- abcdef--" --run 5s --look DS1)
board_example(examples/z80-ctc-lamps "61\\.0[0-9]* Hz" --run 20ms --measure INT_N=100ms)
board_example(examples/quad-timer " 1\\.3[0-9]* Hz" --run 50ms --press SW1=50ms --measure OUT3=4s)
board_example(examples/keypad "B: [2-5][^\n]*\nC: [2-5]" --run 20ms --press SW7=20ms --measure B=1ms --measure C=1ms)
board_example(examples/pic-voltmeter "DS1: -bc----\\. abc----- abcd-fg- a-cdefg-"
              --run 300ms --look DS1)
board_example(examples/pic-clock "Theseus \\*     \n  00:00:00\\.2"
              --run 300ms --look DS1)
board_example(examples/pic-i2c "I2C: LCD \\+ OLED" --run 600ms --look DS1)
board_example(examples/pic84-chaser "L0: [^\n]* 2\\.1[5-9][0-9]* Hz" --run 100ms --measure L0=1500ms)
board_example(examples/avr-meter "AVR voltmeter *\n2\\.99[0-9] V" --run 600ms --look DS1)
board_example(examples/pic18-meter "PIC18 voltmeter *\n2\\.99[0-9] V" --run 400ms --look DS1)
board_example(examples/rc2-breathing "L0: [^\n]* 1\\.08e\\+04 Hz" --run 300ms --measure L0=20ms)
board_example(examples/sound-effects " 4\\.0[0-9]* Hz" --measure SLFC=2s)
board_example(examples/crystals " 2 Hz" --measure TWO_HERTZ=3s)
board_example(examples/led-chaser " 7\\.[01][0-9]* Hz" --measure CLOCK=2s)
board_example(examples/voltage-regulators "mean 4\\.99[0-9]* V" --run 20ms --measure +5V=1ms)
board_example(examples/z80-pio-leds "1\\.[56][0-9]* Hz"
              --run 100ms --press SW2=20ms --measure LED1=2s)

# A VCD file has the voltages of analog nets as real numbers.
add_test(NAME vcd-volts COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${CMAKE_SOURCE_DIR}/circuits/examples/transistor-astable/transistor-astable.theseus --run 5ms --vcd vcd-test.vcd && grep -m1 'var real 64 . C2' vcd-test.vcd && grep -c '^r' vcd-test.vcd")
set_tests_properties(vcd-volts PROPERTIES PASS_REGULAR_EXPRESSION "var real 64 . C2 .end\n[0-9][0-9][0-9]")

# A build sheet of a board that Theseus has wired: every step is there, and the board matches its sheet.
if(TARGET theseus-symbols)
  # Every drawn pin is in module.json and the other way round, on KiCad's grid; the tool draws all units.
  add_test(NAME symbols COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus-symbols> --check && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus-symbols> --image symbols.png --unit all 74ls00 && test -s symbols.png")
  set_tests_properties(symbols PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen PASS_REGULAR_EXPRESSION "^0 of [0-9]+ symbols have problems")
endif()
if(TARGET theseus-gui)
  add_test(NAME build-sheet COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus-gui> --sheet build-sheet.html ${CMAKE_BINARY_DIR}/boards/pic84-chaser.theseus && grep -c -e 'Cut and lay the flat wires' -e 'pin 1 at' -e 'K e16, A e17' -e 'Plug in the jumper wires' -e 'supply VCC' -e 'The board matches the schematic' -e 'R3, R4, R5, R6, R7, R8, R9, R10' build-sheet.html")
  set_tests_properties(build-sheet PROPERTIES FIXTURES_REQUIRED pic84-chaser ENVIRONMENT QT_QPA_PLATFORM=offscreen
                       PASS_REGULAR_EXPRESSION "(^|\n)7\n")
endif()

add_executable(test_z80 z80.cpp)
target_link_libraries(test_z80 PRIVATE theseus_core)
add_dependencies(test_z80 modules_cpu_z80)
add_test(NAME z80 COMMAND test_z80 ${CMAKE_BINARY_DIR}/modules)

add_executable(test_i8080_states i8080_states.cpp)
add_test(NAME i8080-states COMMAND test_i8080_states)

# Not part of ctest: it runs CP/M programs that test the instructions, which are not in this project. See README.md.
add_executable(test_i8080_exercise i8080_exercise.cpp)

add_executable(test_w65c02s w65c02s.cpp)
target_link_libraries(test_w65c02s PRIVATE theseus_core)
add_dependencies(test_w65c02s modules_cpu_w65c02s)
add_test(NAME w65c02s COMMAND test_w65c02s ${CMAKE_BINARY_DIR}/modules)

# Microcontrollers run a program that sends checksums; the computer works them out too, and they must agree.
add_executable(check_host check/host.c)
find_program(AVR_GCC avr-gcc)
find_program(AVR_OBJCOPY avr-objcopy)
if(AVR_GCC AND AVR_OBJCOPY)
  set(AVR_DIR ${CMAKE_BINARY_DIR}/avr)
  foreach(mcu atmega328p atmega8515)
    set(extra)
    if(mcu STREQUAL atmega328p)
      set(extra -Wl,-u,vfprintf -lprintf_flt -lm)
    endif()
    add_custom_command(OUTPUT ${AVR_DIR}/${mcu}.hex
      COMMAND ${CMAKE_COMMAND} -E make_directory ${AVR_DIR}
      COMMAND ${AVR_GCC} -mmcu=${mcu} -Os -o ${AVR_DIR}/${mcu}.elf ${CMAKE_CURRENT_SOURCE_DIR}/avr/avr.c ${extra}
      COMMAND ${AVR_OBJCOPY} -O ihex ${AVR_DIR}/${mcu}.elf ${AVR_DIR}/${mcu}.hex
      DEPENDS avr/avr.c check/check.h)
    add_custom_target(avr_${mcu} ALL DEPENDS ${AVR_DIR}/${mcu}.hex)
    configure_file(avr/${mcu}.json.in ${AVR_DIR}/${mcu}.json @ONLY)
    add_test(NAME avr-${mcu} COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${AVR_DIR}/${mcu}.json --run 3s --measure OC1A=100ms > ${mcu}.out 2>&1; ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:check_host> | tr -d '\\r' | while read l; do grep -qF \"$l\" ${mcu}.out || { echo \"missing: $l\"; exit 1; }; done && grep -q 'eeprom 3 42' ${mcu}.out && grep -q 'ticks done' ${mcu}.out && grep -q ' 1000 Hz' ${mcu}.out && ! grep -q 'warning:' ${mcu}.out")
  endforeach()
endif()
if(AVR_GCC AND AVR_OBJCOPY)
  # The external memory bus of the 8515, through a 74HC573 to a 62256, with each number of wait states.
  add_custom_command(OUTPUT ${AVR_DIR}/xmem.hex
    COMMAND ${AVR_GCC} -mmcu=atmega8515 -Os -o ${AVR_DIR}/xmem.elf ${CMAKE_CURRENT_SOURCE_DIR}/avr/xmem.c
    COMMAND ${AVR_OBJCOPY} -O ihex ${AVR_DIR}/xmem.elf ${AVR_DIR}/xmem.hex
    DEPENDS avr/xmem.c avr_atmega8515)
  add_custom_target(avr_xmem ALL DEPENDS ${AVR_DIR}/xmem.hex)
  configure_file(avr/xmem.json.in ${AVR_DIR}/xmem.json @ONLY)
  add_test(NAME avr-xmem COMMAND theseus run ${AVR_DIR}/xmem.json --run 2s)
  set_tests_properties(avr-xmem PROPERTIES
    PASS_REGULAR_EXPRESSION "waits 0 bad 0[^\n]*\nwaits 1 bad 0[^\n]*\nwaits 2 bad 0[^\n]*\nwaits 3 bad 0[^\n]*\nxmem done"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
endif()
if(AVR_GCC AND AVR_OBJCOPY)
  # USART, SPI, INT0, pin change, sleep, the watchdog and the comparator of the 328P.
  add_custom_command(OUTPUT ${AVR_DIR}/periph.hex
    COMMAND ${AVR_GCC} -mmcu=atmega328p -Os -o ${AVR_DIR}/periph.elf ${CMAKE_CURRENT_SOURCE_DIR}/avr/periph.c
    COMMAND ${AVR_OBJCOPY} -O ihex ${AVR_DIR}/periph.elf ${AVR_DIR}/periph.hex
    DEPENDS avr/periph.c avr_atmega328p)
  add_custom_target(avr_periph ALL DEPENDS ${AVR_DIR}/periph.hex)
  configure_file(avr/periph.json.in ${AVR_DIR}/periph.json @ONLY)
  add_test(NAME avr-periph COMMAND theseus run ${AVR_DIR}/periph.json --expect ready --send abc --run 800ms)
  set_tests_properties(avr-periph PROPERTIES
    PASS_REGULAR_EXPRESSION "ABC[^\n]*\nspi 4[^\n]*\nint0 10 pcint 20[^\n]*\nwoke 100[^\n]*\n watchdog woke[^\n]*\ncomparator 1 1[^\n]*\nwatchdog reset 1"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
endif()

# Results and flags of each group of instructions on a W65C02S computer, with a 6850 ACIA. Needs ca65 and ld65.
find_program(CA65 ca65)
find_program(LD65 ld65)
if(CA65 AND LD65)
  set(W65C02S_DIR ${CMAKE_BINARY_DIR}/w65c02s)
  add_custom_command(OUTPUT ${W65C02S_DIR}/check.bin
    COMMAND ${CMAKE_COMMAND} -E make_directory ${W65C02S_DIR}
    COMMAND ${CA65} --cpu 65C02 -o ${W65C02S_DIR}/check.o ${CMAKE_CURRENT_SOURCE_DIR}/w65c02s/check.s
    COMMAND ${LD65} -C ${CMAKE_CURRENT_SOURCE_DIR}/w65c02s/check.cfg -o ${W65C02S_DIR}/check.bin ${W65C02S_DIR}/check.o
    DEPENDS w65c02s/check.s w65c02s/check.cfg)
  add_custom_target(w65c02s_check ALL DEPENDS ${W65C02S_DIR}/check.bin)
  configure_file(w65c02s/check.json.in ${W65C02S_DIR}/check.json @ONLY)
  add_test(NAME w65c02s-check COMMAND theseus run ${W65C02S_DIR}/check.json --run 40ms)
  set_tests_properties(w65c02s-check PROPERTIES PASS_REGULAR_EXPRESSION "checks 38 failed 00[\r\n]+done"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
endif()

# The 8080A with an 8224 and an 8228, and the 8085A with a 74LS373, each with an 8251A: interrupts, HLT, SID and
# SOD, and the bus at every speed of the parts. Needs pasmo.
find_program(PASMO pasmo)
if(PASMO)
  set(I8080_DIR ${CMAKE_BINARY_DIR}/i8080)
  foreach(cpu 80 85)
    if(cpu STREQUAL 85)
      set(model 1)
    else()
      set(model 0)
    endif()
    add_custom_command(OUTPUT ${I8080_DIR}/check${cpu}.bin
      COMMAND ${CMAKE_COMMAND} -E make_directory ${I8080_DIR}
      COMMAND ${PASMO} --equ I8085=${model} ${CMAKE_CURRENT_SOURCE_DIR}/i8080/check.asm ${I8080_DIR}/check${cpu}.bin
      DEPENDS i8080/check.asm)
    list(APPEND i8080_programs ${I8080_DIR}/check${cpu}.bin)
    configure_file(i8080/check${cpu}.json.in ${I8080_DIR}/check${cpu}.json @ONLY)
    foreach(corner min typ)
      add_test(NAME i80${cpu}-check-${corner} COMMAND theseus run ${I8080_DIR}/check${cpu}.json --corner ${corner}
        --run 80ms --send "abc\\r" --run 10ms)
    endforeach()
  endforeach()
  add_custom_target(i8080_check ALL DEPENDS ${i8080_programs})
  set_tests_properties(i8080-check-min i8080-check-typ PROPERTIES
    PASS_REGULAR_EXPRESSION "8080A ready\r\nABCD\r\nABC\r\n" FAIL_REGULAR_EXPRESSION "warning:;error:")
  set_tests_properties(i8085-check-min i8085-check-typ PROPERTIES
    PASS_REGULAR_EXPRESSION "8085A ready\r\nABCD1\r\nABC\r\n" FAIL_REGULAR_EXPRESSION "warning:;error:")
endif()

# The MC68000 on the 68000 computer of the examples, with this program in its EPROMs: results and condition
# codes, exceptions, STOP and a vectored interrupt, at every speed of the parts. Needs the GNU assembler for m68k.
find_program(M68K_AS NAMES m68k-elf-as m68k-linux-gnu-as)
find_program(M68K_LD NAMES m68k-elf-ld m68k-linux-gnu-ld)
find_program(M68K_OBJCOPY NAMES m68k-elf-objcopy m68k-linux-gnu-objcopy)
if(M68K_AS AND M68K_LD AND M68K_OBJCOPY)
  set(M68K_DIR ${CMAKE_BINARY_DIR}/m68k)
  add_custom_command(OUTPUT ${M68K_DIR}/check.hex
    COMMAND ${CMAKE_COMMAND} -E make_directory ${M68K_DIR}
    COMMAND ${M68K_AS} -m68000 -o ${M68K_DIR}/check.o ${CMAKE_CURRENT_SOURCE_DIR}/m68k/check.s
    COMMAND ${M68K_LD} -e 0 -Ttext=0 -Tbss=0x200000 -o ${M68K_DIR}/check.elf ${M68K_DIR}/check.o
    COMMAND ${M68K_OBJCOPY} -O ihex ${M68K_DIR}/check.elf ${M68K_DIR}/check.hex
    DEPENDS m68k/check.s)
  add_custom_target(m68k_check ALL DEPENDS ${M68K_DIR}/check.hex)
  foreach(corner min typ max)
    add_test(NAME m68k-check-${corner} COMMAND theseus run
      ${CMAKE_SOURCE_DIR}/circuits/examples/68000-computer/68000-computer.theseus --corner ${corner}
      --set U2.image=${M68K_DIR}/check.hex --set U3.image=${M68K_DIR}/check.hex --expect done --timeout 100ms)
    set_tests_properties(m68k-check-${corner} PROPERTIES
      PASS_REGULAR_EXPRESSION "68000 check\r\nchecks 2C failed 00\r\ndone" FAIL_REGULAR_EXPRESSION "warning:;error:")
  endforeach()
endif()

# The MSP430 chips run programs of TI's msp430-gcc, with the support files in its include folder.
find_program(MSP430_GCC msp430-elf-gcc HINTS $ENV{HOME}/ti/msp430-gcc/bin)
find_program(MSP430_OBJCOPY msp430-elf-objcopy HINTS $ENV{HOME}/ti/msp430-gcc/bin)
if(MSP430_GCC AND MSP430_OBJCOPY)
  get_filename_component(MSP430_ROOT ${MSP430_GCC} DIRECTORY)
  get_filename_component(MSP430_ROOT ${MSP430_ROOT} DIRECTORY)
  set(MSP430_DIR ${CMAKE_BINARY_DIR}/msp430)
  foreach(pair check:msp430g2452 g2231:msp430g2231 f1122:msp430f1122 f1222:msp430f1222 f2132:msp430f2132
               f2132s:msp430f2132 f1612:msp430f1612 f1612a:msp430f1612)
    string(REPLACE ":" ";" pair ${pair})
    list(GET pair 0 source)
    list(GET pair 1 mcu)
    string(REPLACE "msp430" "" chip ${mcu})
    add_custom_command(OUTPUT ${MSP430_DIR}/${source}.hex
      COMMAND ${CMAKE_COMMAND} -E make_directory ${MSP430_DIR}
      COMMAND ${MSP430_GCC} -mmcu=${mcu} -I${MSP430_ROOT}/include -L${MSP430_ROOT}/include -Os -fno-tree-ter
              -ffunction-sections -Wl,--gc-sections -o ${MSP430_DIR}/${source}.elf ${CMAKE_CURRENT_SOURCE_DIR}/msp430/${source}.c
      COMMAND ${MSP430_OBJCOPY} -O ihex ${MSP430_DIR}/${source}.elf ${MSP430_DIR}/${source}.hex
      DEPENDS msp430/${source}.c check/check.h)
    add_custom_target(msp430_${source} ALL DEPENDS ${MSP430_DIR}/${source}.hex)
    configure_file(msp430/${chip}.json.in ${MSP430_DIR}/${chip}.json @ONLY)
  endforeach()
  add_test(NAME msp430g2452 COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${MSP430_DIR}/g2452.json --run 2s --measure PWM=10ms > msp430.out 2>&1; ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:check_host> small | tr -d '\\r' | while read l; do grep -qF \"$l\" msp430.out || { echo \"missing: $l\"; exit 1; }; done && grep -q 'flash 255 42' msp430.out && grep -q 'ticks 4 done' msp430.out && grep -qE ' (999|1000)(\\.[0-9])? Hz' msp430.out && ! grep -q 'warning:' msp430.out")
  add_test(NAME msp430g2231 COMMAND theseus run ${MSP430_DIR}/g2231.json --run 200ms)
  set_tests_properties(msp430g2231 PROPERTIES
    PASS_REGULAR_EXPRESSION "i2c 7 42 43 0[^\n]*\nadc 767 767 767 767[^\n]*\ndone"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
  add_test(NAME msp430f1122 COMMAND theseus run ${MSP430_DIR}/f1122.json --run 500ms --measure PWM=10ms)
  set_tests_properties(msp430f1122 PROPERTIES
    PASS_REGULAR_EXPRESSION "dco 25[567][^\n]*\nedges 10[^\n]*\ndone[^\n]*\nPWM: [^\n]* 102[0-9] Hz"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
  configure_file(msp430/f2132spi.json.in ${MSP430_DIR}/f2132spi.json @ONLY)
  configure_file(msp430/f1612a.json.in ${MSP430_DIR}/f1612a.json @ONLY)
  add_test(NAME msp430f2132 COMMAND theseus run ${MSP430_DIR}/f2132.json --expect ready --send abcxyz --run 20ms
           --measure PWM=10ms)
  set_tests_properties(msp430f2132 PROPERTIES
    PASS_REGULAR_EXPRESSION "hello[^\n]*\nadc 341[^\n]*\ncomparator 1 0[^\n]*\ni2c 42 43 44[^\n]*\nslave 6 7[^\n]*\nnack 1[^\n]*\nready[^A-Z]*ABCXYZ[^\n]*PWM: [^\n]* 99[89][^\n]* Hz"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
  add_test(NAME msp430f2132spi COMMAND theseus run ${MSP430_DIR}/f2132spi.json --expect ready --run 1ms)
  set_tests_properties(msp430f2132spi PROPERTIES
    PASS_REGULAR_EXPRESSION "spi 165 18 35[^\n]*\nready"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
  add_test(NAME msp430f1612 COMMAND theseus run ${MSP430_DIR}/f1612.json --expect ready --send abcxyz --run 30ms
           --measure PWM=10ms)
  set_tests_properties(msp430f1612 PROPERTIES
    PASS_REGULAR_EXPRESSION "hello[^\n]*\nu0 85[^\n]*\nmpy -3000 -1 1 -700 -1[^\n]*\nmirror 1[^\n]*\np6 1 0[^\n]*\ntb (6[4-9]|7[0-9])[^\n]*\nready[^A-Z]*ABCXYZ[^\n]*PWM: [^\n]*mean 0\.8[0-9]* V, 1000 Hz"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
  add_test(NAME msp430f1612a COMMAND theseus run ${MSP430_DIR}/f1612a.json --expect ready --run 10ms
           --measure DAC0=10ms --measure DAC1=1ms)
  set_tests_properties(msp430f1612a PROPERTIES
    PASS_REGULAR_EXPRESSION "adc 204[78] 204[78] 2999 1760 2703 iv 14[^\n]*\nblock 204 0[^\n]*\nsamples 204[78] 204[78][^\n]*\nready[^\n]*\nDAC0: 0\.0[0-9]* to 2\.49[0-9]* V, mean 1\.25 V, 1000 Hz\nDAC1: 1\.831 to 1\.831 V"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
  add_test(NAME msp430f1222 COMMAND theseus run ${MSP430_DIR}/f1222.json --expect ready --send abcxyz --run 100ms)
  set_tests_properties(msp430f1222 PROPERTIES
    PASS_REGULAR_EXPRESSION "hello[^\n]*\nadc 675 511 733[^\n]*\ntimer 4[^\n]*\nready[^A-Z]*ABCXYZ"
    FAIL_REGULAR_EXPRESSION "warning:;error:")
endif()

# The PIC18F4550 runs a program of XC8, with the device pack of MPLAB X.
find_program(XC8 xc8-cc HINTS /opt/microchip/xc8/v3.10/bin)
file(GLOB PIC18_DFP /opt/microchip/mplabx/*/packs/Microchip/PIC18Fxxxx_DFP/*/xc8)
if(XC8 AND PIC18_DFP)
  list(GET PIC18_DFP -1 PIC18_DFP)
  set(PIC18_DIR ${CMAKE_BINARY_DIR}/pic18)
  add_custom_command(OUTPUT ${PIC18_DIR}/pic18.hex
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PIC18_DIR}
    COMMAND ${XC8} -mcpu=18f4550 -mdfp=${PIC18_DFP} -O2 -mstack=reentrant -o ${PIC18_DIR}/pic18.hex ${CMAKE_CURRENT_SOURCE_DIR}/pic18/pic18.c > /dev/null
    WORKING_DIRECTORY ${PIC18_DIR}
    DEPENDS pic18/pic18.c check/check.h)
  add_custom_target(pic18_check ALL DEPENDS ${PIC18_DIR}/pic18.hex)
  configure_file(pic18/pic18f4550.json.in ${PIC18_DIR}/pic18f4550.json @ONLY)
  add_test(NAME pic18f4550 COMMAND sh -c "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${PIC18_DIR}/pic18f4550.json --run 2500ms --measure PWM=10ms > pic18.out 2>&1; ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:check_host> | tr -d '\\r' | while read l; do grep -qF \"$l\" pic18.out || { echo \"missing: $l\"; exit 1; }; done && grep -q 'eeprom 3 42' pic18.out && grep -q 'float 0.8333' pic18.out && grep -q 'ticks [0-9]* 4' pic18.out && grep -q ' 5000 Hz' pic18.out && ! grep -q 'warning:' pic18.out")
endif()

get_property(every_test DIRECTORY PROPERTY TESTS)
list(REMOVE_ITEM every_test programs)
set_tests_properties(${every_test} PROPERTIES FIXTURES_REQUIRED programs)
