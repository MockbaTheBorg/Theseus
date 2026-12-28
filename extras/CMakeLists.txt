# Tests of the demonstration computers: the Searle Z80 boards, CP/M and BASIC-52. Added with -DTHESEUS_EXTRAS=ON.
# Their ROMs and CP/M files are not part of Theseus: README.md tells where they come from.
set(circuits ${CMAKE_CURRENT_SOURCE_DIR}/circuits)
set(local ${CMAKE_CURRENT_SOURCE_DIR}/local)

# The drawn Searle boards against their netlists. Needs no ROM.
add_executable(test_searle tests/searle.cpp)
target_link_libraries(test_searle PRIVATE theseus_design)
add_test(NAME searle COMMAND test_searle ${CMAKE_BINARY_DIR}/modules ${circuits})

set(searle ${circuits}/searle-z80/circuit.json)
if(EXISTS ${local}/searle/ROM.HEX)
  set(basic --run 1ms --press RESET=1ms --expect "Memory top?" --send "\\r" --expect "56958 Bytes free"
            --expect "Ok" --send "PRINT 6*7\\r" --expect " 42")
  foreach(corner min typ max)
    add_test(NAME searle-basic-${corner} COMMAND theseus run ${searle} --corner ${corner} ${basic})
  endforeach()
  add_test(NAME searle-basic-direct COMMAND theseus run ${searle} --set U2.bus=direct ${basic})
  # At the wrong baud rate nothing readable may arrive.
  add_test(NAME searle-wrong-baud COMMAND theseus run ${searle} --set TERM.baud=9600 --timeout 50ms
           --press RESET=1ms --expect "Grant")
  set_tests_properties(searle-wrong-baud PROPERTIES WILL_FAIL TRUE)
else()
  message(STATUS "Searle ROM not found in extras/local/searle: board tests skipped")
endif()

# BASIC-52 on an 80C32 finds out the speed of the terminal, calculates, and stores and runs a program.
if(EXISTS ${local}/basic52/BASIC52.HEX)
  foreach(corner min typ max)
    add_test(NAME basic-52-${corner} COMMAND theseus run ${circuits}/basic-52/basic-52.theseus
             --corner ${corner} --timeout 8s --run 1500ms --send " " --expect "READY" --expect ">"
             --send "PRINT SQR(2),SIN(1)\\r" --expect "1.4142136  .8414709" --expect ">"
             --send "10 FOR I=1 TO 5\\r20 PRINT I**3\\r30 NEXT I\\rRUN\\r" --expect "125" --expect ">")
  endforeach()
else()
  message(STATUS "BASIC-52 not found in extras/local/basic52: its tests skipped")
endif()

