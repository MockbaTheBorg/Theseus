# One place to build, test and package Theseus. CMake does the work; `make help` lists the targets.
#
# Settings, given on the command line (make test JOBS=4) or kept in local/make.mk:
#   BUILD       build folder (default build)
#   JOBS        jobs at once (default: one per CPU)
#   TEST_JOBS   tests at once (default 8: some tests measure time and fail on a crowded computer)
#   EXTRAS      ON or OFF: also test the computers of extras/ (kept by CMake until changed)
#   QT_LINUX    Qt for Linux from the Qt archive, for the Linux package
#   QT_WINDOWS  Qt for Windows, its MinGW build, for the Windows zip and its tests under Wine

BUILD ?= build
JOBS ?= $(shell nproc)
TEST_JOBS ?= 8
-include local/make.mk

THESEUS = $(BUILD)/theseus
EXAMPLES = $(sort $(wildcard circuits/examples/*/*.theseus))
EXTRA_PROJECTS = $(sort $(wildcard extras/circuits/*/*.theseus))

.PHONY: all cli configure test clean distclean rebuild examples examples-all extras extras-all gui \
        linux-dist windows windows-dist windows-test help
.DEFAULT_GOAL := all
MAKEFLAGS += --no-print-directory

all: configure
	cmake --build $(BUILD) -j$(JOBS)

# Only the command line program, which makes the programs of the projects.
cli: configure
	@cmake --build $(BUILD) -j$(JOBS) --target theseus

configure:
	@if [ ! -f $(BUILD)/CMakeCache.txt ] || [ -n "$(EXTRAS)" ]; then \
	    cmake -S . -B $(BUILD) $(if $(EXTRAS),-DTHESEUS_EXTRAS=$(EXTRAS)); fi

test: all
	cd $(BUILD) && QT_QPA_PLATFORM=offscreen ctest -j$(TEST_JOBS) --output-on-failure

clean:
	@if [ -f $(BUILD)/CMakeCache.txt ]; then cmake --build $(BUILD) --target clean; fi

distclean:
	rm -rf $(BUILD) build-linux build-windows

rebuild: clean
	$(MAKE) all

# The programs of the projects, made from their sources: only those whose sources changed, or all of them.
examples: cli
	@for p in $(EXAMPLES); do $(THESEUS) build "$$p" || exit 1; done

examples-all: cli
	@for p in $(EXAMPLES); do echo "$$p"; $(THESEUS) build "$$p" --all || exit 1; done

extras: cli
	@for p in $(EXTRA_PROJECTS); do $(THESEUS) build "$$p" || exit 1; done

extras-all: cli
	@for p in $(EXTRA_PROJECTS); do echo "$$p"; $(THESEUS) build "$$p" --all || exit 1; done

gui: all
	$(BUILD)/theseus-gui $(PROJECT)

linux-dist:
	tools/linux-dist.sh $(or $(QT_LINUX),$(error set QT_LINUX to Qt for Linux, such as ~/Qt/6.10.2/gcc_64))

windows-dist:
	tools/windows-dist.sh $(or $(QT_WINDOWS),$(error set QT_WINDOWS to Qt for Windows, such as ~/Qt/6.10.2/mingw_64))

# The Windows programs and their tests, under Wine, with the DLLs of the compiler and of Qt found where they are.
windows:
	@[ -f build-windows/CMakeCache.txt ] || cmake -S . -B build-windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake \
	    -DCMAKE_PREFIX_PATH=$(or $(QT_WINDOWS),$(error set QT_WINDOWS)) -DTHESEUS_NATIVE=OFF
	cmake --build build-windows -j$(JOBS)

windows-test: windows
	cd build-windows && WINEDEBUG=-all QT_QPA_PLATFORM=offscreen \
	    WINEPATH="Z:$$(dirname $$(x86_64-w64-mingw32-g++-posix -print-libgcc-file-name));Z:/usr/x86_64-w64-mingw32/lib;Z:$(QT_WINDOWS)/bin" \
	    QT_PLUGIN_PATH="Z:$(QT_WINDOWS)/plugins" ctest -j$(TEST_JOBS) --timeout 900 --output-on-failure

help:
	@echo "make                build the programs and the tests in $(BUILD)"
	@echo "make test           build, then run every test"
	@echo "make clean          remove what the build made, keep the settings of CMake"
	@echo "make rebuild        clean, then build"
	@echo "make distclean      remove the build folders"
	@echo "make examples       make the programs of the examples whose sources changed"
	@echo "make examples-all   make the programs of every example again"
	@echo "make extras         make the programs of the projects in extras/; extras-all for all of them"
	@echo "make gui            start Theseus; PROJECT=file.theseus opens a project"
	@echo "make EXTRAS=ON      also test the computers of extras/ from now on; EXTRAS=OFF stops it"
	@echo "make linux-dist     make the Linux package (QT_LINUX)"
	@echo "make windows        build for Windows in build-windows (QT_WINDOWS)"
	@echo "make windows-test   run the tests of the Windows build under Wine"
	@echo "make windows-dist   make the Windows zip (QT_WINDOWS)"
