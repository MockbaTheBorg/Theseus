cmake_minimum_required(VERSION 3.25)
project(Theseus VERSION 1.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()
set(THESEUS_VERSION "1.00") # as the programs show it
add_compile_definitions(THESEUS_VERSION="${THESEUS_VERSION}")

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
add_compile_options(-Wall -Wextra)
if(WIN32)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
endif()
option(THESEUS_NATIVE "Use every instruction of this computer's CPU; turn off to copy the build elsewhere" ON)
if(THESEUS_NATIVE)
  add_compile_options(-march=native)
endif()

add_library(theseus_sdk INTERFACE)
target_include_directories(theseus_sdk INTERFACE sdk/include)

add_library(theseus_core STATIC core/simulator.cpp core/supplies.cpp core/analog.cpp core/analog_devices.cpp core/analog_engine.cpp core/analog_parts.cpp core/circuit.cpp core/function.cpp core/builtin.cpp core/json.cpp core/platform.cpp)
target_include_directories(theseus_core PUBLIC core)
target_link_libraries(theseus_core PUBLIC theseus_sdk ${CMAKE_DL_LIBS})

add_library(theseus_design STATIC design/symbol.cpp design/netlist.cpp design/schematic.cpp design/subcircuit.cpp design/board.cpp design/footprint.cpp design/pcb.cpp design/route.cpp design/specctra.cpp design/tracks.cpp design/tidy.cpp design/place.cpp design/make_room.cpp design/smooth.cpp design/zone.cpp design/font.cpp design/kicad.cpp design/project.cpp design/build.cpp design/plot.cpp)
target_include_directories(theseus_design PUBLIC design)
target_link_libraries(theseus_design PUBLIC theseus_core)

# Making the programs of a project with assemblers and compilers, apart from the simulator and the design library.
add_library(theseus_firmware STATIC firmware/firmware.cpp)
target_include_directories(theseus_firmware PUBLIC firmware)
target_link_libraries(theseus_firmware PUBLIC theseus_design)

# On Windows each program carries its icon and its version.
function(program_resources target icon description)
  if(WIN32)
    set(NAME ${target})
    set(ICON ${CMAKE_SOURCE_DIR}/logos/app/${icon}.ico)
    set(DESCRIPTION ${description})
    configure_file(cmake/program.rc.in ${CMAKE_BINARY_DIR}/${target}.rc @ONLY)
    target_sources(${target} PRIVATE ${CMAKE_BINARY_DIR}/${target}.rc)
  endif()
endfunction()

add_executable(theseus cli/main.cpp)
target_link_libraries(theseus PRIVATE theseus_firmware)
program_resources(theseus theseus "Theseus, the circuit simulator, on the command line")

# The graphical program. Without Qt only the command line is built.
find_package(Qt6 6.5 COMPONENTS Widgets Test)
if(Qt6_FOUND)
  add_library(theseus_gui_parts STATIC
    gui/about.cpp gui/actions.cpp gui/board_render.cpp gui/board_view.cpp gui/canvas.cpp gui/control_panel.cpp gui/copper_pdf.cpp gui/document.cpp gui/function_window.cpp gui/drawers.cpp gui/edge_panel.cpp gui/edit_view.cpp gui/main_window.cpp gui/net_classes.cpp gui/pcb_view.cpp gui/pins_dialog.cpp gui/plot_render.cpp gui/programs_dialog.cpp gui/debugger_window.cpp gui/desktop_menu.cpp gui/properties.cpp gui/protocols.cpp gui/recorder_window.cpp
    gui/render.cpp gui/runner.cpp gui/sound.cpp gui/panel.cpp gui/phosphor.cpp gui/generator_window.cpp gui/supply_window.cpp gui/terminal.cpp gui/theme.cpp gui/vt100.cpp gui/wire_list.cpp gui/build_sheet.cpp)
  set_target_properties(theseus_gui_parts PROPERTIES AUTOMOC ON)
  # The logos, each for a dark and a light theme; Qt reads SVG with its image plugin.
  file(GLOB logos CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR} logos/*.svg logos/app/*.svg)
  qt_add_resources(theseus_gui_parts logos PREFIX / FILES ${logos})
  target_include_directories(theseus_gui_parts PUBLIC gui)
  target_compile_definitions(theseus_gui_parts PUBLIC QT_NO_KEYWORDS)
  target_link_libraries(theseus_gui_parts PUBLIC theseus_firmware Qt6::Widgets)
  find_path(PULSE_INCLUDE pulse/simple.h)
  find_library(PULSE_SIMPLE pulse-simple)
  if(WIN32)
    target_link_libraries(theseus_gui_parts PRIVATE winmm) # the loudspeakers
  elseif(PULSE_INCLUDE AND PULSE_SIMPLE)
    target_compile_definitions(theseus_gui_parts PRIVATE THESEUS_PULSE)
    target_include_directories(theseus_gui_parts PRIVATE ${PULSE_INCLUDE})
    target_link_libraries(theseus_gui_parts PRIVATE ${PULSE_SIMPLE})
  else()
    message(STATUS "libpulse not found: loudspeakers stay silent")
  endif()
  add_executable(theseus-gui WIN32 gui/main.cpp)
  target_link_libraries(theseus-gui PRIVATE theseus_gui_parts)
  program_resources(theseus-gui theseus "Theseus, the circuit simulator")
  # A separate tool to look at and edit the symbols of the modules in the source tree.
  add_executable(theseus-symbols WIN32 gui/symbol_tool.cpp)
  target_link_libraries(theseus-symbols PRIVATE theseus_gui_parts)
  program_resources(theseus-symbols theseus-symbols "The symbol editor of Theseus")
  target_compile_definitions(theseus-symbols PRIVATE THESEUS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  foreach(theme dark light)
    configure_file(gui/themes/${theme}.json ${CMAKE_BINARY_DIR}/themes/${theme}.json COPYONLY)
  endforeach()
else()
  message(STATUS "Qt 6 not found: the graphical program is not built")
endif()

configure_file(modules/logic_families.json ${CMAKE_BINARY_DIR}/modules/logic_families.json COPYONLY)

# Every module folder is mirrored in build/modules, next to its compiled code if it has any.
file(GLOB_RECURSE manifests CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR} modules/module.json modules/*/module.json)
# Symbols that several modules share.
file(GLOB shared_symbols CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR} modules/symbols/*.kicad_sym
     modules/symbols/primitives/*.kicad_sym)
foreach(symbol ${shared_symbols})
  configure_file(${symbol} ${CMAKE_BINARY_DIR}/${symbol} COPYONLY)
endforeach()
foreach(manifest ${manifests})
  get_filename_component(dir ${manifest} DIRECTORY)
  configure_file(${manifest} ${CMAKE_BINARY_DIR}/${manifest} COPYONLY)
  if(EXISTS ${CMAKE_SOURCE_DIR}/${dir}/symbol.kicad_sym)
    configure_file(${dir}/symbol.kicad_sym ${CMAKE_BINARY_DIR}/${dir}/symbol.kicad_sym COPYONLY)
  endif()
  file(GLOB sources CONFIGURE_DEPENDS ${dir}/*.cpp)
  if(sources)
    string(REPLACE "/" "_" target ${dir})
    add_library(${target} MODULE ${sources})
    target_link_libraries(${target} PRIVATE theseus_sdk)
    set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME module
                          LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${dir})
  endif()
endforeach()

# The demonstration computers of extras/ and their tests. Nothing else needs them.
option(THESEUS_EXTRAS "Also test what is in extras/: the Searle computers, CP/M and BASIC-52" OFF)

enable_testing()
add_subdirectory(tests)
if(THESEUS_EXTRAS)
  add_subdirectory(extras)
endif()
