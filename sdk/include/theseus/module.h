// Theseus module SDK. SPDX-License-Identifier: AGPL-3.0-or-later
//
// A native module is a shared library that implements theseus::Module and exports one
// descriptor with THESEUS_MODULE. See docs/module-api.md for the rules behind this header.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace theseus {

inline constexpr int kApiVersion = 1;

// ---------------------------------------------------------------- time

using Time = std::int64_t; // picoseconds
inline constexpr Time kPs = 1;
inline constexpr Time kNs = 1'000;
inline constexpr Time kUs = 1'000'000;
inline constexpr Time kMs = 1'000'000'000;
inline constexpr Time kSec = 1'000'000'000'000;

constexpr Time ns(double v) { return static_cast<Time>(v * 1e3 + (v < 0 ? -0.5 : 0.5)); }

enum class Corner { Min, Typ, Max };

// A datasheet delay, in nanoseconds.
struct Delay {
    double min, typ, max;
    constexpr Time at(Corner c) const { return ns(c == Corner::Min ? min : c == Corner::Max ? max : typ); }
};

// ---------------------------------------------------------------- logic levels

// "Settling" levels carry the value the signal is heading to, but are not valid yet. A memory
// drives them between an address change and the end of its access time. Anything that samples
// one has violated a setup or access time.
enum class Level : std::uint8_t { Low = 0, High = 1, SettlingLow = 2, SettlingHigh = 3, Z = 4, X = 5 };
enum class Strength : std::uint8_t { Weak, Strong, Supply };

constexpr Level level(bool v) { return v ? Level::High : Level::Low; }
constexpr Level settling(bool v) { return v ? Level::SettlingHigh : Level::SettlingLow; }
constexpr bool is_valid(Level l) { return l == Level::Low || l == Level::High; }
constexpr bool is_settling(Level l) { return l == Level::SettlingLow || l == Level::SettlingHigh; }
constexpr bool is_low(Level l) { return l == Level::Low || l == Level::SettlingLow; }
constexpr bool is_high(Level l) { return l == Level::High || l == Level::SettlingHigh; }

// Up to 64 levels side by side, one bit of each word per level, so a bus is handled at once.
// Z and X also set `val`: an undriven or unknown input reads as 1, like a TTL input.
struct Levels {
    std::uint64_t val = 0, settle = 0, z = 0, x = 0;

    static constexpr Levels of(Level l) {
        auto all = [](bool b) { return b ? ~std::uint64_t(0) : 0; };
        return {all(l != Level::Low && l != Level::SettlingLow), all(is_settling(l)), all(l == Level::Z),
                all(l == Level::X)};
    }
    static const Levels &from(Level l); // the same, from a table
    constexpr Level at(int bit) const {
        if (z >> bit & 1)
            return Level::Z;
        if (x >> bit & 1)
            return Level::X;
        return static_cast<Level>((val >> bit & 1) | (settle >> bit & 1) << 1);
    }
    constexpr std::uint64_t invalid() const { return settle | z | x; }
};

inline constexpr Levels kLevels[] = {Levels::of(Level::Low),          Levels::of(Level::High),
                                     Levels::of(Level::SettlingLow),  Levels::of(Level::SettlingHigh),
                                     Levels::of(Level::Z),            Levels::of(Level::X)};
inline const Levels &Levels::from(Level l) { return kLevels[static_cast<int>(l)]; }

// Nets that usually change together share one of these.
struct NetGroup {
    Levels now;
    Time last_change = 0;      // newest of changed_at
    Time *changed_at = nullptr; // by bit
};

// Where a pin reads its level. The next `run` pins, this one included, use consecutive bits.
struct PinRef {
    const NetGroup *group;
    std::uint8_t bit, run;
};

// For 64 pins of a module: what it wants to know about, and what has just changed.
struct PinWatch {
    std::uint64_t changed = 0;
    std::uint64_t any = 0, rise = 0, fall = 0;
    std::uint64_t attached = 0; // pins whose nets already know this module
};

constexpr std::uint64_t low_bits(int n) { return n >= 64 ? ~std::uint64_t(0) : (std::uint64_t(1) << n) - 1; }

enum class Edge : std::uint8_t { None = 0, Rise = 1, Fall = 2, Both = 3 }; // Both = any change

