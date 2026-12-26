// GAL16V8: a programmable AND array with eight output logic macrocells, from a JEDEC file.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the data sheets of the GAL16V8 and the layout of its JEDEC file: 2194 fuses. Fuses 0 to 2047 are the
// AND array, 64 rows of 32 columns; each input has two columns, true and inverted, and a row is the AND of the
// columns whose fuse is 0. Rows 0 to 7 belong to the macrocell of pin 19, rows 56 to 63 to that of pin 12.
// Then come the eight XOR bits, the 64 bits of the signature, the eight AC1 bits (both from pin 19 to pin 12),
// the 64 product term enables, SYN and AC0.
//
// SYN and AC0 choose the mode of the whole chip:
//   simple      each macrocell is an input (AC1 set) or an output of eight rows that is always on;
//   complex     each is an output of seven rows, the first row turning it on;
//   registered  pin 1 clocks the flip-flops and pin 11 low turns their outputs on; a macrocell with AC1 set is
//               an output of seven rows instead, its first row turning it on.
// The XOR bit set makes an output high when its rows are true. Which pin feeds which column also depends on
// the mode. A registered macrocell feeds its flip-flop back, even while its output is off; the others feed
// their pin back. Inputs that float read high, as the chip's pull-ups make them.
#include <algorithm>
#include <bitset>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>

#include "theseus/module.h"

using namespace theseus;

