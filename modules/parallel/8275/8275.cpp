// 8275 programmable CRT controller. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Behaviour from the Intel 8275 datasheet. The chip counts character clocks: each scan line shows the characters
// of a row, then HRTC rises for the horizontal retrace; each row has its lines, and after the last row VRTC
// rises for the rows of vertical retrace. At each falling CCLK it puts out the code of the next character on
// CC0..CC6, the line in the row on LC0..LC3 and the attributes: VSP blanks, LTEN lights the whole cell, RVV
// reverses it, HLGT highlights it, GPA0 and GPA1 come from the field attributes.
//
// It fills a row while it shows the one before: DRQ asks for DMA, and each write with DACK low stores a byte. The
// requests come in bursts with gaps between them, as the start display command says. A row that is not full when
// it must be shown sets DMA underrun and blanks the rest of the frame. Codes 80h to BFh are field attributes,
// which last until the next one or the end of the frame; F0h to F3h end the row or the screen. The character
// attributes C0h to EFh (graphics for LA0 and LA1) show as blanks. IRQ rises at the start of the last row.
#include <array>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum {
    LC0 = 0, DRQ = 4, DACK, HRTC, VRTC, RD, WR, LPEN, D0, A0 = 19, CS, CCLK, CC0, IRQ = 29, HLGT, GPA0, GPA1, VSP,
    RVV, LTEN, LA0, LA1
};
const char *const kPins[] = {"LC0",  "LC1",  "LC2", "LC3",  "DRQ",  "DACK", "HRTC", "VRTC", "RD",  "WR",
                             "LPEN", "D0",   "D1",  "D2",   "D3",   "D4",   "D5",   "D6",   "D7",  "A0",
                             "CS",   "CCLK", "CC0", "CC1",  "CC2",  "CC3",  "CC4",  "CC5",  "CC6", "IRQ",
                             "HLGT", "GPA0", "GPA1", "VSP", "RVV",  "LTEN", "LA0",  "LA1",  "VCC", "GND"};

// Status bits.
enum : std::uint8_t { FO = 1, DU = 2, VE = 4, IC = 8, LP = 16, IR = 32, IE = 64 };