// Inertial: a new value cancels everything pending on the pin, so pulses shorter than the
// delay vanish, as in a gate. Transport: earlier pending changes still happen.
enum class DelayMode : std::uint8_t { Inertial, Transport };

// ---------------------------------------------------------------- parameters

// Reads "4700", "4.7k", "4k7" or "100n". "m" is milli, "M" and "Meg" are mega.
inline bool parse_number(const std::string &s, double &out) {
    static const std::pair<const char *, double> kScales[] = {{"", 1},     {"p", 1e-12}, {"n", 1e-9}, {"u", 1e-6},
                                                              {"µ", 1e-6}, {"m", 1e-3},  {"k", 1e3},  {"K", 1e3},
                                                              {"R", 1},    {"M", 1e6},   {"Meg", 1e6}, {"G", 1e9}};
    std::size_t used = 0;
    double v = 0;
    try {
        v = std::stod(s, &used);
    } catch (const std::exception &) {
        return false;
    }
    std::string scale = s.substr(used), digits;
    while (!scale.empty() && scale.back() >= '0' && scale.back() <= '9') { // the 7 of 4k7
        digits.insert(digits.begin(), scale.back());
        scale.pop_back();
    }
    if (!digits.empty()) {
        if (scale.empty() || s.find('.') != std::string::npos)
            return false;
        v += (s[0] == '-' ? -1 : 1) * std::stod("0." + digits);
    }
    if (!(v > -1e15 && v < 1e15)) // "nan" and "inf" are no values either
        return false;
    for (const auto &[name, factor] : kScales)
        if (scale == name) {
            out = v * factor;
            return true;
        }
    return false;
}

class Params {
  public:
    std::map<std::string, std::string> values;

    bool has(const std::string &k) const { return values.contains(k); }
    std::string str(const std::string &k, std::string def = {}) const {
        auto it = values.find(k);
        return it == values.end() ? def : it->second;
    }
    double num(const std::string &k, double def) const {
        auto it = values.find(k);
        double v = def;
        if (it != values.end() && !parse_number(it->second, v))
            throw std::runtime_error("parameter '" + k + "': '" + it->second + "' is not a number");
        return v;
    }
    bool flag(const std::string &k, bool def) const {
        auto it = values.find(k);
        return it == values.end() ? def : (it->second == "true" || it->second == "1");
    }
};

// ---------------------------------------------------------------- host services

class Module;

// The byte of a memory that a CPU sees at its data pins. It stays the same byte only as long as `version` does:
// after that `byte` must not be used any more.
struct StoredByte {
    const std::uint8_t *byte = nullptr; // null: not a plain memory, or not only one
    const std::uint64_t *version = nullptr;
};

// Implemented by the simulator. Modules use the wrappers in Module instead.
class Host {
  public:
    virtual void drive(Module &m, int first_pin, int count, const Levels &levels, Strength s, Time delay,
                       DelayMode mode) = 0;
    virtual void schedule(Module &m, Time delay, std::uint32_t tag) = 0;
    virtual void attach(Module &m, int first_pin, int count) = 0; // before the first sensitive()
    virtual void detach(Module &m, int first_pin, int count) = 0;
    virtual void warn(Module &m, const char *code, const char *message, Time measured, Time required) = 0;
    virtual void emit(Module &m, std::string_view channel, std::span<const std::uint8_t> bytes) = 0;
    virtual double voltage(Module &m, int pin) = 0;
    virtual void watch_voltage(Module &m, int pin, bool on) = 0;
    virtual bool is_analog(Module &m, int pin) = 0;
    virtual StoredByte stored_byte(Module &m, int first_data_pin, bool writing) = 0;
    virtual Level others(Module &m, int pin, Strength &strength) = 0;

  protected:
    ~Host() = default;
};

// ---------------------------------------------------------------- inspection

struct MemoryView {
    std::string name;
    std::span<std::uint8_t> bytes;
    bool writable = true;
    bool nonvolatile = false; // survives when the supply is switched off
};

struct RegisterView {
    std::string name;
    std::uint64_t value;
    int bits;
};

// One instruction in text, as its assembler would write it.
struct Instruction {
    std::string text;  // empty if the bytes are not known
    int length = 1;    // in units of the code space: bytes, or words for a PIC
    bool over = false; // a call, or an instruction that repeats itself: Step over runs until the one after it
};

