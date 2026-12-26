// Command-line runner: headless tests, benchmarks and a live terminal.
// SPDX-License-Identifier: AGPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <iterator>
#include <vector>

#include "project.h"
#include "firmware.h"
#include "kicad.h"
#include "specctra.h"
#include "place.h"
#include "plot.h"
#include "route.h"
#include "theseus/image.h"
#include "make_room.h"
#include "platform.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

const char *const kUsage = R"(usage: theseus run CIRCUIT [options] [steps]     a project (.theseus) or a netlist (.json)
       theseus board PROJECT NEW_PROJECT            put a schematic on protoboards and wire them
       theseus pcb PROJECT NEW_PROJECT [--layers 1|2] [--no-jumpers] [--home]
                                                    put the parts of a schematic on a printed circuit board: with one
                                                    layer of copper, without wire jumpers, or with tracks to etch at home
       theseus arrange PROJECT NEW_PROJECT [--seconds N] [--grow]  move the parts that are not locked where their connections are short
       theseus route PROJECT NEW_PROJECT [--seconds N] [--move-parts]  lay the tracks that the printed circuit board still misses,
                                                    then make them shorter until N seconds are up (default 60);
                                                    --move-parts lays all again and moves parts that are in the way
       theseus gerber PROJECT FOLDER                write the files that a factory makes the board from
       theseus kicad PROJECT FILE.kicad_pcb         write the board for KiCad
       theseus dsn PROJECT FILE.dsn                 write the board for an outside autorouter
       theseus ses PROJECT FILE.ses NEW_PROJECT     take the tracks and vias from what the autorouter gave back
       theseus build PROJECT [--all]                make the programs of a project; --all also those that are new
       theseus plot PROJECT [NEW_PROJECT]           compute the plots on its sheets and tell what they show
       theseus list [--modules DIR]
       theseus --version                            print the version

options
  --modules DIR            module folder (default: modules next to this program)
  --board                  run the protoboard of a project that also has a schematic
  --pcb                    run the printed circuit board of a project
  --set REF.PARAM=VALUE    override a component parameter
  --corner min|typ|max     delays to use (default: typ)
  --strict                 timing violations corrupt data instead of only warning
  --seed N                 power-up contents of memories and registers
  --vcd FILE               record every net for GTKWave; analog nets also as voltages, in the scope "volts"
  --vcd-step TIME          how often the voltages are looked at, default 1us
  --speed X                limit to X times real time (default: unlimited; --live uses 1)
  --timeout TIME           simulated time allowed for each --expect (default 10s)
  --terminal REF           terminal to use (default: the first one named TERM...)

steps, run in order
  --run TIME               run for this long, e.g. 500us, 20ms, 2s
  --press REF=TIME         hold a button, then release it
  --send TEXT              type into the serial terminal; \r, \n and \\ are understood
  --send-file FILE         type a text file, with CR as line end
  --save REF=FILE          write the contents of a memory or disk to a file
  --insert REF=FILE        put a disk into a drive
  --eject REF              take the disk out of a drive
  --expect TEXT            run until the terminal has shown TEXT
  --look REF               print what a display shows; the brightness of each lamp of an LED
  --measure NET=TIME       run for this long and print the voltage of a net: lowest, highest, mean, frequency
  --set-live REF.PARAM=VALUE  turn a knob, such as RV1.position=30
  --live                   connect this keyboard to the terminal; Ctrl-] quits
)";

struct UsageError : std::runtime_error {
    using runtime_error::runtime_error;
};

Time parse_time(const std::string &s) {
    std::size_t used = 0;
    double v = 0;
    try {
        v = std::stod(s, &used);
    } catch (const std::exception &) {
    }
    std::string unit = s.substr(used);
    Time k = unit == "ns" ? kNs : unit == "us" ? kUs : unit == "ms" ? kMs : unit == "s" ? kSec : 0;
    if (!used || !k || !(v >= 0 && v * static_cast<double>(k) < 9e18))
        throw UsageError("bad time '" + s + "'");
    return static_cast<Time>(v * static_cast<double>(k));
}

std::string format_time(Time t) {
    char b[40];
    double a = std::abs(static_cast<double>(t));
    const auto [k, unit] = a >= kSec  ? std::pair{double(kSec), "s"}
                           : a >= kMs ? std::pair{double(kMs), "ms"}
                           : a >= kUs ? std::pair{double(kUs), "us"}
                                      : std::pair{double(kNs), "ns"};
    std::snprintf(b, sizeof b, "%.4g %s", static_cast<double>(t) / k, unit);
    return b;
}

std::string unescape(const std::string &s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            o += s[i];
            continue;
        }
        char c = s[++i];
        o += c == 'r' ? '\r' : c == 'n' ? '\n' : c;
    }
    return o;
}

