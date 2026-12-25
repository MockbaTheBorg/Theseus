// 8251A USART, in its asynchronous modes. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From its data sheet in Intel's MCS-80 User's Manual (October 1977). After a reset the first control write is the
// mode: the clock divided by 1, 16 or 64, five to eight data bits, parity, and one, one and a half or two stop
// bits. Every later control write is a command:
//
//   bit 0  TxEN       bit 4  ER: clears the errors         The status: TxRDY, RxRDY, TxEMPTY, PE, OE, FE,
//   bit 1  DTR low    bit 5  RTS low                       break detect and DSR, from bit 0 up
//   bit 2  RxE        bit 6  IR: back to the mode
//   bit 3  SBRK       bit 7  EH: for synchronous modes
//
// Writes take the data bus as WR rises; reads drive it while RD is low. The transmitter shifts on falling edges
// of TxC and the receiver samples on rising edges of RxC, in the middle of each bit. TxRDY is high while the
// buffer is empty, CTS is low and TxEN is set; RxRDY while a character waits. A read of the data clears it.
//
// Left out: the synchronous modes, which are reported when they would send or receive, and the recovery time
// between accesses.
#include <algorithm>
#include <bit>
#include <cstdint>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin { D0 = 0, RXD = 8, TXC, WR, CS, CD, RD, RXRDY, TXRDY, SYNDET, CTS, TXEMPTY, TXD, CLK, RESET, DSR, RTS, DTR, RXC };
const char *const kPins[] = {"D0",     "D1",    "D2",  "D3",  "D4",  "D5",     "D6",  "D7",  "RXD",   "TXC",
                             "WR",     "CS",    "C/D", "RD",  "RXRDY", "TXRDY", "SYNDET", "CTS", "TXEMPTY", "TXD",
                             "CLK",    "RESET", "DSR", "RTS", "DTR", "RXC",    "VCC",  "GND"};

// From the data sheet, in ns: data out of RD (tRD), its float (tDF), data setup to the end of WR (tDW), and TxD
// after TxC falls (tDTx). The datasheet gives maximums: the other corners are estimates.
constexpr double kDataOut = 200, kFloat = 100, kSetup = 150, kTxd = 1000, kFlags = 500;