namespace {

// Pins 1 to 9, 11, and the macrocells of pins 19 down to 12.
enum Pin { I1 = 0, I10 = 9, IO1 = 10 };
const char *const kPins[] = {"I1/CLK", "I2",  "I3",  "I4",  "I5",  "I6",  "I7",  "I8", "I9",  "I10/OE", "IO1",
                             "IO2",    "IO3", "IO4", "IO5", "IO6", "IO7", "IO8", "VCC", "GND"};
static_assert(std::size(kPins) == 20);

constexpr int kFuses = 2194, kArray = 2048, kXor = 2048, kAc1 = 2120, kPtd = 2128, kSyn = 2192, kAc0 = 2193;
enum Mode { Simple, Complex, Registered };

// The column of each pin, by physical pin number 1 to 20; -1 for none.
constexpr int kColumns[3][21] = {
    {-1, 2, 0, 4, 8, 12, 16, 20, 24, 28, -1, 30, 26, 22, 18, -1, -1, 14, 10, 6, -1},
    {-1, 2, 0, 4, 8, 12, 16, 20, 24, 28, -1, 30, -1, 26, 22, 18, 14, 10, 6, -1, -1},
    {-1, -1, 0, 4, 8, 12, 16, 20, 24, 28, -1, -1, 30, 26, 22, 18, 14, 10, 6, 2, -1},
};

int index_of(int number) { // module pin of a physical pin
    return number <= 9 ? number - 1 : number == 11 ? I10 : IO1 + (19 - number);
}

// The fuses of a JEDEC file: the fields between asterisks, of which L (fuses from an address), F (the value of
// the fuses that L leaves out) and QF (how many) matter.
std::bitset<kFuses> read_jedec(const std::string &path) {
    std::ifstream f(path);
    if (!f)
        throw std::runtime_error("gal16v8: cannot open '" + path + "'");
    std::stringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();
    if (const auto stx = text.find('\x02'); stx != std::string::npos)
        text = text.substr(stx + 1);
    std::bitset<kFuses> fuses;
    bool any = false;
    std::size_t start = text.find('*'); // the first field is a comment
    while (start != std::string::npos) {
        const std::size_t end = text.find('*', start + 1);
        std::string field = text.substr(start + 1, end == std::string::npos ? std::string::npos : end - start - 1);
        start = end;
        field.erase(0, field.find_first_not_of(" \t\r\n"));
        if (field.starts_with("QF")) {
            if (std::stoi(field.substr(2)) != kFuses)
                throw std::runtime_error("gal16v8: '" + path + "' is not for a GAL16V8");
        } else if (field.starts_with("F")) {
            if (field.size() > 1 && field[1] == '1')
                fuses.set();
        } else if (field.starts_with("L")) {
            std::size_t i = 1;
            int at = 0;
            while (i < field.size() && std::isdigit(static_cast<unsigned char>(field[i])))
                at = at * 10 + (field[i++] - '0');
            for (; i < field.size(); i++) {
                if (field[i] != '0' && field[i] != '1')
                    continue;
                if (at >= kFuses)
                    throw std::runtime_error("gal16v8: '" + path + "' has more fuses than a GAL16V8");
                fuses[at++] = field[i] == '1';
                any = true;
            }
        }
    }
    if (!any)
        throw std::runtime_error("gal16v8: '" + path + "' has no fuses");
    return fuses;
}

struct Timing {
    int grade;
    double tpd, tco, tsu, ten; // propagation, clock to output, setup before the clock, enable
};
constexpr Timing kTiming[] = {{25, 25, 15, 20, 25}, {15, 15, 10, 12, 15}, {10, 10, 7, 7, 10}};

class Gal : public Module {
  public:
    explicit Gal(const Params &p) {
        const int grade = static_cast<int>(p.num("speed", 15));
        for (const Timing &t : kTiming)
            if (t.grade == grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("gal16v8: speed must be 25, 15 or 10");
        if (const std::string f = p.str("image"); !f.empty()) {
            fuses_ = read_jedec(f);
            programmed_ = true;
        }
        if (programmed_) {
            const bool syn = fuses_[kSyn], ac0 = fuses_[kAc0];
            if (syn && !ac0)
                mode_ = Simple;
            else if (syn)
                mode_ = Complex;
            else if (ac0)
                mode_ = Registered;
            else
                throw std::runtime_error("gal16v8: SYN and AC0 are both 0, which is no mode");
        }
        for (int r = 0; r < 64; r++) {
            used_[r] = fuses_[kPtd + r];
            for (int col = 0; col < 32; col++)
                need_[r] |= std::uint32_t(!fuses_[r * 32 + col]) << col;
        }
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (int i = 0; i < 8; i++)
            drive(IO1 + i, Level::Z, 0);
        if (!programmed_) {
            warn("blank", "no JEDEC file is given: the chip is blank and drives nothing");
            return;
        }
        for (int i = 0; i < IO1 + 8; i++)
            sensitive(i);
        if (mode_ == Registered)
            sensitive(I1, Edge::Rise);
        evaluate();
    }

    void on_change() override {
        if (!programmed_)
            return;
        if (mode_ == Registered && changed(I1) && bit(I1))
            clock();
        evaluate();
    }

  private:
    int olmc_pin(int k) const { return 19 - k; } // macrocell 0 is pin 19
    bool registered(int k) const { return mode_ == Registered && !fuses_[kAc1 + k]; }

    // The columns, from the pins and from the flip-flops.
    std::uint32_t columns() const {
        std::uint32_t c = 0;
        for (int number = 1; number <= 19; number++) {
            const int col = kColumns[mode_][number];
            if (col < 0)
                continue;
            const int pin = index_of(number);
            bool v = bit(pin);
            if (pin >= IO1 && registered(pin - IO1))
                v = q_[pin - IO1];
            c |= std::uint32_t(v ? 1 : 2) << col;
        }
        return c;
    }

    bool row(std::uint32_t c, int r) const { return used_[r] && !(need_[r] & ~c); }

    // The sum of rows `from` to 7 of a macrocell, and the output it makes.
    bool sum(std::uint32_t c, int k, int from) const {
        bool s = false;
        for (int r = from; r < 8 && !s; r++)
            s = row(c, 8 * k + r);
        return fuses_[kXor + k] ? s : !s;
    }

    void evaluate() {
        const std::uint32_t c = columns();
        for (int k = 0; k < 8; k++) {
            Level l = Level::Z;
            Time delay = ns(t_->tpd * k_);
            if (registered(k)) {
                l = bit(I10) ? Level::Z : level(q_[k]);
                delay = ns(t_->ten * k_);
            } else if (mode_ == Simple) {
                if (!fuses_[kAc1 + k])
                    l = level(sum(c, k, 0));
            } else if (row(c, 8 * k)) { // the first row turns the output on
                l = level(sum(c, k, 1));
            }
            set(k, l, delay);
        }
    }

    void clock() {
        const std::uint32_t c = columns();
        for (int number = 1; number <= 19; number++)
            if (kColumns[mode_][number] >= 0)
                require(now() - changed_at(index_of(number)), ns(t_->tsu), "setup",
                        "an input changed too close to the clock");
        for (int k = 0; k < 8; k++)
            if (registered(k))
                q_[k] = sum(c, k, 0);
        for (int k = 0; k < 8; k++)
            if (registered(k) && !bit(I10))
                set(k, level(q_[k]), ns(t_->tco * k_));
    }

    void set(int k, Level l, Time delay) {
        if (known_[k] && out_[k] == l)
            return;
        known_[k] = true;
        out_[k] = l;
        drive(IO1 + k, l, delay);
    }

    const Timing *t_ = nullptr;
    double k_ = 1;
    std::bitset<kFuses> fuses_;
    std::uint32_t need_[64] = {}; // by row: the columns whose fuse is intact, which it ANDs
    bool used_[64] = {};          // by row: its product term is enabled
    bool programmed_ = false;
    Mode mode_ = Simple;
    bool q_[8] = {true, true, true, true, true, true, true, true}; // the flip-flops reset at power-up: outputs high
    Level out_[8] = {};
    bool known_[8] = {};
};

} // namespace

THESEUS_MODULE("gal16v8", Gal, kPins)