class Vcd {
  public:
    Vcd(const std::string &file, const Simulator &sim) : f_(file) {
        if (!f_)
            throw std::runtime_error("cannot write '" + file + "'");
        f_ << "$timescale 1ps $end\n$scope module circuit $end\n";
        for (int i = 0; i < sim.net_count(); i++)
            f_ << "$var wire 1 " << id(i) << ' ' << sim.net_name(i) << " $end\n";
        f_ << "$upscope $end\n$scope module volts $end\n";
        for (int i = 0; i < sim.net_count(); i++)
            if (sim.net_is_analog(i)) {
                analog_.push_back({i, NAN});
                f_ << "$var real 64 " << id(sim.net_count() + i) << ' ' << sim.net_name(i) << " $end\n";
            }
        f_ << "$upscope $end\n$enddefinitions $end\n";
        count_ = sim.net_count();
    }
    void change(Time t, int net, Level l) {
        at(t);
        f_ << "01xxzx"[static_cast<int>(l)] << id(net) << '\n'; // a settling value is not valid yet
    }
    bool has_analog() const { return !analog_.empty(); }
    // Writes the voltages that have moved by a millivolt or more.
    void sample(const Simulator &sim) {
        for (auto &[net, last] : analog_) {
            const double v = sim.net_voltage(net);
            if (std::isnan(v) ? std::isnan(last) : std::abs(v - last) < 1e-3)
                continue;
            last = v;
            at(sim.now());
            if (std::isnan(v))
                f_ << "rNaN " << id(count_ + net) << '\n';
            else
                f_ << 'r' << std::setprecision(6) << v << ' ' << id(count_ + net) << '\n';
        }
    }

  private:
    void at(Time t) {
        if (t != last_)
            f_ << '#' << (last_ = t) << '\n';
    }
    static std::string id(int n) {
        std::string s;
        do
            s += static_cast<char>('!' + n % 94);
        while (n /= 94);
        return s;
    }
    std::ofstream f_;
    Time last_ = -1;
    std::vector<std::pair<int, double>> analog_; // nets, and the voltage written last
    int count_ = 0;
};

// Looks at the voltages for the VCD file at a fixed pace.
class VcdSampler : public Module {
  public:
    VcdSampler(Vcd &vcd, const Simulator &sim, Time step) : vcd_(vcd), sim_(sim), step_(step) {}
    void start() override { schedule(0); }
    void on_event(std::uint32_t) override {
        vcd_.sample(sim_);
        schedule(step_);
    }

  private:
    Vcd &vcd_;
    const Simulator &sim_;
    Time step_;
};

struct Step {
    std::string kind, arg;
};

class Runner {
  public:
    Runner(Simulator &sim, double speed, Time timeout, const std::string &terminal)
        : sim_(sim), speed_(speed), timeout_(timeout) {
        if (!terminal.empty())
            terminal_ = module(terminal);
        for (int i = 0; i < sim.module_count(); i++)
            if (sim.module_name(i).starts_with("TERM") &&
                (terminal_ < 0 || (terminal.empty() && sim.module_name(i) < sim.module_name(terminal_))))
                terminal_ = i;
        sim.on_emit = [this](int module, std::string_view channel, std::span<const std::uint8_t> b) {
            if (module == shown_ && (channel == "light" || channel == "text" || channel == "frame"))
                shown_kind_ = channel;
            if (module == shown_ && (channel == "light" || channel == "text" || channel == "frame"))
                shown_bytes_.assign(b.begin(), b.end());
            if (channel != "tty" || module != terminal_)
                return;
            std::fwrite(b.data(), 1, b.size(), stdout);
            seen_.append(b.begin(), b.end());
            if (!wanted_.empty() && seen_.find(wanted_) != std::string::npos)
                sim_.stop();
        };
    }