class Usart : public Module {
  public:
    explicit Usart(const Params &) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        reset();
        for (int pin : {RD, WR, CS, RESET, CTS, DSR})
            sensitive(pin);
        sensitive(CD); // read only with RD and WR; attached, so that its net is kept
        sensitive(CD, Edge::None);
    }

    void on_change() override {
        if (changed(RESET) && bit(RESET)) {
            reset();
            return;
        }
        if (bit(RESET))
            return;
        if (changed(RXD))
            start_bit();
        if (changed(RXC))
            rx_clock();
        if (changed(TXC))
            tx_clock();
        const bool selected = !bit(CS);
        const bool reading = selected && !bit(RD), writing = selected && !bit(WR);
        if (reading != reading_) {
            reading_ = reading;
            if (reading) {
                const bool control = bit(CD);
                drive_bus(D0, 8, control ? status() : rbr_, ns(kDataOut * k_));
                if (!control && rx_ready_) {
                    rx_ready_ = false;
                    flags();
                }
            } else {
                fill_bus(D0, 8, Level::Z, ns(kFloat * k_));
            }
        }
        if (writing_ && !writing) {
            const auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(kSetup), "write-setup", "data was not stable before WR rose"));
            if (write_cd_)
                control(v);
            else
                data(v);
        }
        if (writing)
            write_cd_ = bit(CD);
        writing_ = writing;
        if (changed(CTS))
            flags();
    }

  private:
    void out(int pin, bool v, double delay) { drive(pin, level(v), ns(delay * k_)); }

    void reset() {
        expect_mode_ = true;
        sync_ = false;
        sync_left_ = 0;
        command_ = 0;
        tx_empty_buffer_ = true;
        tx_bits_ = tx_count_ = 0;
        phase_ = Idle;
        rx_ready_ = parity_error_ = overrun_ = framing_ = brk_ = false;
        receiving_ = false;
        sensitive(TXC, Edge::None);
        sensitive(RXC, Edge::None);
        sensitive(RXD, Edge::None);
        out(TXD, true, 0);
        out(DTR, true, 0);
        out(RTS, true, 0);
        out(SYNDET, false, 0);
        flags();
    }

    std::uint8_t status() const {
        return static_cast<std::uint8_t>(tx_empty_buffer_ | rx_ready_ << 1 | tx_empty() << 2 | parity_error_ << 3 |
                                         overrun_ << 4 | framing_ << 5 | brk_ << 6 | !bit(DSR) << 7);
    }
    bool tx_empty() const { return tx_empty_buffer_ && phase_ == Idle; }
    void flags() {
        out(TXRDY, tx_empty_buffer_ && !bit(CTS) && (command_ & 1), kFlags);
        out(RXRDY, rx_ready_, kFlags);
        out(TXEMPTY, tx_empty(), kFlags);
    }

    void control(std::uint8_t v) {
        if (expect_mode_) {
            expect_mode_ = false;
            if (!(v & 3)) { // synchronous: one or two sync characters follow, then commands
                sync_ = true;
                sync_left_ = v & 0x80 ? 1 : 2;
                return;
            }
            sync_ = false;
            divide_ = (v & 3) == 1 ? 1 : (v & 3) == 2 ? 16 : 64;
            data_bits_ = 5 + (v >> 2 & 3);
            use_parity_ = v & 0x10;
            even_ = v & 0x20;
            half_stops_ = (v >> 6) == 0 ? 2 : (v >> 6) * 2; // in half bits; 0 is not valid, taken as 1
            if (!receiving_)
                sensitive(RXD, Edge::Fall);
            return;
        }
        if (sync_left_ > 0) {
            sync_left_--;
            return;
        }
        if (v & 0x40) { // internal reset: the next control write is a mode again
            const bool idle = tx_empty();
            reset();
            if (!idle)
                warn("tx-cut", "an internal reset cut off a character being sent");
            return;
        }
        if (sync_ && (v & 5)) {
            warn("not-simulated", "the synchronous modes of the 8251A are not simulated");
            v &= static_cast<std::uint8_t>(~5);
        }
        command_ = v;
        if (v & 0x10)
            parity_error_ = overrun_ = framing_ = false;
        out(DTR, !(v & 2), kFlags);
        out(RTS, !(v & 0x20), kFlags);
        if (phase_ == Idle)
            out(TXD, !(v & 8), kTxd);
        if ((v & 1) && !tx_empty_buffer_ && phase_ == Idle)
            sensitive(TXC, Edge::Fall);
        flags();
    }

    void data(std::uint8_t v) {
        if (expect_mode_) {
            warn("no-mode", "data written before the mode");
            return;
        }
        if (!tx_empty_buffer_)
            warn("tx-overwrite", "data written while the transmit buffer was full");
        tbr_ = v;
        tx_empty_buffer_ = false;
        if ((command_ & 1) && phase_ == Idle)
            sensitive(TXC, Edge::Fall);
        flags();
    }

    bool parity_of(std::uint8_t v) const { return (std::popcount(v) & 1) ^ !even_; }

    // ---- transmitter: a new bit begins each time the count of TxC edges runs out
    void tx_clock() {
        if (tx_count_ > 0 && --tx_count_ > 0)
            return;
        for (;;) {
            if (phase_ == Bits) {
                if (tx_bits_ > 0) {
                    out(TXD, !(command_ & 8) && (tx_shift_ & 1), kTxd);
                    tx_shift_ >>= 1;
                    tx_bits_--;
                    tx_count_ = divide_;
                    return;
                }
                phase_ = Stop;
                tx_stop_ = half_stops_;
            }
            if (phase_ == Stop) {
                if (tx_stop_ > 0) { // half a bit at a time, so that 1.5 stop bits work
                    out(TXD, !(command_ & 8), kTxd);
                    const int halves = std::min(tx_stop_, 2);
                    tx_count_ = std::max(1, divide_ / 2 * halves);
                    tx_stop_ -= halves;
                    return;
                }
                phase_ = Idle;
            }
            if (tx_empty_buffer_ || !(command_ & 1) || bit(CTS)) {
                sensitive(TXC, Edge::None);
                flags();
                return;
            }
            const std::uint8_t v = static_cast<std::uint8_t>(tbr_ & ((1 << data_bits_) - 1));
            tx_shift_ = static_cast<unsigned>(v) << 1; // the start bit first
            tx_bits_ = 1 + data_bits_;
            if (use_parity_)
                tx_shift_ |= static_cast<unsigned>(parity_of(v)) << tx_bits_++;
            phase_ = Bits;
            tx_empty_buffer_ = true;
            flags();
        }
    }

    // ---- receiver. The clock is ignored while the line is idle.
    void start_bit() {
        if (!bit(RXD) && !receiving_ && !expect_mode_) {
            receiving_ = true;
            sensitive(RXD, Edge::None);
            sensitive(RXC, Edge::Rise);
            rx_count_ = divide_ == 1 ? 1 : divide_ / 2;
            rx_pos_ = 0;
            rx_shift_ = 0;
            rx_zero_ = true;
        }
    }

    void rx_clock() {
        if (!receiving_ || --rx_count_)
            return;
        rx_count_ = divide_;
        const bool b = bit(RXD);
        rx_zero_ &= !b;
        const int pos = rx_pos_++;
        if (pos == 0) {
            if (b) { // noise, not a start bit
                receiving_ = false;
                sensitive(RXC, Edge::None);
                sensitive(RXD, Edge::Fall);
            }
            return;
        }
        if (pos <= data_bits_) {
            rx_shift_ |= static_cast<std::uint8_t>(b << (pos - 1));
            return;
        }
        if (use_parity_ && pos == data_bits_ + 1) {
            rx_parity_ = b;
            return;
        }
        receiving_ = false;
        sensitive(RXC, Edge::None);
        sensitive(RXD, Edge::Fall);
        const bool was = brk_;
        brk_ = rx_zero_; // a whole character of zeros, stop bit included
        if (brk_ != was)
            out(SYNDET, brk_, kFlags);
        if (!(command_ & 4))
            return; // the receiver is not enabled
        if (rx_ready_) {
            overrun_ = true;
            warn("overrun", "a received character was lost");
        }
        rbr_ = rx_shift_;
        framing_ = !b;
        parity_error_ = use_parity_ && rx_parity_ != parity_of(rx_shift_);
        rx_ready_ = true;
        flags();
    }

    double k_ = 1;
    bool sync_ = false;
    int sync_left_ = 0;
    bool expect_mode_ = true, reading_ = false, writing_ = false, write_cd_ = false;
    std::uint8_t command_ = 0, tbr_ = 0, rbr_ = 0;
    int divide_ = 16, data_bits_ = 8, half_stops_ = 2;
    bool use_parity_ = false, even_ = false;
    bool tx_empty_buffer_ = true, rx_ready_ = false, parity_error_ = false, overrun_ = false, framing_ = false, brk_ = false;

    enum { Idle, Bits, Stop } phase_ = Idle;
    unsigned tx_shift_ = 0;
    int tx_bits_ = 0, tx_count_ = 0, tx_stop_ = 0;
    bool receiving_ = false, rx_parity_ = false, rx_zero_ = false;
    std::uint8_t rx_shift_ = 0;
    int rx_count_ = 0, rx_pos_ = 0;
};

} // namespace

THESEUS_MODULE("8251a", Usart, kPins)
