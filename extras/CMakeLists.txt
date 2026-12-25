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
