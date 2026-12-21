// Z80 SIO, asynchronous modes. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Registers, interrupts and timing from the Zilog "Z80 Family Data Book" (1989), pages 113 to 131,
// for the Z84C4x. The bonding options differ only in pins: each module gives a list of pin names and
// this class finds its pins by name. The synchronous modes, the Wait/Ready function and the holding of
// characters after an error in "interrupt on first character" are not simulated.
#pragma once

#include <algorithm>
#include <bit>
#include <deque>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include "theseus/module.h"

namespace theseus {

struct SioTiming {
    const char *grade;
    double clock, setup_select, setup_control, data_out, setup_data, off, vector, interrupt, serial_clock, txd;
};
inline constexpr SioTiming kSioTiming[] = {{"4", 250, 145, 115, 220, 50, 110, 160, 200, 400, 300},
                                           {"6", 162, 60, 60, 150, 30, 90, 120, 150, 330, 220},
                                           {"8", 125, 40, 40, 100, 20, 75, 90, 120, 250, 160}};

class Z80Sio : public Module {
  public:
    Z80Sio(const Params &p, const char *const *names, int count, std::span<const SioTiming> timing = kSioTiming) {
        const std::string grade = p.str("grade", timing.back().grade);
        for (const SioTiming &t : timing)
            if (grade == t.grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("z80-sio: unknown grade '" + grade + "'");
        auto pin = [&](std::initializer_list<std::string_view> wanted) {
            for (int i = 0; i < count; i++)
                for (std::string_view w : wanted)
                    if (w == names[i])
                        return i;
            return -1;
        };
        d0_ = pin({"D0"}), ce_ = pin({"CE"}), cd_ = pin({"C/D"}), ba_ = pin({"B/A"}), m1_ = pin({"M1"});
        iorq_ = pin({"IORQ"}), rd_ = pin({"RD"}), reset_ = pin({"RESET"}), clk_ = pin({"CLK"});
        int_ = pin({"INT"}), iei_ = pin({"IEI"}), ieo_ = pin({"IEO"});
        a_ = {pin({"RXDA"}), pin({"RXCA"}), pin({"TXDA"}), pin({"TXCA"}),  pin({"RTSA"}),
              pin({"CTSA"}), pin({"DTRA"}), pin({"DCDA"}), pin({"SYNCA", "RIA"}), pin({"W/RDYA"})};
        b_ = {pin({"RXDB"}), pin({"RXCB", "RXTXCB"}), pin({"TXDB"}), pin({"TXCB", "RXTXCB"}), pin({"RTSB"}),
              pin({"CTSB"}), pin({"DTRB"}), pin({"DCDB"}), pin({"SYNCB", "RIB"}), pin({"W/RDYB"})};
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (int pin : {iorq_, reset_, iei_})
            sensitive(pin);
        for (Channel *c : {&a_, &b_}) {
            for (int pin : {c->cts, c->dcd, c->sync})
                if (pin >= 0)
                    sensitive(pin);
            c->cts_now = !bit(c->cts);
            c->dcd_now = !bit(c->dcd);
            c->sync_now = c->sync >= 0 && !bit(c->sync);
            reset_channel(*c);
        }
        drive(ieo_, bit(iei_), 0);
    }

    void on_change() override {
        if (changed(reset_)) {
            if (!bit(reset_)) {
                held_ = true;
                armed_ = snooping_ = false;
                under_service_ = 0;
                vector_ = 0;
                reset_channel(a_);
                reset_channel(b_);
                release_bus();
            } else if (held_) {
                held_ = false;
                if (clock_period_)
                    require(now() - changed_at_reset_, clock_period_, "reset-width", "RESET was shorter than one clock");
            }
            changed_at_reset_ = now();
            listen_to_clock();
        }
        if (held_)
            return;
        if (changed(iorq_))
            io_request();
        if (changed(rd_))
            read_strobe();
        if (changed(clk_))
            clock_edge();
        for (Channel *c : {&a_, &b_}) {
            if (changed(c->cts) || changed(c->dcd) || (c->sync >= 0 && changed(c->sync)))
                modem_change(*c);
            if (c->hunting && changed(c->rxd))
                line_change(*c);
            if (c->receiving && changed(c->rxc) && is_high(in(c->rxc)))
                receive_clock(*c);
            if (c->sending && changed(c->txc) && is_low(in(c->txc)))
                send_clock(*c);
        }
        if (changed(iei_))
            update_interrupts(0);
    }

  private:
    struct Received {
        std::uint8_t data;
        bool parity, overrun, framing;
    };
    struct Channel {
        int rxd, rxc, txd, txc, rts, cts, dtr, dcd, sync, wrdy;

        std::uint8_t wr[8] = {};
        int pointer = 0;
        bool cts_now = false, dcd_now = false, sync_now = false; // true: the pin is low

        // Receiver
        std::deque<Received> fifo = {};
        bool hunting = false;   // waits for a start bit
        bool receiving = false; // counts receive clocks
        bool in_break = false;
        bool parity_latched = false, overrun_latched = false;
        bool first_armed = false, first_pending = false; // "interrupt on first character"
        int rx_count = 0, rx_position = 0;
        unsigned rx_shift = 0;

        // Transmitter
        bool sending = false; // counts transmit clocks
        bool buffer_full = false, tx_pending = false, sent_before = false;
        std::uint8_t buffer = 0;
        unsigned tx_shift = 0;
        int tx_bits = 0, tx_count = 0;
        Time tx_edge = 0;

        bool external_pending = false;
        std::uint8_t external = 0; // what read register 0 showed when the interrupt occurred
        Edge rxc_edge = Edge::None, txc_edge = Edge::None;

        int divide() const {
            static constexpr int kDivide[] = {1, 16, 32, 64};
            return kDivide[wr[4] >> 6];
        }
        static int bits(int code) {
            static constexpr int kBits[] = {5, 7, 6, 8};
            return kBits[code];
        }
        bool asynchronous() const { return wr[4] & 0x0c; }
        bool receive_on() const { return (wr[3] & 1) && (!(wr[3] & 0x20) || dcd_now) && asynchronous(); }
        bool send_on() const { return (wr[5] & 8) && (!(wr[3] & 0x20) || cts_now) && asynchronous(); }
        int receive_mode() const { return wr[1] >> 3 & 3; }
        bool special() const {
            return !fifo.empty() && (fifo.front().overrun || fifo.front().framing ||
                                     (fifo.front().parity && receive_mode() == 2));
        }
        bool receive_pending() const {
            const int mode = receive_mode();
            return mode == 1 ? first_pending || special() : mode && !fifo.empty();
        }
    };

    // ---- bus. The chip looks at its control pins on the rising edge of the clock.
    void io_request() {
        if (bit(iorq_)) {
            armed_ = false;
            release_bus();
        } else if (!bit(m1_)) {
            acknowledge();
        } else {
            armed_ = true;
        }
        listen_to_clock();
    }

    void listen_to_clock() {
        const bool listen = armed_ || snooping_;
        if (listen != listening_)
            last_clock_ = 0;
        listening_ = listen;
        sensitive(clk_, listen ? Edge::Rise : Edge::None);
    }

    void clock_edge() {
        if (last_clock_ && !clock_period_) {
            clock_period_ = now() - last_clock_;
            require(clock_period_ + 1, ns(t_->clock), "clock", "the clock is too fast for this grade");
        }
        last_clock_ = now();
        if (snooping_)
            opcode_ = static_cast<int>(bus(d0_, 8));
        if (!armed_)
            return;
        if (accepted_) {
            if (clock_period_) {
                armed_ = false;
                listen_to_clock();
            }
            return;
        }
        if (now() - changed_at(iorq_) < ns(t_->setup_control))
            return; // seen on the next edge
        if (bit(ce_)) {
            armed_ = false;
            listen_to_clock();
            return;
        }
        accepted_ = true;
        require(now() - changed_at(rd_), ns(t_->setup_control), "rd-setup", "RD changed too close to the clock edge");
        for (int pin : {ce_, cd_, ba_})
            require(now() - changed_at(pin), ns(t_->setup_select), "select-setup",
                    "CE, C/D or B/A changed too close to the clock edge");
        Channel &c = bit(ba_) ? b_ : a_;
        const bool control = bit(cd_);
        if (!bit(rd_)) {
            const std::uint8_t v = control ? read_register(c) : read_data(c);
            drive_bus(d0_, 8, v, 0, false);
            drive_bus(d0_, 8, v, ns(t_->data_out * k_));
            driving_ = true;
        } else {
            const auto v = static_cast<std::uint8_t>(
                sample(d0_, 8, ns(t_->setup_data), "write-setup", "data was not stable before the clock edge"));
            control ? write_register(c, v) : write_data(c, v);
        }
    }

    void release_bus() {
        accepted_ = false;
        if (driving_)
            fill_bus(d0_, 8, Level::Z, ns(t_->off * k_));
        driving_ = false;
    }

    // ---- interrupts. Sources in order of priority: receive, transmit and external of A, then of B.
    bool pending(int source) const {
        const Channel &c = source < 3 ? a_ : b_;
        return source % 3 == 0 ? c.receive_pending() : source % 3 == 1 ? c.tx_pending : c.external_pending;
    }
    int highest() const {
        for (int i = 0; i < 6 && !(under_service_ >> i & 1); i++)
            if (pending(i))
                return i;
        return -1;
    }
    // The vector as read register 2 and the acknowledge cycle show it.
    std::uint8_t vector(int source) const {
        if (!(b_.wr[1] & 4))
            return vector_;
        int code = 3; // also when nothing is pending
        if (source >= 0) {
            const Channel &c = source < 3 ? a_ : b_;
            code = (source < 3 ? 4 : 0) | (source % 3 == 1 ? 0 : source % 3 == 2 ? 1 : c.special() ? 3 : 2);
        }
        return static_cast<std::uint8_t>((vector_ & 0xf1) | code << 1);
    }
    void update_interrupts(int clocks) {
        const int source = highest();
        const bool request = source >= 0 && bit(iei_);
        if (request != requesting_) {
            requesting_ = request;
            drive(int_, request ? Level::Low : Level::Z, clocks * clock_period_ + ns(t_->interrupt * k_));
        }
        // While ED is decoded, chips that only wait let the one under service see RETI.
        const bool enable = bit(iei_) && !under_service_ && (source < 0 || prefix_ == 0xed);
        if (enable != enable_out_) {
            enable_out_ = enable;
            drive(ieo_, enable, ns(100 * k_));
        }
    }
    void acknowledge() {
        const int source = highest();
        if (source < 0 || !bit(iei_))
            return;
        const std::uint8_t v = vector(source);
        drive_bus(d0_, 8, v, 0, false);
        drive_bus(d0_, 8, v, ns(t_->vector * k_));
        driving_ = true;
        under_service_ |= 1 << source;
        prefix_ = 0;
        sensitive(rd_);
        update_interrupts(0);
    }
    void end_service() {
        under_service_ &= under_service_ - 1; // the highest priority one
        if (!under_service_) {
            sensitive(rd_, Edge::None);
            snooping_ = false;
            listen_to_clock();
        }
    }
    // While an interrupt is under service the chip reads the program along with the CPU, to see RETI.
    void read_strobe() {
        if (!bit(rd_)) {
            snooping_ = !bit(m1_) && under_service_;
            opcode_ = -1;
        } else if (snooping_) {
            snooping_ = false;
            if (prefix_ == 0xed && opcode_ == 0x4d && bit(iei_))
                end_service();
            prefix_ = prefix_ == 0xcb || prefix_ == 0xed ? 0 : opcode_; // CB ED is not a prefix
            update_interrupts(0);
        }
        listen_to_clock();
    }

    // ---- registers
    void reset_channel(Channel &c) {
        const std::uint8_t keep = c.wr[2];
        std::fill(std::begin(c.wr), std::end(c.wr), std::uint8_t(0));
        c.wr[2] = keep;
        c.pointer = 0;
        c.fifo.clear();
        c.in_break = c.parity_latched = c.overrun_latched = c.first_armed = c.first_pending = false;
        c.hunting = c.receiving = c.sending = c.buffer_full = c.tx_pending = c.external_pending = false;
        c.sent_before = false;
        c.tx_bits = c.tx_count = 0;
        sensitive(c.rxd, Edge::None);
        listen_to_serial_clocks(c);
        drive(c.txd, true, ns(t_->txd * k_));
        drive(c.rts, true, ns(t_->txd * k_));
        drive(c.dtr, true, ns(t_->txd * k_));
        if (c.wrdy >= 0)
            drive(c.wrdy, Level::Z, 0);
        update_interrupts(0);
    }

    std::uint8_t external_status(const Channel &c) const {
        return static_cast<std::uint8_t>(c.dcd_now << 3 | c.sync_now << 4 | c.cts_now << 5 | 1 << 6 | c.in_break << 7);
    }

    std::uint8_t read_register(Channel &c) {
        const int r = c.pointer;
        c.pointer = 0;
        if (r == 0)
            return static_cast<std::uint8_t>(unsigned(!c.fifo.empty()) | (&c == &a_ && highest() >= 0) << 1 | unsigned(!c.buffer_full) << 2 |
                                             (c.external_pending ? c.external : external_status(c)));
        if (r == 1) {
            const bool sent = !c.buffer_full && !c.sending;
            const bool framing = !c.fifo.empty() && c.fifo.front().framing;
            const bool parity = c.parity_latched || (!c.fifo.empty() && c.fifo.front().parity);
            const bool overrun = c.overrun_latched || (!c.fifo.empty() && c.fifo.front().overrun);
            return static_cast<std::uint8_t>(sent | parity << 4 | overrun << 5 | framing << 6);
        }
        return r == 2 && &c == &b_ ? vector(highest()) : 0;
    }

    std::uint8_t read_data(Channel &c) {
        if (c.fifo.empty())
            return static_cast<std::uint8_t>(c.rx_shift);
        const Received r = c.fifo.front();
        c.fifo.pop_front();
        c.parity_latched |= r.parity;
        c.overrun_latched |= r.overrun;
        c.first_pending = false;
        update_interrupts(0);
        return r.data;
    }

    void write_register(Channel &c, std::uint8_t v) {
        const int r = c.pointer;
        c.pointer = 0;
        if (r == 0) {
            c.pointer = v & 7;
            switch (v >> 3 & 7) {
            case 2:
                c.external_pending = false;
                break;
            case 3:
                reset_channel(c);
                break;
            case 4:
                c.first_armed = true;
                break;
            case 5:
                c.tx_pending = false;
                break;
            case 6:
                c.parity_latched = c.overrun_latched = false;
                break;
            case 7:
                if (&c == &a_)
                    end_service();
            }
            update_interrupts(0);
            return;
        }
        const std::uint8_t before = c.wr[r];
        c.wr[r] = v;
        if (r == 1) {
            if (v & 0x80)
                warn("wait-ready", "the Wait/Ready function is not simulated");
            if ((v >> 3 & 3) == 1 && (before >> 3 & 3) != 1)
                c.first_armed = true;
            if (!(v & 1))
                c.external_pending = false;
            if (!(v & 2))
                c.tx_pending = false;
        } else if (r == 2 && &c == &b_) {
            vector_ = v;
        } else if (r == 4 && !c.asynchronous()) {
            warn("synchronous", "the synchronous modes are not simulated");
        } else if (r == 5) {
            drive(c.dtr, !(v & 0x80), ns(t_->txd * k_));
            set_rts(c);
            if (!c.sending || ((v ^ before) & 0x10))
                drive(c.txd, !(v & 0x10), ns(t_->txd * k_));
        }
        if (r == 3 || r == 4)
            enable_receiver(c);
        load_shifter(c);
        update_interrupts(0);
    }

    void write_data(Channel &c, std::uint8_t v) {
        c.pointer = 0;
        if (c.buffer_full)
            warn("tx-overwrite", "data written while the transmit buffer was full");
        c.buffer = v;
        c.buffer_full = true;
        c.tx_pending = false;
        load_shifter(c);
        update_interrupts(0);
    }

    // ---- modem lines
    void modem_change(Channel &c) {
        const std::uint8_t before = external_status(c);
        c.cts_now = !bit(c.cts);
        c.dcd_now = !bit(c.dcd);
        c.sync_now = c.sync >= 0 && !bit(c.sync);
        external_change(c, before);
        enable_receiver(c);
        load_shifter(c);
    }
    void external_change(Channel &c, std::uint8_t before) {
        if (external_status(c) == before)
            return;
        if ((c.wr[1] & 1) && !c.external_pending) {
            c.external_pending = true;
            c.external = external_status(c);
        }
        update_interrupts(0);
    }
    // RTS goes high only after the last character has been sent.
    void set_rts(Channel &c) {
        if ((c.wr[5] & 2) || (!c.sending && !c.buffer_full))
            drive(c.rts, !(c.wr[5] & 2), ns(t_->txd * k_));
    }

    // ---- serial clocks, which may be one pin, are ignored while nothing moves
    void listen_to_serial_clocks(Channel &c) {
        Edge rx = c.receiving ? Edge::Rise : Edge::None, tx = c.sending ? Edge::Fall : Edge::None;
        if (c.rxc == c.txc)
            rx = tx = c.receiving && c.sending ? Edge::Both : c.receiving ? Edge::Rise : tx;
        if (rx != c.rxc_edge)
            sensitive(c.rxc, rx);
        if (tx != c.txc_edge && c.txc != c.rxc)
            sensitive(c.txc, tx);
        c.rxc_edge = rx;
        c.txc_edge = tx;
    }
    static bool parity_of(const Channel &c, unsigned v) { return (std::popcount(v) & 1) ^ !(c.wr[4] & 2); }

    // ---- transmitter
    void load_shifter(Channel &c) {
        if (c.sending || !c.buffer_full || !c.send_on())
            return;
        int bits = c.bits(c.wr[5] >> 5 & 3);
        if (bits == 5) // the number of leading ones tells how many bits to leave out
            bits = 5 - std::min(4, std::countl_one(c.buffer));
        const unsigned v = c.buffer & ((1u << bits) - 1);
        c.tx_shift = v << 1; // after the start bit
        int n = 1 + bits;
        if (c.wr[4] & 1)
            c.tx_shift |= unsigned(parity_of(c, v)) << n++;
        c.tx_shift |= 1u << n++;
        c.tx_bits = n;
        c.tx_count = 0;
        c.tx_edge = 0;
        c.sending = true;
        c.buffer_full = false;
        if (c.wr[1] & 2)
            c.tx_pending = true;
        listen_to_serial_clocks(c);
        update_interrupts(5);
    }
    void send_clock(Channel &c) {
        if (c.tx_edge > 0) // once per character is enough
            require(now() - c.tx_edge + 1, ns(t_->serial_clock), "serial-clock", "the cycle of TxC is too short");
        c.tx_edge = c.tx_edge == 0 ? now() : -1;
        if (c.tx_count == 0) {
            if (c.tx_bits == 0) {
                c.sending = false;
                load_shifter(c);
                if (!c.sending) {
                    listen_to_serial_clocks(c);
                    set_rts(c);
                    return;
                }
            }
            drive(c.txd, (c.tx_shift & 1) && !(c.wr[5] & 0x10), ns(t_->txd * k_));
            c.tx_shift >>= 1;
            c.tx_bits--;
            const int stop = c.wr[4] >> 2 & 3;
            c.tx_count = c.tx_bits ? c.divide() : c.divide() * (stop + 1) / 2;
        }
        c.tx_count--;
    }

    // ---- receiver
    void enable_receiver(Channel &c) {
        const bool on = c.receive_on(), was = c.hunting || c.receiving;
        if (on == was)
            return;
        c.receiving = false;
        c.hunting = on;
        sensitive(c.rxd, on ? Edge::Both : Edge::None);
        listen_to_serial_clocks(c);
    }
    void line_change(Channel &c) {
        if (bit(c.rxd)) {
            if (c.in_break) {
                const std::uint8_t before = external_status(c);
                c.in_break = false;
                external_change(c, before);
            }
            return;
        }
        start_bit(c);
    }
    void start_bit(Channel &c) {
        c.hunting = false;
        c.receiving = true;
        sensitive(c.rxd, Edge::None);
        c.rx_count = c.divide() == 1 ? 1 : c.divide() / 2;
        c.rx_position = 0;
        c.rx_shift = 0;
        listen_to_serial_clocks(c);
    }
    void hunt(Channel &c) {
        c.receiving = false;
        c.hunting = true;
        sensitive(c.rxd, Edge::Both);
        listen_to_serial_clocks(c);
    }
    void receive_clock(Channel &c) {
        if (--c.rx_count)
            return;
        c.rx_count = c.divide();
        const bool level = bit(c.rxd);
        const int at = c.rx_position++, bits = c.bits(c.wr[3] >> 6), parity = c.wr[4] & 1;
        if (at < 0) { // half a bit after a framing error
            hunt(c);
            if (!level)
                start_bit(c);
        } else if (at == 0) {
            if (level)
                hunt(c); // noise, not a start bit
        } else if (at <= bits + parity) {
            c.rx_shift |= unsigned(level) << (at - 1);
        } else {
            finish_character(c, bits, parity, level);
        }
    }
    void finish_character(Channel &c, int bits, bool parity, bool stop) {
        const unsigned data = c.rx_shift & ((1u << bits) - 1);
        Received r{};
        r.parity = parity && (c.rx_shift >> bits & 1) != parity_of(c, data);
        r.framing = !stop;
        // Bits above a short character are ones, after the parity bit.
        r.data = static_cast<std::uint8_t>(c.rx_shift | ~0u << (bits + parity));
        const bool null = !stop && !c.rx_shift;
        if (c.fifo.size() == 3) {
            warn("overrun", "a received character was lost");
            c.fifo.pop_back();
            r.overrun = true;
        }
        c.fifo.push_back(r);
        if (c.first_armed && c.receive_mode() == 1) {
            c.first_armed = false;
            c.first_pending = true;
        }
        if (null) { // a break, until the line is high again
            const std::uint8_t before = external_status(c);
            c.in_break = true;
            hunt(c);
            external_change(c, before);
        } else if (!stop) {
            c.rx_position = -1;
            c.rx_count = std::max(1, c.divide() / 2);
        } else {
            hunt(c);
        }
        update_interrupts(10);
    }

    const SioTiming *t_ = nullptr;
    double k_ = 1;
    int d0_, ce_, cd_, ba_, m1_, iorq_, rd_, reset_, clk_, int_, iei_, ieo_;
    Channel a_{}, b_{};

    bool held_ = false;      // by RESET
    bool armed_ = false;     // an I/O cycle waits for the clock
    bool accepted_ = false;  // and has been served
    bool snooping_ = false, listening_ = false, driving_ = false;
    int opcode_ = -1, prefix_ = 0;
    Time last_clock_ = 0, clock_period_ = 0, changed_at_reset_ = 0;
    std::uint8_t vector_ = 0;
    unsigned under_service_ = 0;
    bool requesting_ = false, enable_out_ = true;
};

} // namespace theseus
