// 82C55A and 8255A programmable peripheral interface. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Behaviour and timing from the Toshiba TMP82C55A and TMP8255A datasheets (1989).
#include <algorithm>
#include <string>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { D0 = 0, A0 = 8, A1, CS, RD, WR, RESET, PA0 = 14, PB0 = 22, PC0 = 30, VCC = 38, GND };
const char *const kPins[] = {"D0",  "D1",  "D2",  "D3",  "D4",  "D5",    "D6",  "D7",  "A0",  "A1",
                             "CS",  "RD",  "WR",  "RESET", "PA0", "PA1", "PA2", "PA3", "PA4", "PA5",
                             "PA6", "PA7", "PB0", "PB1", "PB2", "PB3",   "PB4", "PB5", "PB6", "PB7",
                             "PC0", "PC1", "PC2", "PC3", "PC4", "PC5",   "PC6", "PC7", "VCC", "GND"};

struct Timing {
    const char *grade;
    double read, off, read_pulse, write_pulse, obf_low, strobe;
};
constexpr Timing kCmos[] = {{"2", 140, 40, 160, 120, 300, 350}, {"10", 100, 40, 150, 120, 300, 350}};
constexpr Timing kNmos = {"5", 200, 100, 300, 300, 650, 500};

class Ppi : public Module {
  public:
    explicit Ppi(const Params &p) {
        const std::string grade = p.str("grade", "2");
        if (p.str("variant", "cmos") == "nmos")
            t_ = kNmos;
        else
            t_ = kCmos[grade == "10"];
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (int pin : {RD, WR, CS, RESET})
            sensitive(pin);
        // Without a reset the chip may wake up in any mode; real ones nearly always come up as inputs.
        reset();
    }

