// SPDX-License-Identifier: AGPL-3.0-or-later
#include "build.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <regex>
#include <set>
#include <stdexcept>
#include <sys/wait.h>

namespace theseus {

namespace fs = std::filesystem;

const std::vector<Tool> &tools() {
    static const std::vector<Tool> list = {
        {"gpasm", "PIC assembler of gputils", "gpasm -o {output} {source}"},
        {"pasmo", "Z80 assembler", "pasmo --hex {source} {output}"},
        {"z80asm", "Z80 assembler, binary output", "z80asm -o {output} {source}"},
        {"sdas8051", "8051 assembler of SDCC", "sdas8051 -plosgff {source} && sdld -i {stem} && mv {stem}.ihx {output}"},
        {"sdasz80", "Z80 assembler of SDCC", "sdasz80 -plosgff {source} && sdldz80 -i {stem} && mv {stem}.ihx {output}"},
        {"sdcc-8051", "C compiler for the 8051 family", "sdcc -mmcs51 -o {output} {source}"},
        {"sdcc-z80", "C compiler for the Z80", "sdcc -mz80 -o {output} {source}"},
        {"sdcc-pic14", "C compiler for the PIC16", "sdcc -mpic14 --use-non-free -o {output} {source}"},
        {"avr-gcc-atmega328p", "C compiler and assembler for the ATmega328P",
         "avr-gcc -mmcu=atmega328p -Os -o {stem}.elf {source} && avr-objcopy -O ihex {stem}.elf {output}"},
        {"avr-gcc-atmega8515", "C compiler and assembler for the ATmega8515",
         "avr-gcc -mmcu=atmega8515 -Os -o {stem}.elf {source} && avr-objcopy -O ihex {stem}.elf {output}"},
        // TI's msp430-gcc, from the path or from ~/ti/msp430-gcc, with the support files in its include folder.
        // -fno-tree-ter: msp430-gcc 9.3 at -Os drops the zero extension of some 8-bit results without it.
        {"msp430-gcc-msp430g2231", "C compiler and assembler of TI for the MSP430G2231",
         "g=$(dirname \"$(command -v msp430-elf-gcc || echo ~/ti/msp430-gcc/bin/msp430-elf-gcc)\")/..; "
         "\"$g/bin/msp430-elf-gcc\" -mmcu=msp430g2231 -I\"$g/include\" -L\"$g/include\" -Os -fno-tree-ter "
         "-ffunction-sections -Wl,--gc-sections -o {stem}.elf {source} && \"$g/bin/msp430-elf-objcopy\" -O ihex {stem}.elf {output}"},
        {"msp430-gcc-msp430g2452", "C compiler and assembler of TI for the MSP430G2452",
         "g=$(dirname \"$(command -v msp430-elf-gcc || echo ~/ti/msp430-gcc/bin/msp430-elf-gcc)\")/..; "
         "\"$g/bin/msp430-elf-gcc\" -mmcu=msp430g2452 -I\"$g/include\" -L\"$g/include\" -Os -fno-tree-ter "
         "-ffunction-sections -Wl,--gc-sections -o {stem}.elf {source} && \"$g/bin/msp430-elf-objcopy\" -O ihex {stem}.elf {output}"},
        {"msp430-gcc-msp430f1122", "C compiler and assembler of TI for the MSP430F1122",
         "g=$(dirname \"$(command -v msp430-elf-gcc || echo ~/ti/msp430-gcc/bin/msp430-elf-gcc)\")/..; "
         "\"$g/bin/msp430-elf-gcc\" -mmcu=msp430f1122 -I\"$g/include\" -L\"$g/include\" -Os -fno-tree-ter "
         "-ffunction-sections -Wl,--gc-sections -o {stem}.elf {source} && \"$g/bin/msp430-elf-objcopy\" -O ihex {stem}.elf {output}"},
        {"msp430-gcc-msp430f1222", "C compiler and assembler of TI for the MSP430F1222",
         "g=$(dirname \"$(command -v msp430-elf-gcc || echo ~/ti/msp430-gcc/bin/msp430-elf-gcc)\")/..; "
         "\"$g/bin/msp430-elf-gcc\" -mmcu=msp430f1222 -I\"$g/include\" -L\"$g/include\" -Os -fno-tree-ter "
         "-ffunction-sections -Wl,--gc-sections -o {stem}.elf {source} && \"$g/bin/msp430-elf-objcopy\" -O ihex {stem}.elf {output}"},
        {"msp430-gcc-msp430f2132", "C compiler and assembler of TI for the MSP430F2132",
         "g=$(dirname \"$(command -v msp430-elf-gcc || echo ~/ti/msp430-gcc/bin/msp430-elf-gcc)\")/..; "
         "\"$g/bin/msp430-elf-gcc\" -mmcu=msp430f2132 -I\"$g/include\" -L\"$g/include\" -Os -fno-tree-ter "
         "-ffunction-sections -Wl,--gc-sections -o {stem}.elf {source} && \"$g/bin/msp430-elf-objcopy\" -O ihex {stem}.elf {output}"},
        // XC8 needs the device pack of MPLAB X. Where they are not on the path, the newest ones installed are taken.
        // It leaves many files where it runs, so it runs in a temporary folder.
        {"xc8-pic18f4550", "C compiler of Microchip for the PIC18F4550",
         "s=\"$PWD\"/{source}; o=\"$PWD\"/{output}; t=$(mktemp -d) && (cd \"$t\" && "
         "\"$(command -v xc8-cc || ls -d /opt/microchip/xc8/*/bin/xc8-cc | sort -V | tail -n 1)\" -mcpu=18f4550 "
         "-mdfp=\"$(ls -d /opt/microchip/mplabx/*/packs/Microchip/PIC18Fxxxx_DFP/*/xc8 | sort -V | tail -n 1)\" "
         "-O2 -mstack=reentrant -o out.hex \"$s\" && cp out.hex \"$o\"); r=$?; rm -rf \"$t\"; exit $r"},
    };
    return list;
}

namespace {

std::string quoted(const std::string &s) {
    std::string out = "'";
    for (const char c : s)
        out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

std::string command_of(const Build &b) {
    std::string c = b.command;
    if (b.tool != "command") {
        c.clear();
        for (const Tool &t : tools())
            if (b.tool == t.name)
                c = t.command;
        if (c.empty())
            throw std::runtime_error(b.source + ": unknown tool '" + b.tool + "'");
    }
    const fs::path source(b.source);
    const std::pair<const char *, std::string> fields[] = {
        {"{source}", quoted(b.source)}, {"{output}", quoted(b.output)}, {"{stem}", quoted((source.parent_path() / source.stem()).string())}};
    for (const auto &[key, value] : fields)
        for (std::size_t at; (at = c.find(key)) != std::string::npos;)
            c.replace(at, std::string(key).size(), value);
    return c;
}

// The source and the files of the project that it includes or takes in whole (incbin), as far as they can be found.
void gather(const fs::path &file, std::set<fs::path> &seen) {
    if (!seen.insert(file).second)
        return;
    std::ifstream in(file);
    static const std::regex include(R"(^\s*[#.]?(?:include|incbin)\s+["<]?([^">\s;]+))", std::regex::icase);
    std::smatch m;
    for (std::string line; std::getline(in, line);)
        if (std::regex_search(line, m, include))
            if (const fs::path p = file.parent_path() / m[1].str(); fs::is_regular_file(p))
                gather(p, seen);
}

bool stale(const Build &b, const fs::path &folder) {
    const fs::path output = folder / b.output;
    std::error_code e;
    const auto made = fs::last_write_time(output, e);
    if (e)
        return true;
    std::set<fs::path> files;
    gather(folder / b.source, files);
    for (const fs::path &f : files)
        if (fs::last_write_time(f, e) > made && !e)
            return true;
    return false;
}

} // namespace

std::vector<Built> run_builds(const std::vector<Build> &builds, const fs::path &folder, bool all) {
    std::vector<Built> out;
    for (const Build &b : builds) {
        Built &r = out.emplace_back(Built{&b, false, true, {}});
        if (!fs::is_regular_file(folder / b.source)) {
            r.ok = false;
            r.text = "the source " + b.source + " is missing";
            break;
        }
        if (!all && !stale(b, folder))
            continue;
        r.ran = true;
        const std::string line = "cd " + quoted(folder.string()) + " && { " + command_of(b) + " ; } 2>&1";
        FILE *p = popen(line.c_str(), "r");
        if (!p)
            throw std::runtime_error("cannot start a shell");
        std::array<char, 4096> chunk;
        for (std::size_t n; (n = std::fread(chunk.data(), 1, chunk.size(), p)) > 0;)
            r.text.append(chunk.data(), n);
        const int status = pclose(p);
        r.ok = WIFEXITED(status) && WEXITSTATUS(status) == 0 && fs::is_regular_file(folder / b.output);
        if (r.ok && stale(b, folder)) // a tool that keeps an old output on errors
            r.ok = false;
        if (!r.ok) {
            if (r.text.empty())
                r.text = "it made no " + b.output;
            std::error_code e;
            fs::remove(folder / b.output, e); // so that the next run tries again
            break;
        }
    }
    return out;
}

bool is_built(const std::vector<Build> &builds, const fs::path &folder, const fs::path &file) {
    std::error_code e;
    for (const Build &b : builds)
        if (fs::equivalent(folder / b.output, file, e))
            return true;
    return false;
}

} // namespace theseus