# The CP/M computer formats its disk, installs CP/M on it and boots it, all through the terminal.
set(hex ${local}/cpm/z80sbcFiles/hexFiles)
if(EXISTS ${hex}/ROM.HEX)
  set(loaded --expect "Load complete" --expect ">")
  set(install --timeout 5s --run 1ms --press COLD=1ms --expect "activate console" --send " " --expect ">"
      --send-file ${hex}/FORM64.HEX ${loaded} --send "G5000\\r" --expect "Formatting complete" --expect ">"
      --send-file ${hex}/CPM22.HEX ${loaded} --send-file ${hex}/CBIOS64.HEX ${loaded}
      --send-file ${hex}/PUTSYS.HEX ${loaded} --send "G5000\\r" --expect "transfer complete" --expect ">"
      --send XY --expect "A>" --send "SAVE 4 TEST.COM\\r" --expect "A>" --send "DIR\\r" --expect "A: TEST" --expect "A>")
  foreach(corner min typ max)
    add_test(NAME searle-cpm-${corner} COMMAND theseus run ${circuits}/searle-cpm/circuit.json
             --corner ${corner} ${install})
  endforeach()
  foreach(port 1 2)
    add_test(NAME searle-cpm-sio0-port${port} COMMAND theseus run
             ${circuits}/searle-cpm-sio0/circuit.json --terminal TERM${port} ${install})
  endforeach()
  # The computer with an SD card boots CP/M from a card image that mkimage.py makes from Searle's files;
  # then it writes on the card, from the schematic and from the protoboard.
  set(sd ${circuits}/searle-cpm-sd)
  set(cpm_pkg ${local}/cpm/z80sbcFiles/transientAppsPackage/CPM211FilesPkg.txt)
  # Its ROM and BIOS are made from their sources by one test before the two that run them, so that they never
  # make the same program at once.
  add_test(NAME extras-programs COMMAND theseus build ${sd}/searle-cpm-sd.theseus)
  set_tests_properties(extras-programs PROPERTIES FIXTURES_SETUP extras-programs FAIL_REGULAR_EXPRESSION "error")
  foreach(view sheet board)
    set(card ${CMAKE_CURRENT_BINARY_DIR}/searle-cpm-sd-${view}.img)
    set(on_board "")
    if(view STREQUAL board)
      set(on_board --board)
    endif()
    add_test(NAME searle-cpm-sd-${view} COMMAND sh -c "python3 ${sd}/mkimage.py ${hex}/CPM22.HEX ${card} --package ${cpm_pkg} --com DOWNLOAD.COM=${hex}/DOWNLOAD2.HEX && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${sd}/searle-cpm-sd.theseus ${on_board} --set DS1.image=${card} --terminal TERM1 --timeout 10s --run 1ms --press SW1=1ms --expect 'activate console' --send ' ' --expect 'A>' --send 'SAVE 40 TEST.COM\\r' --expect 'A>' --send 'PIP B:=A:PIP.COM\\r' --expect 'A>' --send 'DIR B:\\r' --expect 'B: PIP' --expect 'A>' --send 'DIR\\r' --expect 'TEST     COM' --expect 'A>'")
    set_tests_properties(searle-cpm-sd-${view} PROPERTIES PASS_REGULAR_EXPRESSION "TEST     COM" FAIL_REGULAR_EXPRESSION "error"
                         FIXTURES_REQUIRED extras-programs)
  endforeach()
  # The 8080A and 8085A computers boot CP/M from a CompactFlash card image and write on it.
  set(intel ${circuits}/intel-cpm)
  foreach(cpu 8080 8085)
    set(card ${CMAKE_CURRENT_BINARY_DIR}/cpm-${cpu}.img)
    add_test(NAME cpm-${cpu}-programs COMMAND theseus build ${intel}/cpm-${cpu}.theseus)
    set_tests_properties(cpm-${cpu}-programs PROPERTIES FIXTURES_SETUP cpm-${cpu} FAIL_REGULAR_EXPRESSION "error"
                         RESOURCE_LOCK intel-cpm)
    add_test(NAME cpm-${cpu} COMMAND sh -c "python3 ${sd}/mkimage.py ${hex}/CPM22.HEX ${card} --package ${cpm_pkg} && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${intel}/cpm-${cpu}.theseus --set CF1.image=${card} --timeout 10s --expect 'on an ${cpu}A' --expect 'A>' --send 'SAVE 40 TEST.COM\\r' --expect 'A>' --send 'PIP B:=A:PIP.COM\\r' --expect 'A>' --send 'DIR B:\\r' --expect 'B: PIP' --expect 'A>' --send 'DIR\\r' --expect 'TEST     COM' --expect 'A>'")
    set_tests_properties(cpm-${cpu} PROPERTIES PASS_REGULAR_EXPRESSION "TEST     COM" FAIL_REGULAR_EXPRESSION "error;warning:"
                         FIXTURES_REQUIRED cpm-${cpu})
  endforeach()
else()
  message(STATUS "Searle CP/M files not found in extras/local/cpm/z80sbcFiles: CP/M tests skipped")
endif()