    void on_change() override {
        if (changed(RESET) && bit(RESET))
            reset();
        if (bit(RESET))
            return;
        const bool write = !bit(CS) && !bit(WR), read = !bit(CS) && !bit(RD) && !write;
        if (write && !writing_)
            write_start_ = now();
        if (!write && writing_) {
            require(now() - write_start_, ns(t_.write_pulse), "write-pulse", "write pulse is too short");
            const auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(100), "write-setup", "data was not stable before the end of the write"));
            store(static_cast<int>(bus(A0, 2)), v);
        }
        writing_ = write;
        if (read != reading_) {
            reading_ = read;
            const int address = static_cast<int>(bus(A0, 2));
            if (read) {
                address_ = address;
                read_start_ = now();
                sensitive(PA0, 24, Edge::Both); // inputs without a latch are seen during the whole read
            } else {
                listen_to_handshake();
                fill_bus(D0, 8, Level::Z, ns(t_.off * k_));
            }
            for (Group *g : {&a_, &b_}) // reading the port is the answer to its interrupt
                if (address_ == g->address && g->strobed_in()) {
                    if (read)
                        g->answered = true;
                    else
                        g->full = g->answered = false;
                }
        }
        for (Group *g : {&a_, &b_})
            handshake(*g);
        show_c(300);
        if (reading_)
            output();
    }

  private:
    struct Group {
        int address, data;        // of its eight-bit port
        int strobe, full_flag;    // port C bits of an input: STB, IBF
        int acknowledge, empty;   // and of an output: ACK, OBF
        int interrupt;            // INTR
        int mode = 0;
        bool input = true;
        std::uint8_t out = 0, in = 0;
        bool full = false;        // IBF
        bool waiting = false;     // data is in the output latch: OBF low
        bool answered = false;    // an interrupt of the input has been served
        bool enable_in = false, enable_out = false; // INTE
        bool strobe_low = false, acknowledge_low = false;
        Time strobe_fell = 0;

        bool strobed_in() const { return mode == 2 || (mode == 1 && input); }
        bool strobed_out() const { return mode == 2 || (mode == 1 && !input); }
    };

    void reset() {
        set_mode(0x9b);
        if (reading_)
            fill_bus(D0, 8, Level::Z, ns(t_.off * k_));
        reading_ = writing_ = false;
    }

    void set_mode(std::uint8_t v) {
        a_ = {0, PA0, 4, 5, 6, 7, 3};
        b_ = {1, PB0, 2, 1, 2, 1, 0};
        a_.mode = v & 0x40 ? 2 : v >> 5 & 1;
        b_.mode = v >> 2 & 1;
        a_.input = v & 0x10;
        b_.input = v & 0x02;
        upper_in_ = v & 0x08;
        lower_in_ = v & 0x01;
        c_out_ = 0; // a new mode clears all latches
        for (Group *g : {&a_, &b_}) {
            g->strobe_low = g->strobed_in() && !bit(PC0 + g->strobe);
            g->acknowledge_low = g->strobed_out() && !bit(PC0 + g->acknowledge);
            show_port(*g, 350);
        }
        for (int i = 0; i < 8; i++)
            shown_[i] = Level::X; // unlike anything that is driven
        listen_to_handshake();
        show_c(350);
    }

    void listen_to_handshake() {
        sensitive(PA0, 24, Edge::None);
        for (const Group *g : {&a_, &b_}) {
            if (g->strobed_in())
                sensitive(PC0 + g->strobe);
            if (g->strobed_out())
                sensitive(PC0 + g->acknowledge);
        }
    }

    // ---- what the bits of port C are
    // Returns the group whose handshake uses this bit.
    const Group *owner(int i) const {
        for (const Group *g : {&a_, &b_})
            if ((g->mode && i == g->interrupt) || (g->strobed_in() && (i == g->strobe || i == g->full_flag)) ||
                (g->strobed_out() && (i == g->acknowledge || i == g->empty)))
                return g;
        return nullptr;
    }
    bool interrupts(const Group &g) const {
        return (g.strobed_in() && g.full && !g.strobe_low && !g.answered && g.enable_in) ||
               (g.strobed_out() && !g.waiting && !g.acknowledge_low && g.enable_out);
    }
    Level c_level(int i) const {
        if (const Group *g = owner(i)) {
            if (i == g->interrupt)
                return level(interrupts(*g));
            if (g->strobed_in() && i == g->full_flag)
                return level(g->full);
            if (g->strobed_out() && i == g->empty)
                return level(!g->waiting);
            return Level::Z; // STB and ACK
        }
        return (i < 4 ? lower_in_ : upper_in_) ? Level::Z : level(c_out_ >> i & 1);
    }
    void show_c(double delay) {
        for (int i = 0; i < 8; i++)
            if (const Level l = c_level(i); l != shown_[i]) {
                shown_[i] = l;
                drive(PC0 + i, l, ns(delay * k_));
            }
    }
    // Reading port C gives the state of the handshake; the place of its inputs shows INTE.
    std::uint8_t read_c() const {
        std::uint8_t v = 0;
        for (int i = 0; i < 8; i++) {
            const Group *g = owner(i);
            bool b;
            if (g && g->strobed_in() && i == g->strobe)
                b = g->enable_in;
            else if (g && g->strobed_out() && i == g->acknowledge)
                b = g->enable_out;
            else
                b = c_level(i) == Level::Z ? bit(PC0 + i) : c_level(i) == Level::High;
            v |= static_cast<std::uint8_t>(b << i);
        }
        return v;
    }

    // ---- ports
    void show_port(const Group &g, double delay) {
        const bool out = g.mode == 2 ? g.acknowledge_low : !g.input;
        if (out)
            drive_bus(g.data, 8, g.out, ns(delay * k_));
        else
            fill_bus(g.data, 8, Level::Z, ns(250 * k_));
    }

    void handshake(Group &g) {
        if (g.strobed_in() && changed(PC0 + g.strobe)) {
            const bool low = !bit(PC0 + g.strobe);
            if (low && !g.strobe_low) {
                g.strobe_fell = now();
                g.full = true;
                g.answered = false;
            } else if (!low && g.strobe_low) {
                require(now() - g.strobe_fell, ns(t_.strobe), "strobe-width", "the STB pulse was too short");
                g.in = static_cast<std::uint8_t>(sample(g.data, 8, 0, "port-setup", "port data was undefined when STB ended"));
            }
            g.strobe_low = low;
        }
        if (g.strobed_out() && changed(PC0 + g.acknowledge)) {
            const bool low = !bit(PC0 + g.acknowledge);
            if (low && !g.acknowledge_low)
                g.waiting = false;
            g.acknowledge_low = low;
            if (g.mode == 2)
                show_port(g, 300);
        }
    }

    void store(int address, std::uint8_t v) {
        if (address < 2) {
            Group &g = address ? b_ : a_;
            g.out = v;
            if (g.strobed_out())
                g.waiting = true;
            if (g.mode != 2 && !g.input)
                show_port(g, 350);
        } else if (address == 2) {
            c_out_ = v;
        } else if (v & 0x80) {
            set_mode(v);
        } else { // one bit of port C
            const int i = v >> 1 & 7;
            const bool on = v & 1;
            Group *g = const_cast<Group *>(owner(i));
            if (g && g->strobed_in() && i == g->strobe)
                g->enable_in = on;
            else if (g && g->strobed_out() && i == g->acknowledge)
                g->enable_out = on;
            else
                c_out_ = static_cast<std::uint8_t>((c_out_ & ~(1 << i)) | on << i);
        }
    }

    void output() {
        std::uint8_t v = 0xff;
        if (address_ < 2) {
            const Group &g = address_ ? b_ : a_;
            v = g.strobed_in() ? g.in : g.input ? static_cast<std::uint8_t>(bus(g.data, 8)) : g.out;
        } else if (address_ == 2) {
            v = read_c();
        }
        const Time ready = std::max(read_start_ + ns(t_.read * k_), now());
        if (ready > now())
            drive_bus(D0, 8, v, 0, false);
        drive_bus(D0, 8, v, ready - now());
    }

    Timing t_{};
    double k_ = 1;
    Group a_{}, b_{};
    std::uint8_t c_out_ = 0;
    bool upper_in_ = true, lower_in_ = true;
    Level shown_[8] = {};
    int address_ = 0;
    Time write_start_ = 0, read_start_ = 0;
    bool writing_ = false, reading_ = false;
};

} // namespace

THESEUS_MODULE("82c55", Ppi, kPins)