// The instruction, marked for Step over when its name (the text before a space, tab or dot) is one of these.
inline Instruction stepped_over(Instruction i, std::initializer_list<std::string_view> names) {
    const std::string_view name = std::string_view(i.text).substr(0, i.text.find_first_of(" \t."));
    i.over = std::find(names.begin(), names.end(), name) != names.end();
    return i;
}

// The chip stops before its next instruction when an instruction reads or writes an address from `first` to
// `last` of one of its address spaces, an index into CpuDebug::spaces().
struct Watchpoint {
    int space = 0;
    std::uint64_t first = 0, last = 0;
    bool read = false, write = true;
};

// The access that stopped the chip at a watchpoint.
struct WatchHit {
    int space = 0;
    std::uint64_t address = 0;
    bool write = false;
    std::int64_t value = -1; // read or written; -1 if not known yet, as on a bus that answers later
};

// Optional interface for programmable chips. It says nothing about the instruction set, so a
// Z80, a 68000, an AVR and an ARM all fit behind it.
class CpuDebug {
  public:
    virtual ~CpuDebug() = default;
    virtual std::vector<RegisterView> registers() const = 0;
    virtual std::uint64_t pc() const = 0;           // address of the current instruction
    virtual std::uint64_t instructions() const = 0; // completed instructions, for stepping

    // The program as the chip sees it: a word of its code space, or -1 where it cannot know it. A CPU with
    // its program outside remembers what it has read from the bus, so what has run can be shown.
    virtual std::int64_t code(std::uint64_t address) const { (void)address; return -1; }
    virtual std::uint64_t code_size() const { return 0x10000; }
    virtual int code_digits() const { return 2; } // hexadecimal digits of one word of code
    virtual Instruction disassemble(std::uint64_t address) const { (void)address; return {}; }

    // Breakpoints and steps. The debugger sets them between two runs of the simulator. When the chip begins an
    // instruction it calls starting(), which calls `halt` when the debugger wants to look; the simulator stops
    // after the current event, so the instruction must do its work in a later one. A chip that does the whole
    // instruction at once calls stop_before() instead, with the count of the instructions before this one: when
    // that says yes, the chip leaves the instruction for its next clock, as if it had not begun, and then
    // stop_before() lets it pass.
    std::vector<std::uint64_t> breakpoints;
    std::uint64_t stop_after = ~std::uint64_t(0); // halt when instructions() reaches this
    std::function<void()> halt;
    void watch(bool on) { watching_ = on; }

    // Watchpoints. A chip that has them names its address spaces, such as {"memory", "I/O"}, and calls
    // touching() for each byte or word an instruction reads or writes; fetching the instructions themselves does
    // not count. `hit` tells the debugger which access stopped it.
    virtual std::vector<std::string> spaces() const { return {}; }
    std::vector<Watchpoint> watchpoints;
    std::optional<WatchHit> hit;

  protected:
    void starting(std::uint64_t address, std::uint64_t count) { (void)stops(address, count); }
    bool stop_before(std::uint64_t address, std::uint64_t count) {
        if (passing_) {
            passing_ = false;
            return false;
        }
        passing_ = stops(address, count);
        return passing_;
    }
    void touching(int space, std::uint64_t address, int size, bool write, std::int64_t value) {
        if (!watching_ || hit_now_)
            return;
        for (const Watchpoint &w : watchpoints)
            if (w.space == space && (write ? w.write : w.read) && address <= w.last &&
                address + std::uint64_t(size) > w.first) {
                hit = WatchHit{space, address, write, value};
                hit_now_ = true; // the instruction finishes first
                return;
            }
    }

  private:
    bool stops(std::uint64_t address, std::uint64_t count) {
        if (!watching_ || !halt)
            return false;
        if (hit_now_) {
            hit_now_ = false;
        } else if (count >= stop_after ||
                   std::find(breakpoints.begin(), breakpoints.end(), address) != breakpoints.end()) {
            hit.reset(); // not a watchpoint this time
        } else {
            return false;
        }
        halt();
        return true;
    }
    bool watching_ = false; // costs one test per instruction, and one per access, when off
    bool hit_now_ = false, passing_ = false;
};

// ---------------------------------------------------------------- module

class Module {
  public:
    Module() = default;
    Module(const Module &) = delete;
    Module &operator=(const Module &) = delete;
    virtual ~Module() = default;