# MiniMax8085: MON85 starts, Tiny BASIC runs a program and IMSAI 8K BASIC calculates, with the ROM and the GAL16V8
# fuses of the project. The RAM has no battery here, so 8K BASIC needs NEW first.
set(minimax ${local}/minimax8085)
if(EXISTS ${minimax}/software/mon85-tinybasic-8kbasic.bin)
  set(minimax_files --set U3.image=${minimax}/software/mon85-tinybasic-8kbasic.bin
                    --set U5.image=${minimax}/SPLD/Mini8085-3.072MHz.jed)
  foreach(corner min typ max)
    add_test(NAME minimax8085-${corner} COMMAND theseus run ${circuits}/minimax8085/minimax8085.theseus
             --corner ${corner} ${minimax_files} --timeout 5s --expect "C> " --send "G 1000\\r" --expect "OK"
             --send "10 FOR I=1 TO 5\\r20 PRINT I*I\\r30 NEXT I\\rRUN\\r" --expect "25")
    set_tests_properties(minimax8085-${corner} PROPERTIES PASS_REGULAR_EXPRESSION " 16\r\n +25"
                         FAIL_REGULAR_EXPRESSION "error:")
  endforeach()
  add_test(NAME minimax8085-8k-basic COMMAND theseus run ${circuits}/minimax8085/minimax8085.theseus ${minimax_files}
           --timeout 10s --expect "C> " --send "G 1800\\r" --expect "READY" --send "NEW\\r" --expect ":"
           --send "PRINT 6*7\\r" --expect " 42 ")
  set_tests_properties(minimax8085-8k-basic PROPERTIES PASS_REGULAR_EXPRESSION "\r\n 42 \r\n" FAIL_REGULAR_EXPRESSION "error:")
  # The 8251A's clock from the other output of the GAL: 9600 baud.
  add_test(NAME minimax8085-9600 COMMAND theseus run ${circuits}/minimax8085/minimax8085.theseus ${minimax_files}
           --set JP3.shunts=2-3 --set TERM1.baud=9600 --timeout 5s --expect "C> ")
  set_tests_properties(minimax8085-9600 PROPERTIES PASS_REGULAR_EXPRESSION "MON85 Version 1.2")
else()
  message(STATUS "MiniMax8085 files not found in extras/local/minimax8085: its tests skipped")
endif()

# Simple8085: the Explorer/85 monitor greets after a key, and Microsoft BASIC calculates, with the ROM of the
# project. Its serial port is bit-banged, so each answer waits until the program listens again.
set(simple85 ${local}/simple8085/hardware/rom-image.bin)
if(EXISTS ${simple85})
  foreach(corner min typ max)
    add_test(NAME simple8085-${corner} COMMAND theseus run ${circuits}/simple8085/simple8085.theseus
             --corner ${corner} --set U3.image=${simple85} --timeout 5s --run 700ms --send " " --expect "."
             --run 100ms --send "B\\r" --expect "size? " --run 100ms --send "\\r" --expect "width? " --run 100ms
             --send "\\r" --expect "Ok" --run 100ms --send "PRINT 6*7\\r" --expect " 42 ")
    set_tests_properties(simple8085-${corner} PROPERTIES PASS_REGULAR_EXPRESSION "EXPLORER-85.*\r\n 42 \r\n"
                         FAIL_REGULAR_EXPRESSION "error:")
  endforeach()
else()
  message(STATUS "Simple8085 files not found in extras/local/simple8085: its tests skipped")
endif()

# PMI-80: the monitor greets on the display and answers a key with its prompt; a program typed on the keyboard
# stores 42 at 1C10, which the monitor then shows. Needs the replica's monitor.
set(pmi80 ${local}/pmi-80/Firmware/MONITOR.rom)
if(EXISTS ${pmi80})
  set(pmi80_circuit ${circuits}/pmi-80/pmi-80.theseus --set IO4.image=${pmi80})
  foreach(corner min typ max)
    add_test(NAME pmi-80-${corner} COMMAND theseus run ${pmi80_circuit} --corner ${corner} --run 1500ms
             --look DIS2 --press KEQ=60ms --run 300ms --look DIS1)
    # "PMI-80" across the digits, then "?" in the first.
    set_tests_properties(pmi-80-${corner} PROPERTIES
      PASS_REGULAR_EXPRESSION "DIS2: -bc----- -------- ------g-.*DIS1: ab--e-g- -------- --------")
  endforeach()
  set(pmi80_keys)
  foreach(key EQ M 1 C 0 0 EQ 3 E EQ 4 2 EQ 3 2 EQ 1 0 EQ 1 C EQ 7 6 EQ RE EQ EX 1 C 0 0 EQ RE EQ M 1 C 1 0 EQ)
    if(key STREQUAL "RE")
      list(APPEND pmi80_keys --press KRE=60ms --run 1500ms)
    else()
      list(APPEND pmi80_keys --press K${key}=60ms --run 200ms)
    endif()
  endforeach()
  add_test(NAME pmi-80-program COMMAND theseus run ${pmi80_circuit} --run 1500ms ${pmi80_keys} --look DIS3)
  set_tests_properties(pmi-80-program PROPERTIES PASS_REGULAR_EXPRESSION "DIS3: -------- -bc--fg- ab-de-g-")