class Crt : public Module {
  public:
    explicit Crt(const Params &) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        sensitive(CCLK, Edge::Fall);
        for (int pin : {RD, WR, CS, DACK})
            sensitive(pin);
        sensitive(LPEN, Edge::Rise);
        for (std::uint8_t &p : param_)
            p = static_cast<std::uint8_t>(random());
        drive(DRQ, false, 0), drive(IRQ, false, 0);
        out_ = ~0u;
        show(blank_out(), 0);
    }

    void on_change() override {
        if (changed(CCLK) && !bit(CCLK))
            tick();
        if (changed(LPEN) && bit(LPEN))
            pen_col_ = static_cast<std::uint8_t>(pos_), pen_row_ = static_cast<std::uint8_t>(row_), status_ |= LP;
        bus();
    }

  private:
    // ---- the programmed format
    int chars() const { return (param_[0] & 0x7f) + 1; }
    bool spaced() const { return param_[0] & 0x80; }
    int rows() const { return (param_[1] & 0x3f) + 1; }
    int vrows() const { return (param_[1] >> 6) + 1; }
    int lines() const { return (param_[2] & 15) + 1; }
    int underline() const { return param_[2] >> 4; }
    bool offset() const { return param_[3] & 0x80; }
    bool transparent() const { return !(param_[3] & 0x40); }
    int cursor() const { return param_[3] >> 4 & 3; }
    int retrace() const { return ((param_[3] & 15) + 1) * 2; }

    Time ns_k(double t) const { return ns(t * k_); }

    // ---- the CPU's side, and the DMA writes
    void bus() {
        const bool dma = !bit(DACK) && !bit(WR), write = !dma && !bit(CS) && !bit(WR), read = !bit(CS) && !bit(RD);
        if ((dma || write) && !writing_)
            write_start_ = now();
        if (!dma && !write && writing_) {
            require(now() - write_start_, ns(250), "write-pulse", "write pulse is too short");
            const auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(150), "write-setup", "data was not stable before the end of the write"));
            dma_writing_ ? store(v) : bit(A0) ? command(v) : parameter(v);
        }
        writing_ = dma || write, dma_writing_ = dma ? true : writing_ ? dma_writing_ : false;
        if (read && !reading_) {
            const std::uint8_t v = bit(A0) ? status() : read_parameter();
            drive_bus(D0, 8, v, 0, false);
            drive_bus(D0, 8, v, ns_k(200));
        } else if (!read && reading_) {
            fill_bus(D0, 8, Level::Z, ns_k(100));
        }
        reading_ = read;
    }

    std::uint8_t status() {
        const std::uint8_t s = status_;
        status_ &= VE | IE;
        irq();
        return s;
    }

    std::uint8_t read_parameter() {
        if (pen_reads_ == 0) {
            status_ |= IC;
            return 0;
        }
        return pen_reads_-- == 2 ? pen_col_ : pen_row_;
    }

    void command(std::uint8_t v) {
        if (expect_ > 0 || pen_reads_ > 0)
            status_ |= IC; // the last command did not get its parameters
        expect_ = pen_reads_ = 0;
        held_ = false;
        command_ = v >> 5;
        switch (command_) {
        case 0: // reset
            status_ &= static_cast<std::uint8_t>(~(VE | IE));
            stop_dma();
            expect_ = 4;
            break;
        case 1: // start display
            burst_ = 1 << (v & 3);
            space_ = (v >> 2 & 7) ? (v >> 2 & 7) * 8 - 1 : 0;
            if (!(status_ & VE))
                frame_blank_ = true; // until the first row of a frame has filled
            status_ |= VE | IE;
            break;
        case 2:
            status_ &= static_cast<std::uint8_t>(~VE);
            stop_dma();
            break;
        case 3:
            pen_reads_ = 2;
            break;
        case 4:
            expect_ = 2;
            break;
        case 5:
            status_ |= IE;
            break;
        case 6:
            status_ &= static_cast<std::uint8_t>(~IE);
            break;
        case 7: // preset counters: the top left corner, until the next command
            pos_ = line_ = row_ = 0;
            held_ = true;
            break;
        }
        irq();
    }

    void parameter(std::uint8_t v) {
        if (expect_ == 0) {
            status_ |= IC;
            return;
        }
        if (command_ == 0)
            param_[4 - expect_] = v;
        else
            (expect_ == 2 ? cursor_col_ : cursor_row_) = v;
        expect_--;
    }

    // ---- the row buffers
    struct Cell {
        std::uint8_t code = 0;
        int attr = -1; // in transparent mode, a field attribute that comes before the character
    };

    void store(std::uint8_t v) {
        if (fill_ >= 0 && filled_ < chars()) {
            if (transparent() && (v & 0xc0) == 0x80) {
                if (++fifo_ > 16)
                    status_ |= FO;
                pending_attr_ = v;
            } else {
                buf_[1][static_cast<std::size_t>(filled_)] = {v, pending_attr_};
                pending_attr_ = -1;
                filled_++;
                if ((v & 0xf1) == 0xf1) // end of row or of the screen, with DMA stopped
                    done_ = true;
            }
        }
        if (filled_ >= chars() || done_) {
            drive(DRQ, false, ns_k(150));
            asking_ = false;
            return;
        }
        if (++in_burst_ >= burst_ && space_ > 0) {
            drive(DRQ, false, ns_k(150));
            asking_ = false;
            gap_ = space_;
        }
    }

    // A row starts to fill. Codes F1h and F3h stop the requests before it is full.
    void begin_dma(int row) {
        fill_ = row, filled_ = 0, in_burst_ = 0, gap_ = 0, fifo_ = 0, pending_attr_ = -1, done_ = false;
        for (Cell &c : buf_[1])
            c = {};
        if (!(status_ & VE) || frame_blank_ || screen_done_)
            return;
        asking_ = true;
        drive(DRQ, true, ns_k(150));
    }

    void stop_dma() {
        fill_ = -1;
        if (asking_)
            drive(DRQ, false, ns_k(150));
        asking_ = false;
    }

    // ---- timing
    void tick() {
        if (!asking_ && gap_ > 0 && --gap_ == 0 && fill_ >= 0 && !done_ && filled_ < chars()) {
            in_burst_ = 0;
            asking_ = true;
            drive(DRQ, true, ns_k(150));
        }
        if (!held_ && ++pos_ >= chars() + retrace()) {
            pos_ = 0;
            if (++line_ >= lines()) {
                line_ = 0;
                if (++row_ >= rows() + vrows())
                    row_ = 0;
                new_row();
                row_attr_ = attr_; // each line of the row starts with what the row before left
            }
            attr_ = row_attr_;
            row_ended_ = false;
        }
        if (pos_ >= chars() + retrace())
            pos_ = 0;
        if (line_ >= lines())
            line_ = 0;
        if (row_ >= rows() + vrows())
            row_ = 0;
        show(cell_out(), ns_k(200));
    }

    void new_row() {
        const int last = rows() - 1;
        if (row_ == 0) { // a new frame
            frame_++;
            attr_ = row_attr_ = 0;
        }
        if (row_ == rows() + vrows() - 1) // the first row of the next frame fills now
            frame_blank_ = screen_done_ = false;
        if (row_ < rows()) {
            const bool blank_row = spaced() && (row_ & 1);
            if (!blank_row && (fill_ != row_ || (filled_ < chars() && !done_)) && (status_ & VE) && !frame_blank_ &&
                !screen_done_) {
                status_ |= DU; // the row did not come in time
                frame_blank_ = true;
                stop_dma();
            }
            if (fill_ == row_)
                buf_[0] = buf_[1];
            else
                for (Cell &c : buf_[0])
                    c = {};
        }
        if (row_ == last && (status_ & VE)) {
            status_ |= IR;
            irq();
        }
        // The next row that shows something fills now: the row after this one, or the first after the retrace.
        int next = row_ + 1 < rows() ? row_ + 1 : row_ == rows() + vrows() - 1 ? 0 : -1;
        if (next >= 0 && spaced() && (next & 1))
            next = next + 1 < rows() ? next + 1 : -1;
        if (next >= 0)
            begin_dma(next);
        else
            stop_dma();
    }

    void irq() { drive(IRQ, (status_ & IR) && (status_ & IE), ns_k(250)); }

    // ---- outputs: LC 4 bits, CC 7, then VSP, LTEN, RVV, HLGT, GPA0, GPA1, LA0, LA1, HRTC, VRTC
    static constexpr unsigned kVsp = 1u << 11, kLten = 1u << 12, kRvv = 1u << 13, kHlgt = 1u << 14, kHrtc = 1u << 19, kVrtc = 1u << 20;

    unsigned line_code() const {
        return offset() ? static_cast<unsigned>((line_ - 1) & 15) : static_cast<unsigned>(line_ & 15);
    }

    unsigned blank_out() const {
        return line_code() | (out_ & 0x7f0) | kVsp | (pos_ >= chars() ? kHrtc : 0u) | (row_ >= rows() ? kVrtc : 0u);
    }

    unsigned cell_out() {
        if (pos_ >= chars() || row_ >= rows() || !(status_ & VE) || frame_blank_ || row_ended_ || (screen_done_ && row_ > screen_row_) ||
            (spaced() && (row_ & 1)))
            return blank_out();
        if (pos_ >= 80)
            return blank_out();
        const Cell &c = buf_[0][static_cast<std::size_t>(pos_)];
        if (c.attr >= 0)
            attr_ = c.attr;
        unsigned o = line_code() | static_cast<unsigned>(c.code & 0x7f) << 4;
        if ((c.code & 0xc0) == 0x80) { // a field attribute in its own place
            attr_ = c.code;
            return o | kVsp | (static_cast<unsigned>(c.code >> 2 & 3) << 15);
        }
        if ((c.code & 0xf0) == 0xf0) { // end of the row, or of the screen
            row_ended_ = true;
            if (c.code & 2)
                screen_done_ = true, screen_row_ = row_;
            return blank_out();
        }
        if ((c.code & 0xc0) == 0xc0)
            return o | kVsp;
        const int attr = attr_;
        const bool under = line_ == underline();
        const bool blink_off = (attr & 2) && (frame_ >> 4 & 1);
        if (blink_off || (underline() > 7 && (line_ == 0 || line_ == lines() - 1)))
            o |= kVsp;
        if ((attr & 0x20) && under && !blink_off)
            o |= kLten;
        if (attr & 0x10)
            o |= kRvv;
        if (attr & 1)
            o |= kHlgt;
        o |= static_cast<unsigned>(attr >> 2 & 3) << 15;
        if (row_ == cursor_row_ && pos_ == cursor_col_) {
            const bool on = (cursor() & 2) || !(frame_ >> 3 & 1);
            if (on && !(cursor() & 1))
                o ^= kRvv;
            if (on && (cursor() & 1) && under)
                o |= kLten;
        }
        return o;
    }

    void show(unsigned o, Time delay) {
        o |= (pos_ >= chars() ? kHrtc : 0u) | (row_ >= rows() ? kVrtc : 0u);
        if (o == out_)
            return;
        const unsigned d = o ^ out_;
        if (d & 15)
            drive_bus(LC0, 4, o & 15, delay);
        if (d & 0x7f0)
            drive_bus(CC0, 7, o >> 4 & 0x7f, delay);
        const int pins[] = {VSP, LTEN, RVV, HLGT, GPA0, GPA1, LA0, LA1, HRTC, VRTC};
        for (int i = 0; i < 10; i++)
            if (d >> (11 + i) & 1)
                drive(pins[i], (o >> (11 + i) & 1) != 0, delay);
        out_ = o;
    }

    std::uint8_t param_[4] = {};
    std::uint8_t status_ = 0, cursor_col_ = 0, cursor_row_ = 0, pen_col_ = 0, pen_row_ = 0;
    int command_ = 0, expect_ = 0, pen_reads_ = 0;
    int burst_ = 1, space_ = 0, in_burst_ = 0, gap_ = 0;
    int pos_ = 0, line_ = 0, row_ = 0, frame_ = 0, attr_ = 0, row_attr_ = 0;
    int screen_row_ = 0, fill_ = -1, filled_ = 0, fifo_ = 0, pending_attr_ = -1;
    bool asking_ = false, done_ = false, held_ = false;
    bool frame_blank_ = false, row_ended_ = false, screen_done_ = false;
    std::array<Cell, 80> buf_[2];
    unsigned out_ = 0;
    bool reading_ = false, writing_ = false, dma_writing_ = false;
    Time write_start_ = 0;
    double k_ = 1;
};

} // namespace

THESEUS_MODULE("8275", Crt, kPins)