    // Power has just been applied. Set sensitivities and initial outputs here.
    virtual void start() = 0;
    // One or more sensitive pins changed. Called once per instant, after every simultaneous
    // change has been applied, so a whole bus arrives as a single call.
    virtual void on_change() {}
    virtual void on_event(std::uint32_t tag) { (void)tag; }
    // A watched voltage has moved. Between two calls it moves in a straight line.
    virtual void on_voltage() {}
    // Bytes from the user interface: typed characters, a button, a knob.
    virtual void on_input(std::string_view channel, std::span<const std::uint8_t> bytes) {
        (void)channel;
        (void)bytes;
    }

    virtual std::vector<MemoryView> memories() { return {}; }
    virtual CpuDebug *debug() { return nullptr; }

    // Filled in by the simulator before start().
    struct Link {
        Host *host = nullptr;
        const PinRef *pins = nullptr;
        PinWatch *watch = nullptr;
        const Time *now = nullptr;
        Corner corner = Corner::Typ;
        bool strict = false;
        std::uint64_t seed = 0;
        void *owner = nullptr;
    } link;

  protected:
    Time now() const { return *link.now; }
    Corner corner() const { return link.corner; }

    Level in(int pin) const { return link.pins[pin].group->now.at(link.pins[pin].bit); }
    Time changed_at(int pin) const { return link.pins[pin].group->changed_at[link.pins[pin].bit]; }
    bool changed(int pin) const { return link.watch[pin >> 6].changed >> (pin & 63) & 1; }
    // Digital reading of an input. `floating` is what an undriven input looks like inside.
    bool bit(int pin, bool floating = true) const {
        const PinRef &p = link.pins[pin];
        const Levels &l = p.group->now;
        return (l.val >> p.bit & 1) && (floating || !((l.z | l.x) >> p.bit & 1));
    }

    // Calls f(group, first bit, width, position) for each stretch of consecutive bits.
    template <class F> void each_run(int first, int count, F f) const {
        for (int done = 0; done < count;) {
            const PinRef &p = link.pins[first + done];
            int n = p.run < count - done ? p.run : count - done;
            f(*p.group, p.bit, n, done);
            done += n;
        }
    }
    std::uint64_t bus(int first, int count) const {
        std::uint64_t v = 0;
        each_run(first, count, [&](const NetGroup &g, int bit, int n, int at) {
            v |= (g.now.val >> bit & low_bits(n)) << at;
        });
        return v;
    }
    bool bus_known(int first, int count) const {
        std::uint64_t bad = 0;
        each_run(first, count, [&](const NetGroup &g, int bit, int n, int) {
            bad |= (g.now.z | g.now.x) >> bit & low_bits(n);
        });
        return !bad;
    }
    // When any of these pins changed last.
    Time newest_change(int first, int count) const {
        Time t = 0;
        each_run(first, count, [&](const NetGroup &g, int bit, int n, int) {
            if (g.last_change > t)
                for (int i = bit; i < bit + n; i++)
                    t = g.changed_at[i] > t ? g.changed_at[i] : t;
        });
        return t;
    }
    // Reads a bus the way a latch does, reporting undefined or late data.
    std::uint64_t sample(int first, int count, Time setup, const char *code, const char *message) {
        std::uint64_t v = 0, bad = 0;
        bool recent = false;
        each_run(first, count, [&](const NetGroup &g, int bit, int n, int at) {
            v |= (g.now.val >> bit & low_bits(n)) << at;
            bad |= g.now.invalid() >> bit & low_bits(n);
            recent |= now() - g.last_change < setup;
        });
        if (bad || recent) {
            Time stable = bad ? 0 : now() - newest_change(first, count);
            if (bad || stable < setup) {
                warn(code, message, stable, setup);
                if (link.strict)
                    v ^= random() & low_bits(count);
            }
        }
        return v;
    }