else()
  message(STATUS "PMI-80 files not found in extras/local/pmi-80: its tests skipped")
endif()

set(rk86 ${local}/radio-86rk/Software)
if(EXISTS ${rk86}/radio-86rk-monitor-video-attr.bin AND EXISTS ${rk86}/radio-86rk-font.bin)
  set(rk86_circuit ${circuits}/radio-86rk/radio-86rk.theseus --set U10.image=${rk86}/radio-86rk-monitor-video-attr.bin
                   --set U11.image=${rk86}/radio-86rk-font.bin)
  # The monitor greets with its name on the screen. At the max corner the 74198 loads its dots a dot late, as the
  # delays of the 7492 and the 7408 add up to more than half a dot: the letters lose a column.
  foreach(corner min typ)
    add_test(NAME radio-86rk-${corner} COMMAND theseus run ${rk86_circuit} --corner ${corner} --run 1s --look M1)
    set_tests_properties(radio-86rk-${corner} PROPERTIES
      PASS_REGULAR_EXPRESSION "█▄▄▄█  █ █  █▄▀ █[^\n]*▀▀▀▀▀ ▄▀▀▀▄ █▀▀▀")
  endforeach()
  # DF800,F80F on the keys of the matrix, then Return: the dump begins with F800 C3 36 F8.
  set(rk86_keys)
  foreach(key SW37 SW39 SW25 SW17 SW17 SW29 SW39 SW25 SW17 SW39 SW11)
    list(APPEND rk86_keys --press ${key}=50ms --run 150ms)
  endforeach()
  add_test(NAME radio-86rk-keys COMMAND theseus run ${rk86_circuit} --run 1s ${rk86_keys} --run 300ms --look M1)
  set_tests_properties(radio-86rk-keys PROPERTIES PASS_REGULAR_EXPRESSION
    "▀▀▀▀  ▄▀▀▀▄ █▄▀ █ █▄▀ █       █       ▀▀           ▀▀▄ █▀▀▀▄")
else()
  message(STATUS "Radio-86RK files not found in extras/local/radio-86rk: its tests skipped")
endif()