    void run(const Step &s) {
        if (s.kind == "--run") {
            advance(parse_time(s.arg));
        } else if (s.kind == "--press") {
            auto eq = s.arg.find('=');
            if (eq == std::string::npos)
                throw UsageError("--press needs REF=TIME");
            int m = module(s.arg.substr(0, eq));
            const std::uint8_t down = 1, up = 0;
            sim_.input(m, "press", {&down, 1});
            advance(parse_time(s.arg.substr(eq + 1)));
            sim_.input(m, "press", {&up, 1});
        } else if (s.kind == "--send") {
            type(unescape(s.arg));
        } else if (s.kind == "--send-file") {
            std::ifstream f(s.arg, std::ios::binary);
            if (!f)
                throw UsageError("cannot read '" + s.arg + "'");
            std::string text;
            for (char c; f.get(c);)
                if (c != '\n' || !text.ends_with('\r'))
                    text += c == '\n' ? '\r' : c;
            type(text);
        } else if (s.kind == "--save") {
            const auto eq = s.arg.find('=');
            if (eq == std::string::npos)
                throw UsageError("--save needs REF=FILE");
            const auto memories = sim_.module(module(s.arg.substr(0, eq))).memories();
            if (memories.empty())
                throw UsageError("'" + s.arg.substr(0, eq) + "' has no memory");
            save_image(s.arg.substr(eq + 1), memories[0].bytes, false);
        } else if (s.kind == "--insert") {
            const auto eq = s.arg.find('=');
            if (eq == std::string::npos)
                throw UsageError("--insert needs REF=FILE");
            std::ifstream f(s.arg.substr(eq + 1), std::ios::binary);
            if (!f)
                throw UsageError("cannot read '" + s.arg.substr(eq + 1) + "'");
            const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
            sim_.input(module(s.arg.substr(0, eq)), "insert", bytes);
        } else if (s.kind == "--eject") {
            sim_.input(module(s.arg), "eject", {});
        } else if (s.kind == "--measure") {
            const auto eq = s.arg.rfind('=');
            if (eq == std::string::npos)
                throw UsageError("--measure needs NET=TIME");
            measure(s.arg.substr(0, eq), parse_time(s.arg.substr(eq + 1)));
        } else if (s.kind == "--set-live") {
            const auto dot = s.arg.find('.');
            if (dot == std::string::npos)
                throw UsageError("--set-live needs REF.PARAM=VALUE");
            const std::string text = s.arg.substr(dot + 1);
            if (text.starts_with("closed=")) { // switches are operated like buttons
                const std::uint8_t on = text == "closed=true" || text == "closed=1";
                sim_.input(module(s.arg.substr(0, dot)), "press", {&on, 1});
                return;
            }
            sim_.input(module(s.arg.substr(0, dot)), "set",
                       {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
        } else if (s.kind == "--look") {
            look(s.arg);
        } else if (s.kind == "--expect") {
            expect(unescape(s.arg));
        } else {
            live();
        }
    }

    double wall() const { return wall_; }

  private:
    using Clock = std::chrono::steady_clock;

    int module(const std::string &ref) const {
        int m = sim_.find_module(ref);
        if (m < 0)
            throw UsageError("no component '" + ref + "'");
        return m;
    }

    int terminal() const {
        if (terminal_ < 0)
            throw UsageError("the circuit has no terminal (TERM...)");
        return terminal_;
    }

    void type(const std::string &text) {
        sim_.input(terminal(), "tty", {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
    }

    // Runs in short slices, sleeping when ahead of the requested speed.
    void advance(Time length) {
        const Time end = sim_.now() + length, slice = 5 * kMs, sim0 = sim_.now();
        auto t0 = Clock::now();
        while (sim_.now() < end) {
            Time target = std::min(end, sim_.now() + slice);
            sim_.run_until(target);
            if (sim_.now() < target)
                break; // stopped by a match
            if (speed_ > 0) {
                std::fflush(stdout);
                std::this_thread::sleep_until(
                    t0 + std::chrono::nanoseconds(static_cast<std::int64_t>((sim_.now() - sim0) / 1000 / speed_)));
            }
        }
        wall_ += std::chrono::duration<double>(Clock::now() - t0).count();
    }

    void measure(const std::string &name, Time length) {
        const int net = sim_.find_net(name);
        if (net < 0)
            throw UsageError("no net '" + name + "'");
        constexpr int kSamples = 20000;
        std::vector<double> v;
        double sum = 0;
        for (int i = 0; i < kSamples; i++) {
            advance(length * (i + 1) / kSamples - length * i / kSamples);
            if (const double now = sim_.net_voltage(net); !std::isnan(now)) {
                v.push_back(now);
                sum += now;
            }
        }
        if (v.empty()) {
            std::printf("%s: open\n", name.c_str());
            return;
        }
        const auto [low, high] = std::minmax_element(v.begin(), v.end());
        std::printf("%s: %.4g to %.4g V, mean %.4g V", name.c_str(), *low, *high, sum / static_cast<double>(v.size()));
        const double a = *low + (*high - *low) * 0.35, b = *low + (*high - *low) * 0.65;
        int rises = 0;
        std::size_t first = 0, last = 0;
        bool below = false;
        for (std::size_t i = 0; i < v.size(); i++) {
            if (v[i] < a)
                below = true;
            if (v[i] > b && std::exchange(below, false)) {
                last = i;
                if (!rises++)
                    first = i;
            }
        }
        if (rises > 1 && *high - *low > 2e-3)
            std::printf(", %.4g Hz", (rises - 1) / (static_cast<double>(last - first) / kSamples *
                                                    static_cast<double>(length) / static_cast<double>(kSec)));
        std::printf("\n");
    }

    // The segments that are lit during 20 ms, digit by digit.
    void look(const std::string &ref) {
        shown_ = module(ref);
        sim_.input(shown_, "look", {});
        advance(20 * kMs);
        const std::uint8_t as_text[] = {'t'}; // where it can
        sim_.input(shown_, "look", as_text);
        advance(kNs);
        std::printf("%s:", ref.c_str());
        if (shown_kind_ == "text") {
            std::printf("\n%s", std::string(shown_bytes_.begin(), shown_bytes_.end()).c_str());
            return;
        }
        if (shown_kind_ == "frame") { // two rows of dots in each line
            const std::size_t columns = static_cast<unsigned char>(shown_bytes_[0]) | static_cast<unsigned char>(shown_bytes_[1]) << 8,
                              rows8 = static_cast<unsigned char>(shown_bytes_[2]),
                              rows16 = rows8 | static_cast<unsigned char>(shown_bytes_[3]) << 8; // in a screen of pixels
            const std::size_t size = shown_bytes_.size(),
                              rows = size == 6 + 3 * columns * rows16 || size == 6 + columns * rows16 ? rows16 : rows8;
            if (shown_bytes_.size() == 6 + 3 * columns * rows) { // colours: the upper dot as the text, the lower as the paper
                auto rgb = [&](std::size_t y, std::size_t x) {
                    const std::size_t i = 6 + 3 * (y * columns + x);
                    return std::to_string(static_cast<unsigned char>(shown_bytes_[i])) + ";" +
                           std::to_string(static_cast<unsigned char>(shown_bytes_[i + 1])) + ";" +
                           std::to_string(static_cast<unsigned char>(shown_bytes_[i + 2]));
                };
                for (std::size_t y = 0; y < rows; y += 2) {
                    std::printf("\n");
                    for (std::size_t x = 0; x < columns; x++)
                        std::printf("\x1b[38;2;%sm\x1b[48;2;%sm\u2580", rgb(y, x).c_str(), rgb(std::min(y + 1, rows - 1), x).c_str());
                    std::printf("\x1b[0m");
                }
                std::printf("\n");
                return;
            }
            for (std::size_t y = 0; y < rows; y += 2) {
                std::printf("\n");
                for (std::size_t x = 0; x < columns; x++) {
                    auto dark = [&](std::size_t r) { return r < rows && static_cast<unsigned char>(shown_bytes_[6 + r * columns + x]) > 127; };
                    std::printf("%s", dark(y) ? dark(y + 1) ? "\u2588" : "\u2580" : dark(y + 1) ? "\u2584" : " ");
                }
            }
            std::printf("\n");
            return;
        }
        if (shown_bytes_.size() % 8 != 0) { // lamps, such as red, green and blue of an RGB LED
            for (const auto b : shown_bytes_)
                std::printf(" %d", static_cast<unsigned char>(b));
            std::printf("\n");
            return;
        }
        for (std::size_t i = 0; i < shown_bytes_.size(); i++) {
            if (i % 8 == 0)
                std::printf(" ");
            std::printf("%c", shown_bytes_[i] ? "abcdefg."[i % 8] : '-');
        }
        std::printf("\n");
    }

    void expect(const std::string &text) {
        if (seen_.find(text) == std::string::npos) {
            wanted_ = text;
            advance(timeout_);
            wanted_.clear();
        }
        auto at = seen_.find(text);
        if (at == std::string::npos)
            throw std::runtime_error("expected text did not appear within " + format_time(timeout_) + ": " + text);
        seen_.erase(0, at + text.size());
    }

    void live() {
        terminal();
        RawConsole raw;
        std::fprintf(stderr, "[live; Ctrl-] quits]\r\n");
        if (speed_ <= 0)
            speed_ = 1;
        for (;;) {
            advance(5 * kMs);
            std::fflush(stdout);
            std::string text;
            if (!raw.read(text))
                return;
            if (text.empty())
                continue;
            auto quit = text.find('\x1d');
            type(text.substr(0, quit));
            if (quit != std::string::npos)
                return;
        }
    }

    Simulator &sim_;
    double speed_, wall_ = 0;
    Time timeout_;
    int terminal_ = -1, shown_ = -1;
    std::string shown_bytes_;
    std::string shown_kind_; // the channel they came from
    std::string seen_, wanted_;
};

void report(const std::vector<Warning> &list) {
    for (const Warning &w : list) {
        std::fprintf(stderr, "warning: %s: %s [%s]", w.source.c_str(), w.message.c_str(), w.code.c_str());
        if (w.measured || w.required)
            std::fprintf(stderr, " worst %s%s", format_time(w.measured).c_str(),
                         w.required ? (", needs " + format_time(w.required)).c_str() : "");
        if (w.count > 1 || w.first)
            std::fprintf(stderr, " (%llu times, first at %s)", static_cast<unsigned long long>(w.count),
                         format_time(w.first).c_str());
        std::fputc('\n', stderr);
    }
}

void save_as(Project &, const fs::path &, const Library &);

// Puts the schematic of a project on protoboards, as far as that is not done yet.
int board(const std::vector<std::string> &files) {
    if (files.size() != 2)
        throw UsageError("board needs a project to read and one to write");
    Library lib;
    lib.scan(program_folder() / "modules");
    SymbolStore store(lib);
    Project p;
    p.load(files[0]);
    define(store, p.insides);
    if (!p.has_sheet)
        throw std::runtime_error("this project has no schematic");
    p.board = with_missing_wires(p.schematic, with_missing_parts(p.schematic, p.board, store), store);
    p.has_board = true;
    save_as(p, files[1], lib);
    const Comparison c = compare(p.schematic, p.board, store);
    for (const Problem &x : c.problems)
        std::fprintf(stderr, "%s: %s\n", x.where.c_str(), x.text.c_str());
    std::fprintf(stderr, "%zu boards, %zu parts, %zu wires\n", p.board.boards.size(), p.board.parts.size(),
                 p.board.wires.size());
    return c.problems.empty() ? 0 : 1;
}

// Files of the project keep pointing at the same files from the new place.
void save_as(Project &p, const fs::path &file, const Library &lib) {
    const fs::path from = p.folder(), to = fs::absolute(file).parent_path();
    auto moved = [&](std::string &file) {
        if (!file.empty() && fs::path(file).is_relative())
            file = (from / file).lexically_normal().lexically_relative(to).string();
    };
    auto parts = [&](auto &list) {
        for (auto &part : list)
            for (auto &[name, value] : part.params)
                if (lib.modules().contains(part.module))
                    if (const ParamInfo *i = lib.info(part.module).find_param(name); i && i->file)
                        moved(value);
    };
    parts(p.schematic.parts);
    parts(p.board.parts);
    parts(p.pcb.parts);
    for (auto &[key, inside] : p.insides)
        parts(inside.sheet.parts);
    for (Build &b : p.builds) {
        moved(b.source);
        moved(b.output);
    }
    p.file = fs::absolute(file);
    p.save();
}

Library library() {
    Library lib;
    lib.scan(program_folder() / "modules");
    return lib;
}

// Puts the parts of the schematic that are missing on the printed circuit board, beside it.
int pcb(std::vector<std::string> files) {
    auto option = [&](const char *name) {
        const auto at = std::find(files.begin(), files.end(), name);
        const bool there = at != files.end();
        if (there)
            files.erase(at);
        return there;
    };
    const bool home = option("--home"), bare = option("--no-jumpers");
    int layers = 0;
    if (const auto at = std::find(files.begin(), files.end(), "--layers"); at != files.end()) {
        if (at + 1 == files.end() || (at[1] != "1" && at[1] != "2"))
            throw UsageError("--layers needs 1 or 2");
        layers = at[1][0] - '0';
        files.erase(at, at + 2);
    }
    if (files.size() != 2)
        throw UsageError("pcb needs a project to read and one to write");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(files[0]);
    define(store, p.insides);
    if (!p.has_sheet)
        throw std::runtime_error("this project has no schematic");
    p.pcb = p.has_pcb ? with_sheet(p.schematic, p.pcb, store) : pcb_from_sheet(p.schematic, store);
    p.has_pcb = true;
    if (home)
        set_home_rules(p.pcb.rules), p.pcb.teardrops = true;
    if (layers || bare)
        set_layers(p.pcb, store, layers ? layers : p.pcb.layers, !bare);
    save_as(p, files[1], lib);
    std::fprintf(stderr, "%zu parts on a board of %.1f x %.1f mm\n", p.pcb.parts.size(),
                 (p.pcb.outline.right - p.pcb.outline.left) / 100.0, (p.pcb.outline.bottom - p.pcb.outline.top) / 100.0);
    return 0;
}

// Computes every plot, on the sheet and inside subcircuits, and prints what they found.
int plots(const std::vector<std::string> &files) {
    if (files.empty() || files.size() > 2)
        throw UsageError("plot needs a project, and maybe one to write");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(files[0]);
    define(store, p.insides);
    int failed = 0, count = 0;
    auto sheet = [&](Schematic &s, const std::string &where) {
        if (s.plots.empty())
            return;
        const Netlist net = plot_netlist(s, p.insides, store);
        for (std::size_t i = 0; i < s.plots.size(); i++) {
            Plot &plot = s.plots[i];
            plot.result = compute_plot(plot, net, p.folder(), lib);
            const PlotResult &r = plot.result;
            count++;
            std::printf("%s plot %zu (%s):", where.c_str(), i + 1, plot.kind.c_str());
            if (!r.error.empty()) {
                failed++;
                std::printf(" error: %s\n", r.error.c_str());
                continue;
            }
            std::printf("\n");
            for (const auto &[name, value] : r.rows)
                std::printf("  %s: %s\n", name.c_str(), value.c_str());
            for (const Trace &t : r.traces)
                if (!t.right && !t.y.empty())
                    std::printf("  %s: %zu points, %s to %s\n", t.name.c_str(), t.y.size(), si_text(t.y.front(), r.y_unit).c_str(),
                                si_text(t.y.back(), r.y_unit).c_str());
            for (const std::string &m : r.marks)
                std::printf("  %s\n", m.c_str());
        }
    };
    sheet(p.schematic, "sheet");
    for (auto &[key, inside] : p.insides)
        sheet(inside.sheet, key);
    if (!count)
        std::printf("the project has no plots\n");
    if (files.size() == 2)
        save_as(p, files[1], lib);
    return failed ? 1 : 0;
}

// Lays the tracks that the board misses, and tells what is left and what the rules say.
int route(std::vector<std::string> files) {
    const auto at = std::find(files.begin(), files.end(), "--move-parts");
    const bool move = at != files.end();
    if (move)
        files.erase(at);
    double seconds = -1;
    for (std::size_t i = 0; i < files.size(); i++)
        if (files[i] == "--seconds" && i + 1 < files.size()) {
            seconds = std::stod(files[i + 1]);
            files.erase(files.begin() + static_cast<std::ptrdiff_t>(i), files.begin() + static_cast<std::ptrdiff_t>(i) + 2);
            break;
        }
    if (files.size() != 2)
        throw UsageError("route needs a project to read and one to write");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(files[0]);
    define(store, p.insides);
    if (!p.has_sheet)
        throw std::runtime_error("this project has no schematic");
    p.pcb = p.has_pcb ? with_sheet(p.schematic, p.pcb, store) : pcb_from_sheet(p.schematic, store);
    p.has_pcb = true;
    RouteControl control;
    control.seconds = seconds > 0 ? seconds : p.pcb.route_seconds;
    Routed r;
    if (move) {
        const RoomMade m = make_room(p.schematic, p.pcb, store, control);
        r = m.routed;
        std::fprintf(stderr, "moved %d parts: %zu connections were left before, tracks and vias count %.0f mm, were %.0f mm\n",
                     m.moved, m.left_before, m.after / 100, m.before / 100);
    } else {
        r = autoroute(p.schematic, p.pcb, store, control);
    }
    save_as(p, files[1], lib);
    std::fprintf(stderr, "routed %d connections, %zu left\n", r.made, r.failed.size());
    for (const Missing &m : r.failed)
        std::fprintf(stderr, "no way for net %s from %.2f, %.2f to %.2f, %.2f mm\n", m.net.c_str(), m.b.x / 100.0,
                     m.b.y / 100.0, m.a.x / 100.0, m.a.y / 100.0);
    const Netlist sheet = extract_netlist(p.schematic, store);
    for (const Problem &x : check_rules(p.pcb, store, &sheet))
        std::fprintf(stderr, "%s: %s\n", x.where.c_str(), x.text.c_str());
    return r.failed.empty() ? 0 : 1;
}

int arrange(std::vector<std::string> files) {
    double seconds = 20;
    bool grow = false;
    for (std::size_t i = 0; i < files.size(); i++)
        if (files[i] == "--grow") {
            grow = true;
            files.erase(files.begin() + static_cast<std::ptrdiff_t>(i--));
        } else if (files[i] == "--seconds" && i + 1 < files.size()) {
            seconds = std::stod(files[i + 1]);
            files.erase(files.begin() + static_cast<std::ptrdiff_t>(i), files.begin() + static_cast<std::ptrdiff_t>(i) + 2);
            i--;
        }
    if (files.size() != 2)
        throw UsageError("arrange needs a project to read and one to write");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(files[0]);
    define(store, p.insides);
    if (!p.has_sheet)
        throw std::runtime_error("this project has no schematic");
    // A project without a board has no outline drawn yet: the board becomes as big as the parts need.
    grow |= !p.has_pcb;
    p.pcb = p.has_pcb ? with_sheet(p.schematic, p.pcb, store) : pcb_from_sheet(p.schematic, store);
    p.has_pcb = true;
    const Arranged a = arrange_parts(p.schematic, p.pcb, store, seconds, 254, nullptr, !grow);
    save_as(p, files[1], lib);
    std::fprintf(stderr, "connections %.0f mm long, were %.0f mm%s\n", a.after, a.before, a.grown ? "; the board grew" : "");
    return 0;
}

int gerber(const std::vector<std::string> &args) {
    if (args.size() != 2)
        throw UsageError("gerber needs a project and a folder");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(args[0]);
    define(store, p.insides);
    if (!p.has_pcb)
        throw std::runtime_error("this project has no printed circuit board");
    const std::vector<Problem> problems = check_design(p, View::Pcb, store);
    for (const Problem &x : problems)
        std::fprintf(stderr, "%s: %s\n", x.where.c_str(), x.text.c_str());
    const Netlist sheet = p.has_sheet ? extract_netlist(p.schematic, store) : Netlist{};
    for (const std::string &f : write_fabrication(p.pcb, store, args[1], fs::path(args[0]).stem().string(),
                                                  p.has_sheet ? &sheet : nullptr))
        std::printf("%s\n", (fs::path(args[1]) / f).string().c_str());
    return problems.empty() ? 0 : 1;
}

int kicad(const std::vector<std::string> &args) {
    if (args.size() != 2)
        throw UsageError("kicad needs a project and a .kicad_pcb file");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(args[0]);
    define(store, p.insides);
    if (!p.has_pcb)
        throw std::runtime_error("this project has no printed circuit board");
    const Netlist sheet = p.has_sheet ? extract_netlist(p.schematic, store) : Netlist{};
    write_kicad_pcb(p.pcb, store, p.has_sheet ? &sheet : nullptr, args[1]);
    std::printf("%s\n", args[1].c_str());
    return 0;
}

int dsn(const std::vector<std::string> &args) {
    if (args.size() != 2)
        throw UsageError("dsn needs a project and a .dsn file");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(args[0]);
    define(store, p.insides);
    if (!p.has_pcb || !p.has_sheet)
        throw std::runtime_error("this project needs a schematic and a printed circuit board");
    write_dsn(p.pcb, store, extract_netlist(p.schematic, store), args[1]);
    std::printf("%s\n", args[1].c_str());
    return 0;
}

int ses(const std::vector<std::string> &args) {
    if (args.size() != 3)
        throw UsageError("ses needs a project, a .ses file and a project to write");
    const Library lib = library();
    SymbolStore store(lib);
    Project p;
    p.load(args[0]);
    define(store, p.insides);
    if (!p.has_pcb)
        throw std::runtime_error("this project has no printed circuit board");
    const int nets = read_ses(p.pcb, args[1]);
    save_as(p, args[2], lib);
    const Comparison c = compare(p.schematic, p.pcb, store);
    std::fprintf(stderr, "%d nets, %zu tracks, %zu vias; %zu connections missing, %zu problems\n", nets,
                 p.pcb.tracks.size(), p.pcb.vias.size(), c.missing.size(), c.problems.size());
    for (const Problem &x : c.problems)
        std::fprintf(stderr, "%s: %s\n", x.where.c_str(), x.text.c_str());
    const Netlist sheet = extract_netlist(p.schematic, store);
    for (const Problem &x : check_rules(p.pcb, store, &sheet))
        std::fprintf(stderr, "%s: %s\n", x.where.c_str(), x.text.c_str());
    return c.missing.empty() && c.problems.empty() ? 0 : 1;
}

// Makes the programs whose sources changed, and tells what the tools said about it.
bool make_programs(const Project &project, bool all) {
    for (const Built &b : run_builds(project.builds, project.folder(), all)) {
        if (b.ran)
            std::fprintf(stderr, "%s %s: %s\n%s", b.ok ? "made" : "error making", b.build->output.c_str(),
                         b.build->source.c_str(), b.ok ? "" : b.text.c_str());
        if (!b.ok && !b.ran)
            std::fprintf(stderr, "error: %s\n", b.text.c_str());
        if (!b.ok)
            return false;
    }
    return true;
}

int main_(std::vector<std::string> args) {
    if (args.size() == 1 && args[0] == "--version") {
        std::printf("Theseus " THESEUS_VERSION "\n");
        return 0;
    }
    if (args.empty() || (args[0] != "run" && args[0] != "list" && args[0] != "board" && args[0] != "build" &&
                         args[0] != "pcb" && args[0] != "gerber" && args[0] != "route" && args[0] != "arrange" && args[0] != "kicad" &&
                         args[0] != "dsn" && args[0] != "ses" && args[0] != "plot"))
        throw UsageError("");
    if (args[0] == "pcb")
        return pcb({args.begin() + 1, args.end()});
    if (args[0] == "route")
        return route({args.begin() + 1, args.end()});
    if (args[0] == "plot")
        return plots({args.begin() + 1, args.end()});
    if (args[0] == "arrange")
        return arrange({args.begin() + 1, args.end()});
    if (args[0] == "gerber")
        return gerber({args.begin() + 1, args.end()});
    if (args[0] == "dsn")
        return dsn({args.begin() + 1, args.end()});
    if (args[0] == "ses")
        return ses({args.begin() + 1, args.end()});
    if (args[0] == "kicad")
        return kicad({args.begin() + 1, args.end()});
    if (args[0] == "board")
        return board({args.begin() + 1, args.end()});
    if (args[0] == "build") {
        if (args.size() < 2 || args.size() > 3 || (args.size() == 3 && args[2] != "--all"))
            throw UsageError("build needs a project, and maybe --all");
        Project project;
        project.load(args[1]);
        return make_programs(project, args.size() == 3) ? 0 : 1;
    }
    fs::path modules = program_folder() / "modules";
    std::string circuit, vcd_file, terminal;
    Time vcd_step = kUs;
    Simulator::Options opt;
    Overrides overrides;
    bool on_board = false, on_pcb = false;
    double speed = 0;
    Time timeout = 10 * kSec;
    std::vector<Step> steps;

    for (std::size_t i = 1; i < args.size(); i++) {
        const std::string a = args[i];
        auto next = [&]() -> const std::string & {
            if (++i >= args.size())
                throw UsageError(a + " needs a value");
            return args[i];
        };
        if (a == "--modules") {
            modules = next();
        } else if (a == "--strict") {
            opt.strict = true;
        } else if (a == "--board") {
            on_board = true;
        } else if (a == "--pcb") {
            on_pcb = true;
        } else if (a == "--seed") {
            opt.seed = std::stoull(next());
        } else if (a == "--vcd") {
            vcd_file = next();
        } else if (a == "--vcd-step") {
            vcd_step = parse_time(next());
            if (vcd_step <= 0)
                throw UsageError("--vcd-step needs a time");
        } else if (a == "--speed") {
            speed = std::stod(next());
        } else if (a == "--timeout") {
            timeout = parse_time(next());
        } else if (a == "--terminal") {
            terminal = next();
        } else if (a == "--corner") {
            const std::string &c = next();
            if (c != "min" && c != "typ" && c != "max")
                throw UsageError("bad corner '" + c + "'");
            opt.corner = c == "min" ? Corner::Min : c == "max" ? Corner::Max : Corner::Typ;
        } else if (a == "--set") {
            const std::string &s = next();
            auto dot = s.find('.'), eq = s.find('=');
            if (dot == std::string::npos || eq == std::string::npos || eq < dot)
                throw UsageError("--set needs REF.PARAM=VALUE");
            overrides[s.substr(0, dot)][s.substr(dot + 1, eq - dot - 1)] = s.substr(eq + 1);
        } else if (a == "--live") {
            steps.push_back({a, ""});
        } else if (a == "--run" || a == "--press" || a == "--send" || a == "--send-file" || a == "--save" ||
                   a == "--insert" || a == "--eject" || a == "--expect" || a == "--measure" || a == "--look" || a == "--set-live") {
            steps.push_back({a, next()});
        } else if (a.starts_with("-") || !circuit.empty()) {
            throw UsageError("unexpected argument '" + a + "'");
        } else {
            circuit = a;
        }
    }

    Library lib;
    lib.scan(modules);
    if (args[0] == "list") {
        for (const auto &[name, m] : lib.modules())
            std::printf("%-18s %3zu pins  %s\n", name.c_str(), m.pins.size(), m.title.c_str());
        return 0;
    }
    if (circuit.empty())
        throw UsageError("no circuit given");

    Simulator sim(opt);
    if (fs::path(circuit).extension() == ".theseus") {
        Project project;
        project.load(circuit);
        if (!make_programs(project, false))
            return 1;
        if (on_board && !project.has_board)
            throw std::runtime_error("this project has no protoboard");
        if (on_pcb && !project.has_pcb)
            throw std::runtime_error("this project has no printed circuit board");
        SymbolStore store(lib);
        define(store, project.insides);
        const Netlist net = project.netlist(on_pcb                             ? View::Pcb
                                            : on_board || !project.has_sheet ? View::Board
                                                                             : View::Sheet,
                                            store);
        report(net.warnings);
        for (const std::string &ref : net.without_supply)
            throw std::runtime_error(ref + ": " + kNoSupply);
        report(load_circuit(net.circuit, project.folder(), lib, overrides, sim));
    } else {
        report(load_circuit(circuit, lib, overrides, sim));
    }
    std::unique_ptr<Vcd> vcd;
    if (!vcd_file.empty()) {
        vcd = std::make_unique<Vcd>(vcd_file, sim);
        sim.on_net = [&](int net, Level l) { vcd->change(sim.now(), net, l); };
        if (vcd->has_analog())
            sim.add_module("~vcd", std::make_unique<VcdSampler>(*vcd, sim, vcd_step), 0);
    }
    sim.start();

    int status = 0;
    Runner runner(sim, speed, timeout, terminal);
    try {
        for (const Step &s : steps)
            runner.run(s);
    } catch (const UsageError &) {
        throw;
    } catch (const std::exception &e) {
        std::fflush(stdout);
        std::fprintf(stderr, "\nerror: %s\n", e.what());
        status = 1;
    }
    std::fflush(stdout);
    std::fputs("\n", stderr);
    report(sim.warnings());
    double t = static_cast<double>(sim.now()) / kSec;
    if (runner.wall() > 0)
        std::fprintf(stderr, "simulated %s in %.2f s: %.2fx real time, %.1f M events/s\n", format_time(sim.now()).c_str(),
                     runner.wall(), t / runner.wall(), static_cast<double>(sim.events()) / runner.wall() / 1e6);
    return status;
}

} // namespace

int main(int argc, char **argv) {
    utf8_console();
    try {
        return main_({argv + 1, argv + argc});
    } catch (const UsageError &e) {
        if (*e.what())
            std::fprintf(stderr, "error: %s\n\n", e.what());
        std::fputs(kUsage, stderr);
        return 2;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
