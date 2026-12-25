// SPDX-License-Identifier: AGPL-3.0-or-later
#include "firmware.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <random>
#include <regex>
#include <set>
#include <stdexcept>
#include <string_view>

#include "platform.h"

namespace theseus {

namespace fs = std::filesystem;

namespace {

using Steps = std::vector<std::vector<std::string>>;

// The newest of the files that a pattern with one * as a folder name matches, by the numbers in their names: so
// that v2.10 comes after v2.9.
fs::path newest(const fs::path &pattern) {
    fs::path base, rest;
    bool star = false;
    for (const fs::path &part : pattern)
        if (star)
            rest /= part;
        else if (part.string() == "*")
            star = true;
        else
            base /= part;
    std::error_code e;
    if (!star || !fs::is_directory(base, e))
        return {};
    auto later = [](const std::string &a, const std::string &b) { // in natural order
        std::size_t i = 0, j = 0;
        while (i < a.size() && j < b.size()) {
            if (std::isdigit(static_cast<unsigned char>(a[i])) && std::isdigit(static_cast<unsigned char>(b[j]))) {
                std::size_t x = i, y = j;
                while (x < a.size() && std::isdigit(static_cast<unsigned char>(a[x])))
                    x++;
                while (y < b.size() && std::isdigit(static_cast<unsigned char>(b[y])))
                    y++;
                const std::string m = a.substr(i, x - i), n = b.substr(j, y - j);
                if (m != n)
                    return m.size() != n.size() ? m.size() > n.size() : m > n;
                i = x, j = y;
            } else {
                if (a[i] != b[j])
                    return a[i] > b[j];
                i++, j++;
            }
        }
        return a.size() - i > b.size() - j;
    };
    fs::path best;
    std::string best_name;
    for (const fs::directory_entry &d : fs::directory_iterator(base, e)) {
        const fs::path full = d.path() / rest;
        if (fs::exists(full, e) && (best.empty() || later(d.path().filename().string(), best_name)))
            best = full, best_name = d.path().filename().string();
    }
    return best;
}

fs::path home() {
#ifdef _WIN32
    const char *h = std::getenv("USERPROFILE");
#else
    const char *h = std::getenv("HOME");
#endif
    return h ? fs::path(h) : fs::path();
}

#ifdef _WIN32
constexpr const char *kExe = ".exe";
#else
constexpr const char *kExe = "";
#endif

// A program from the path, or else from the first of some places where its installer puts it. A place may have one
// * as a folder name, for the newest version.
std::string located(const std::string &name, const std::vector<fs::path> &places) {
    if (!find_program(name).empty())
        return name;
    std::error_code e;
    for (const fs::path &p : places)
        if (const fs::path f = p.string().find('*') != std::string::npos ? newest(p) : p; !f.empty() && fs::is_regular_file(f, e))
            return f.string();
    return name; // so that the error names it
}

// TI's msp430-gcc, from the path or from its usual folders, with the support files in its include folder.
// -fno-tree-ter: msp430-gcc 9.3 at -Os drops the zero extension of some 8-bit results without it.
Steps msp430(const Files &f, const char *mcu) {
    std::vector<fs::path> places{home() / "ti/msp430-gcc/bin" / (std::string("msp430-elf-gcc") + kExe)};
#ifdef _WIN32
    places.push_back("C:/ti/msp430-gcc/bin/msp430-elf-gcc.exe");
#endif
    const std::string gcc = located("msp430-elf-gcc", places);
    const fs::path found = fs::path(gcc).has_parent_path() ? fs::path(gcc) : find_program(gcc);
    const fs::path top = found.parent_path().parent_path();
    const std::string objcopy =
        found.empty() ? "msp430-elf-objcopy" : (found.parent_path() / (std::string("msp430-elf-objcopy") + kExe)).string();
    return {{gcc, std::string("-mmcu=") + mcu, "-I" + (top / "include").string(), "-L" + (top / "include").string(), "-Os",
             "-fno-tree-ter", "-ffunction-sections", "-Wl,--gc-sections", "-o", f.stem + ".elf", f.source},
            {objcopy, "-O", "ihex", f.stem + ".elf", f.output}};
}

// XC8 needs the device pack of MPLAB X. Where they are not on the path, the newest ones installed are taken.
// It leaves many files where it runs, so it runs in a folder of its own (see run_builds).
Steps xc8(const Files &f, const char *cpu, const char *pack) {
#ifdef _WIN32
    const fs::path compilers = "C:/Program Files/Microchip/xc8/*/bin/xc8-cc.exe", packs = "C:/Program Files/Microchip/MPLABX/*/packs";
#else
    const fs::path compilers = "/opt/microchip/xc8/*/bin/xc8-cc", packs = "/opt/microchip/mplabx/*/packs";
#endif
    const fs::path dfp = newest(newest(packs) / "Microchip" / pack / "*" / "xc8"); // the newest pack of the newest MPLAB X
    return {{located("xc8-cc", {compilers}), std::string("-mcpu=") + cpu, "-mdfp=" + dfp.string(), "-O2",
             "-mstack=reentrant", "-o", "out.hex", f.source},
            {"=copy", "out.hex", f.output}};
}

// GCC for the 68000: m68k-elf-gcc where it is installed, else the m68k-linux-gnu-gcc of Linux distributions. The
// program has no C library and no libgcc, whose copy in Linux distributions is made for the 68020: it brings its own
// start, memcpy and memset if it uses them, and the 32-bit multiplication and division (__mulsi3, __divsi3, ...).
// The 68000 cannot read a word at an odd address, but GCC joins neighbouring byte accesses into words even with
// -mstrict-align: store merging and the passes that find byte swaps must be off.
Steps m68k(const Files &f) {
    const std::string prefix = find_program("m68k-elf-gcc").empty() ? "m68k-linux-gnu-" : "m68k-elf-";
    return {{prefix + "gcc", "-m68000", "-mstrict-align", "-fno-store-merging", "-fno-expensive-optimizations", "-Os",
             "-ffreestanding", "-nostdlib", "-fno-pie", "-no-pie", "-static", "-ffunction-sections", "-fdata-sections",
             "-Wl,--gc-sections", "-Wl,--build-id=none", "-T", f.stem + ".ld", "-o", f.stem + ".elf", f.source},
            {prefix + "objcopy", "-O", "ihex", f.stem + ".elf", f.output}};
}

} // namespace

const std::vector<Tool> &tools() {
    static const std::vector<Tool> list = {
        {"gpasm", "PIC assembler of gputils", [](const Files &f) -> Steps { return {{"gpasm", "-o", f.output, f.source}}; }},
        {"pasmo", "Z80 assembler", [](const Files &f) -> Steps { return {{"pasmo", "--hex", f.source, f.output}}; }},
        {"z80asm", "Z80 assembler, binary output", [](const Files &f) -> Steps { return {{"z80asm", "-o", f.output, f.source}}; }},
        {"ca65", "6502 assembler of cc65, linked by the configuration beside the source (NAME.cfg)",
         [](const Files &f) -> Steps {
             return {{"ca65", "--cpu", "65C02", "-o", f.stem + ".o", f.source},
                     {"ld65", "-C", f.stem + ".cfg", "-o", f.output, f.stem + ".o"}};
         }},
        {"m68k-gcc", "C compiler and assembler of GCC for the 68000, linked by the script beside the source (NAME.ld)",
         [](const Files &f) { return m68k(f); }},
        {"sdas8051", "8051 assembler of SDCC",
         [](const Files &f) -> Steps {
             return {{"sdas8051", "-plosgff", f.source}, {"sdld", "-i", f.stem}, {"=move", f.stem + ".ihx", f.output}};
         }},
        {"sdasz80", "Z80 assembler of SDCC",
         [](const Files &f) -> Steps {
             return {{"sdasz80", "-plosgff", f.source}, {"sdldz80", "-i", f.stem}, {"=move", f.stem + ".ihx", f.output}};
         }},
        {"sdcc-8051", "C compiler for the 8051 family", [](const Files &f) -> Steps { return {{"sdcc", "-mmcs51", "-o", f.output, f.source}}; }},
        {"sdcc-z80", "C compiler for the Z80", [](const Files &f) -> Steps { return {{"sdcc", "-mz80", "-o", f.output, f.source}}; }},
        {"sdcc-pic14", "C compiler for the PIC16",
         [](const Files &f) -> Steps { return {{"sdcc", "-mpic14", "--use-non-free", "-o", f.output, f.source}}; }},
        {"avr-gcc-atmega328p", "C compiler and assembler for the ATmega328P",
         [](const Files &f) -> Steps {
             return {{"avr-gcc", "-mmcu=atmega328p", "-Os", "-o", f.stem + ".elf", f.source},
                     {"avr-objcopy", "-O", "ihex", f.stem + ".elf", f.output}};
         }},
        {"avr-gcc-atmega8515", "C compiler and assembler for the ATmega8515",
         [](const Files &f) -> Steps {
             return {{"avr-gcc", "-mmcu=atmega8515", "-Os", "-o", f.stem + ".elf", f.source},
                     {"avr-objcopy", "-O", "ihex", f.stem + ".elf", f.output}};
         }},
        {"msp430-gcc-msp430g2231", "C compiler and assembler of TI for the MSP430G2231", [](const Files &f) { return msp430(f, "msp430g2231"); }},
        {"msp430-gcc-msp430g2452", "C compiler and assembler of TI for the MSP430G2452", [](const Files &f) { return msp430(f, "msp430g2452"); }},
        {"msp430-gcc-msp430f1122", "C compiler and assembler of TI for the MSP430F1122", [](const Files &f) { return msp430(f, "msp430f1122"); }},
        {"msp430-gcc-msp430f1222", "C compiler and assembler of TI for the MSP430F1222", [](const Files &f) { return msp430(f, "msp430f1222"); }},
        {"msp430-gcc-msp430f2132", "C compiler and assembler of TI for the MSP430F2132", [](const Files &f) { return msp430(f, "msp430f2132"); }},
        {"xc8-pic18f4550", "C compiler of Microchip for the PIC18F4550", [](const Files &f) { return xc8(f, "18f4550", "PIC18Fxxxx_DFP"); }},
    };
    return list;
}

namespace {

// Shell quoting of a name, for the project's own command: sh on Linux, cmd on Windows.
std::string quoted(const std::string &s) {
#ifdef _WIN32
    return "\"" + s + "\"";
#else
    std::string out = "'";
    for (const char c : s)
        out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
#endif
}

const Tool &tool_of(const Build &b) {
    for (const Tool &t : tools())
        if (b.tool == t.name)
            return t;
    throw std::runtime_error(b.source + ": unknown tool '" + b.tool + "'");
}

std::string shell_line(const Build &b) {
    std::string c = b.command;
    const fs::path source(b.source);
    const std::pair<const char *, std::string> fields[] = {
        {"{source}", quoted(b.source)}, {"{output}", quoted(b.output)}, {"{stem}", quoted((source.parent_path() / source.stem()).string())}};
    for (const auto &[key, value] : fields)
        for (std::size_t at; (at = c.find(key)) != std::string::npos;)
            c.replace(at, std::string(key).size(), value);
    return c;
}

// Runs the steps of a tool in a folder; =move and =copy are done here. Stops at the first that fails.
bool run_steps(const std::vector<std::vector<std::string>> &steps, const fs::path &folder, std::string &text) {
    for (const std::vector<std::string> &step : steps) {
        if (step.at(0) == "=move" || step.at(0) == "=copy") {
            std::error_code e;
            const fs::path from = folder / step.at(1), to = folder / step.at(2);
            if (step[0] == "=move") {
                fs::remove(to, e);
                fs::rename(from, to, e);
            } else {
                fs::copy_file(from, to, fs::copy_options::overwrite_existing, e);
            }
            if (e) {
                text += step.at(1) + ": " + e.message() + "\n";
                return false;
            }
            continue;
        }
        if (run_program(step, folder, text) != 0)
            return false;
    }
    return true;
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
        bool done = false;
        if (b.tool == "command") {
            done = run_shell(shell_line(b), folder, r.text) == 0;
        } else {
            const Tool &t = tool_of(b);
            const fs::path source(b.source);
            if (std::string_view(t.name).starts_with("xc8")) { // it leaves its files where it runs
                const fs::path work = fs::temp_directory_path() / ("theseus-build-" + std::to_string(std::random_device{}()));
                fs::create_directories(work);
                const Files f{fs::absolute(folder / b.source).string(), fs::absolute(folder / b.output).string(),
                              fs::absolute(folder / source.parent_path() / source.stem()).string()};
                done = run_steps(t.steps(f), work, r.text);
                std::error_code e;
                fs::remove_all(work, e);
            } else {
                const Files f{b.source, b.output, (source.parent_path() / source.stem()).string()};
                done = run_steps(t.steps(f), folder, r.text);
            }
        }
        r.ok = done && fs::is_regular_file(folder / b.output);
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

} // namespace theseus