# The Sinclair ZX81: the ROM shows the cursor K, calculates PRINT 1+1 typed on the keys, and loads a program from
# a tape that extras/tools/zx81_p.py makes, which it then runs.
set(zx81_rom ${local}/zx81/zx81b.rom)
if(EXISTS ${zx81_rom})
  set(zx81_circuit ${circuits}/zx81/zx81.theseus --set IC2.image=${zx81_rom})
  foreach(corner min typ max)
    add_test(NAME zx81-${corner} COMMAND theseus run ${zx81_circuit} --corner ${corner} --run 1500ms --look M1)
    set_tests_properties(zx81-${corner} PROPERTIES PASS_REGULAR_EXPRESSION "█ ▄   ▄  █[^\n]*\n[^\n]* █▄▄▀   █")
  endforeach()
  # Shift is held while another key is pressed.
  set(shift --set-live K1.closed=1)
  set(unshift --set-live K1.closed=0)
  macro(zx81_key key)
    list(APPEND zx81_keys --press ${key}=100ms --run 100ms)
  endmacro()
  set(zx81_keys)
  foreach(key K26 K16)
    zx81_key(${key})
  endforeach()
  list(APPEND zx81_keys ${shift})
  zx81_key(K33)
  list(APPEND zx81_keys ${unshift})
  foreach(key K16 K31)
    zx81_key(${key})
  endforeach()
  add_test(NAME zx81-keys COMMAND theseus run ${zx81_circuit} --run 1500ms ${zx81_keys} --run 1s --look M1)
  set_tests_properties(zx81-keys PROPERTIES PASS_REGULAR_EXPRESSION
    "█▄████ ███[^\n]*\n[^\n]*▀▄▄▄▄██.* ██▀▄ ██████▀▄██ ██▀▄ █")
  # LOAD "" on the keys, the tape, then RUN.
  set(zx81_keys)
  zx81_key(K34)
  list(APPEND zx81_keys ${shift})
  zx81_key(K26)
  zx81_key(K26)
  list(APPEND zx81_keys ${unshift})
  zx81_key(K31)
  string(REPLACE ";" " " zx81_keys "${zx81_keys}")
  set(zx81_tape ${CMAKE_CURRENT_BINARY_DIR}/zx81-hello.p)
  add_test(NAME zx81-tape COMMAND sh -c "printf '10 PRINT \"HELLO\"\\n20 PRINT 6*7\\n' > ${zx81_tape}.txt && python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/zx81_p.py ${zx81_tape}.txt ${zx81_tape} && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${circuits}/zx81/zx81.theseus --set IC2.image=${zx81_rom} --run 1500ms ${zx81_keys} --insert CAS1=${zx81_tape} --run 7s --press K14=100ms --run 100ms --press K31=100ms --run 1s --look M1")
  set_tests_properties(zx81-tape PROPERTIES PASS_REGULAR_EXPRESSION
    "█ ▀▀▀▀ ██ ▀▀▀▀███ ███████ ███████ ████ ██[^\n]*\n.*█ ██▀▄ ██████▀▄██▄████ ██ ██▀▄ █")
else()
  message(STATUS "ZX81 ROM not found in extras/local/zx81: its tests skipped")
endif()

# The Microdigital TK85: the same as the ZX81. It first tests its 48K of RAM, which takes some 6 seconds.
set(tk85_rom ${local}/tk85)
if(EXISTS ${tk85_rom}/2764.ic2 AND EXISTS ${tk85_rom}/2716.ic3)
  set(tk85_circuit ${circuits}/tk85/tk85.theseus --set IC2.image=${tk85_rom}/2764.ic2
      --set IC3.image=${tk85_rom}/2716.ic3)
  foreach(corner min typ max)
    add_test(NAME tk85-${corner} COMMAND theseus run ${tk85_circuit} --corner ${corner} --run 7s --look M1)
    set_tests_properties(tk85-${corner} PROPERTIES PASS_REGULAR_EXPRESSION "█ █  ▄▀  █[^\n]*\n[^\n]*█ █▀▀▄   █")
  endforeach()
  # PRINT 1+1 and NEWLINE, with SHIFT held for the plus.
  set(tk85_print --press K26=100ms --run 100ms --press K16=100ms --run 100ms --set-live K1.closed=1
      --press K33=100ms --run 100ms --set-live K1.closed=0 --press K16=100ms --run 100ms --press K31=100ms)
  add_test(NAME tk85-keys COMMAND theseus run ${tk85_circuit} --run 6500ms ${tk85_print} --run 1500ms --look M1)
  set_tests_properties(tk85-keys PROPERTIES PASS_REGULAR_EXPRESSION
    "█▀▄▄▄▄▀█[^\n]*\n[^\n]*██▀▀▀▀▄█.*▀▄▄▄ ▀███████▀██▀▄▄▄ ▀")
  # LOAD "" on the keys, the tape of the ZX81 test, then RUN, which takes some seconds with 48K.
  set(tk85_load --press K34=100ms --run 100ms --set-live K1.closed=1 --press K26=100ms --run 100ms --press K26=100ms
      --run 100ms --set-live K1.closed=0 --press K31=100ms --run 100ms)
  string(REPLACE ";" " " tk85_load "${tk85_load}")
  set(tk85_tape ${CMAKE_CURRENT_BINARY_DIR}/tk85-hello.p)
  add_test(NAME tk85-tape COMMAND sh -c "printf '10 PRINT \"HELLO\"\\n20 PRINT 6*7\\n' > ${tk85_tape}.txt && python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/zx81_p.py ${tk85_tape}.txt ${tk85_tape} && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> run ${circuits}/tk85/tk85.theseus --set IC2.image=${tk85_rom}/2764.ic2 --set IC3.image=${tk85_rom}/2716.ic3 --run 6500ms ${tk85_load} --insert CAS1=${tk85_tape} --run 7s --press K14=100ms --run 300ms --press K31=200ms --run 6s --look M1")
  set_tests_properties(tk85-tape PROPERTIES TIMEOUT 1800 PASS_REGULAR_EXPRESSION
    "████ ██ ▄▄▄▄▄██ ███████ ███████▀▄▄▄▄▀[^\n]*\n.*▀ ████▀▄▄▄▄▀.*▀▄▄▄ ▀███████▀██▀▄▄▄▄▀██▀▄▄▄ ▀")