    void drive(int pin, Level l, Time delay, Strength s = Strength::Strong, DelayMode m = DelayMode::Inertial) {
        link.host->drive(*this, pin, 1, Levels::from(l), s, delay, m);
    }
    void drive(int pin, bool v, Time delay) { drive(pin, level(v), delay); }
    void drive_bus(int first, int count, std::uint64_t value, Time delay, bool valid = true,
                   DelayMode m = DelayMode::Transport) {
        link.host->drive(*this, first, count, {value, valid ? 0 : ~std::uint64_t(0), 0, 0}, Strength::Strong, delay,
                         m);
    }
    void fill_bus(int first, int count, Level value, Time delay, DelayMode m = DelayMode::Transport) {
        link.host->drive(*this, first, count, Levels::from(value), Strength::Strong, delay, m);
    }

    void schedule(Time delay, std::uint32_t tag = 0) { link.host->schedule(*this, delay, tag); }
    // Cheap: switch pins off whenever their changes cannot matter.
    void sensitive(int pin, Edge e = Edge::Both) { sensitive(pin, 1, e); }
    void sensitive(int first, int count, Edge e) {
        while (count > 0) {
            PinWatch &w = link.watch[first >> 6];
            int shift = first & 63, n = count < 64 - shift ? count : 64 - shift;
            std::uint64_t mask = low_bits(n) << shift;
            if (e != Edge::None && (w.attached & mask) != mask)
                link.host->attach(*this, first, n);
            w.any = e == Edge::Both ? w.any | mask : w.any & ~mask;
            w.rise = e == Edge::Rise ? w.rise | mask : w.rise & ~mask;
            w.fall = e == Edge::Fall ? w.fall | mask : w.fall & ~mask;
            first += n;
            count -= n;
        }
    }

    // Stops listening to pins altogether, so that the simulator may take shortcuts with their nets
    // again. Slower than sensitive(None), and allowed only in on_event() and on_input(). `first` and
    // `count` must cover all pins that were ever made sensitive together.
    void release(int first, int count) {
        sensitive(first, count, Edge::None);
        link.host->detach(*this, first, count);
    }

    // Repeated warnings with the same code are counted, not repeated. `code` must be a literal.
    void warn(const char *code, const char *message, Time measured = 0, Time required = 0) {
        link.host->warn(*this, code, message, measured, required);
    }
    void require(Time measured, Time minimum, const char *code, const char *message) {
        if (measured < minimum)
            warn(code, message, measured, minimum);
    }
    void emit(std::string_view channel, std::span<const std::uint8_t> bytes) {
        link.host->emit(*this, channel, bytes);
    }
    // In volts from the ground of the circuit. A digital net has the voltage that its driver gives
    // for the level; an undriven one is not a number.
    double voltage(int pin) const { return link.host->voltage(const_cast<Module &>(*this), pin); }
    void watch_voltage(int pin, bool on) { link.host->watch_voltage(*this, pin, on); }
    // Whether the net of this pin is solved as an analog circuit.
    bool is_analog(int pin) const { return link.host->is_analog(const_cast<Module &>(*this), pin); }

    // For a CPU that may read its memory without the pins. During a read, the byte of the memory that drives the
    // eight data pins from `first`; while `writing`, the byte of the memory that listens to them.
    StoredByte stored_byte(int first, bool writing) { return link.host->stored_byte(*this, first, writing); }

    // The level of the net of a pin as the other drivers alone make it, without this module's, and the strength
    // of the strongest of them; Weak when none drives it.
    Level others(int pin, Strength &strength) const {
        return link.host->others(const_cast<Module &>(*this), pin, strength);
    }

    // Reproducible noise for power-up contents and strict mode (splitmix64).
    std::uint64_t random() {
        std::uint64_t z = (link.seed += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
};

struct ModuleDescriptor {
    int api_version;
    const char *name;
    const char *const *pins; // index order; checked against module.json
    int pin_count;
    Module *(*create)(const Params &);
};

} // namespace theseus

#ifdef _WIN32
#define THESEUS_EXPORT __declspec(dllexport)
#else
#define THESEUS_EXPORT __attribute__((visibility("default")))
#endif

#define THESEUS_MODULE(NAME, TYPE, PINS)                                                                          \
    extern "C" THESEUS_EXPORT const theseus::ModuleDescriptor *theseus_module() {                                 \
        static const theseus::ModuleDescriptor d{theseus::kApiVersion, NAME, PINS,                                \
                                                 static_cast<int>(std::size(PINS)),                              \
                                                 [](const theseus::Params &p) -> theseus::Module * {             \
                                                     return new TYPE(p);                                         \
                                                 }};                                                              \
        return &d;                                                                                                \
    }