else()
  message(STATUS "TK85 ROM not found in extras/local/tk85: its tests skipped")
endif()

# The Atari 2600 with Demon Attack: the game shows its logo by itself, with minimum, typical and maximum delays;
# RESET starts a game, with the score at the top.
set(a2600_cartridge ${local}/atari2600/demonatk.bin)
if(EXISTS ${a2600_cartridge})
  set(a2600_circuit ${circuits}/atari-2600/atari-2600.theseus --set U4.image=${a2600_cartridge})
  foreach(corner min typ max)
    add_test(NAME atari-2600-${corner} COMMAND theseus run ${a2600_circuit} --corner ${corner} --run 2s --look M1)
    set_tests_properties(atari-2600-${corner} PROPERTIES PASS_REGULAR_EXPRESSION
      "██      ██    ██  ██  ██  ██▄▄▄▄██  ██  ▄▄▄▄  ██  ██          ██" FAIL_REGULAR_EXPRESSION "warning:")
  endforeach()
  add_test(NAME atari-2600-reset COMMAND theseus run ${a2600_circuit} --run 1s --press SW1=200ms --run 1s --look M1)
  set_tests_properties(atari-2600-reset PROPERTIES PASS_REGULAR_EXPRESSION
    "████    ██[^\n]*\n[^\n]*████    ██[^\n]*\n[^\n]*████    ██[^\n]*\n[^\n]*████▄▄▄▄██")
else()
  message(STATUS "Demon Attack not found in extras/local/atari2600: the Atari 2600 tests skipped")
endif()

# Zeta SBC V2 with RomWBW: CP/M from the ROM disk lists its files with minimum, typical and maximum delays; CP/M
# from a floppy saves a file and finds it in the directory. The image is not written back.
set(romwbw ${local}/romwbw/Binary)
if(EXISTS ${romwbw}/ZETA2_std.rom)
  set(zeta_circuit ${circuits}/zeta-sbc-v2/zeta-sbc-v2.theseus --set U2.image=${romwbw}/ZETA2_std.rom --timeout 20s)
  foreach(corner min typ max)
    add_test(NAME zeta-sbc-v2-${corner} COMMAND theseus run ${zeta_circuit} --corner ${corner}
             --expect "Boot [H=Help]: " --run 100ms --send "C\\r" --expect "B>" --run 100ms
             --send "DIR B:PIP.COM\\r" --expect "PIP      COM")
    set_tests_properties(zeta-sbc-v2-${corner} PROPERTIES PASS_REGULAR_EXPRESSION "CP/M-80 v2.2.*B: PIP      COM"
                         FAIL_REGULAR_EXPRESSION "error:")
  endforeach()
  if(EXISTS ${romwbw}/fd144_cpm22.img)
    add_test(NAME zeta-sbc-v2-floppy COMMAND theseus run ${zeta_circuit} --set FD1.image=${romwbw}/fd144_cpm22.img
             --expect "Boot [H=Help]: " --run 100ms --send "2\\r" --expect "A>" --run 100ms
             --send "SAVE 4 HELLO.COM\\r" --expect "A>" --run 100ms --send "DIR HELLO.*\\r" --expect "HELLO    COM")
    set_tests_properties(zeta-sbc-v2-floppy PROPERTIES PASS_REGULAR_EXPRESSION "A: HELLO    ASM : HELLO    COM"
                         FAIL_REGULAR_EXPRESSION "error:|Bdos Err")
    # A disk goes into the empty drive while CP/M runs from the ROM, and comes out again.
    add_test(NAME zeta-sbc-v2-swap COMMAND theseus run ${zeta_circuit} --set FD1.inserted=false
             --expect "Boot [H=Help]: " --run 100ms --send "C\\r" --expect "B>" --run 100ms
             --insert FD1=${romwbw}/fd144_cpm22.img --send "DIR C:HELLO.*\\r" --expect "B>" --run 100ms
             --eject FD1 --send "DIR C:\\r" --expect "Bad Sector")
    set_tests_properties(zeta-sbc-v2-swap PROPERTIES PASS_REGULAR_EXPRESSION "C: HELLO    ASM.*Bdos Err On C: Bad Sector"
                         FAIL_REGULAR_EXPRESSION "error:")
  endif()
else()
  message(STATUS "RomWBW files not found in extras/local/romwbw: the Zeta SBC V2 tests skipped")
endif()

# The 68k nano with a check of our own in its ROMs: the RAM, the UART in loopback, the card, and an interrupt
# autovectored by VPA. Needs the GNU assembler for m68k. The interrupt acknowledge selects the RAM and the card
# at once: their bus conflicts on D0 to D7 are those of the real board.
find_program(M68K_AS NAMES m68k-elf-as m68k-linux-gnu-as)
find_program(M68K_LD NAMES m68k-elf-ld m68k-linux-gnu-ld)
find_program(M68K_OBJCOPY NAMES m68k-elf-objcopy m68k-linux-gnu-objcopy)
if(M68K_AS AND M68K_LD AND M68K_OBJCOPY)
  set(check ${CMAKE_CURRENT_BINARY_DIR}/nano)
  add_custom_command(OUTPUT ${check}.hex
    COMMAND ${M68K_AS} -m68000 -o ${check}.o ${CMAKE_CURRENT_SOURCE_DIR}/tests/nano.s
    COMMAND ${M68K_LD} -e 0 -Ttext=0 -o ${check}.elf ${check}.o
    COMMAND ${M68K_OBJCOPY} -O ihex ${check}.elf ${check}.hex
    DEPENDS tests/nano.s)
  add_custom_target(nano_check ALL DEPENDS ${check}.hex)
  foreach(corner min typ max)
    add_test(NAME 68k-nano-check-${corner} COMMAND theseus run ${circuits}/68k-nano/68k-nano.theseus --corner ${corner}
             --set U5.image=${check}.hex --set U7.image=${check}.hex --timeout 1s --expect "card 50" --send "HAL"
             --expect "IBM")
    set_tests_properties(68k-nano-check-${corner} PROPERTIES PASS_REGULAR_EXPRESSION "nano check, card 50IBM"
                         FAIL_REGULAR_EXPRESSION "error:;failed;warning: U")
  endforeach()
endif()

# The 68k nano: its ROM and a program, assembled with vasm, and a FAT16 card. The ROM tests the RAM, finds the
# card, and runs the program, which waits for the button ENTER.
set(nano ${local}/68k-nano/code)
find_program(VASM vasmm68k_mot)
if(EXISTS ${nano}/rom.asm AND VASM)
  set(made ${CMAKE_CURRENT_BINARY_DIR}/68k-nano)
  file(MAKE_DIRECTORY ${made})
  set(vasm "${VASM} -esc -DF_CPU=12000000 -DBAUD=57600 -m68000 -nowarn=2028 -Fbin")
  add_test(NAME 68k-nano-programs COMMAND sh -c "cd ${nano} && ${vasm} -o ${made}/rom.bin rom.asm && ${vasm} -o ${made}/fizzbuzz.bin fizzbuzz.asm && python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/fat16_card.py ${made}/card.img 16 ${made}/fizzbuzz.bin ${nano}/hello.asm=HELLO.TXT")
  set_tests_properties(68k-nano-programs PROPERTIES FIXTURES_SETUP 68k-nano)
  foreach(corner min typ max)
    add_test(NAME 68k-nano-${corner} COMMAND theseus run ${circuits}/68k-nano/68k-nano.theseus --corner ${corner}
             --set U5.image=${made}/rom.bin --set U7.image=${made}/rom.bin --set CF1.image=${made}/card.img
             --timeout 5s --expect "PASSED" --expect "CARD DETECTED" --expect "> " --send ".P HELLO.TXT\\r"
             --expect "hello world" --expect "> " --send "FIZZBUZZ.BIN\\r" --expect "RUNNING" --run 10ms
             --press SW2=1ms --expect "Fizz")
    set_tests_properties(68k-nano-${corner} PROPERTIES FIXTURES_REQUIRED 68k-nano PASS_REGULAR_EXPRESSION "1\n2\nFizz")
  endforeach()
else()
  message(STATUS "68k nano sources or vasmm68k_mot not found: its tests skipped")
endif()

# The same computers on protoboards that Theseus has wired itself, as board_example() of tests/ does.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/boards)
function(extras_board_example name expected)
  set(made ${CMAKE_BINARY_DIR}/boards/${name}.theseus)
  add_test(NAME wire-${name} COMMAND theseus board ${circuits}/${name}/${name}.theseus ${made})
  set_tests_properties(wire-${name} PROPERTIES FIXTURES_SETUP ${name})
  add_test(NAME board-${name} COMMAND theseus run ${made} --board ${ARGN})
  set_tests_properties(board-${name} PROPERTIES FIXTURES_REQUIRED ${name} PASS_REGULAR_EXPRESSION "${expected}")
endfunction()
if(EXISTS ${local}/basic52/BASIC52.HEX)
  extras_board_example(basic-52 " 42" --set U3.image=${local}/basic52/BASIC52.HEX --run 1500ms --send " "
                       --expect ">" --send "PRINT 6*7\\r" --expect " 42")
endif()
if(EXISTS ${circuits}/searle-z80/memory/U6.hex)
  extras_board_example(searle-z80 " 42" --set U6.image=${circuits}/searle-z80/memory/U6.hex --run 1ms --press SW1=1ms
                       --expect "Memory top?" --send "\\r" --expect "Ok" --send "PRINT 6*7\\r" --expect " 42")
endif()
# A whole computer that had no board of its own: it installs and boots CP/M.
if(EXISTS ${hex}/ROM.HEX)
  string(REPLACE "COLD=" "SW1=" install_on_board "${install}")
  extras_board_example(searle-cpm-sio0 "A: TEST" --set U4.image=${hex}/ROM.HEX --terminal TERM1 ${install_on_board})
  # The same computer with its parts arranged and its tracks routed by Theseus, from the schematic alone.
  add_test(NAME pcb-searle-cpm-sio0-lay COMMAND sh -c
           "${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> arrange ${circuits}/searle-cpm-sio0/searle-cpm-sio0.theseus arranged-sio0.theseus --seconds 5 && ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:theseus> route arranged-sio0.theseus routed-sio0.theseus --seconds 15")
  set_tests_properties(pcb-searle-cpm-sio0-lay PROPERTIES FIXTURES_SETUP routed-sio0)
  add_test(NAME pcb-searle-cpm-sio0 COMMAND theseus run routed-sio0.theseus --pcb --set U4.image=${hex}/ROM.HEX
           --terminal TERM1 ${install_on_board})
  set_tests_properties(pcb-searle-cpm-sio0 PROPERTIES FIXTURES_REQUIRED routed-sio0)
endif()
