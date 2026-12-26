// An 80x24 VT100/ANSI screen. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The escape sequence handling is that of giga_display.h in RunCPM (https://github.com/MockbaTheBorg/RunCPM),
// which has the same author as Theseus.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class Vt100 {
  public:
    static constexpr int kCols = 80, kRows = 24;
    static constexpr std::uint8_t kDefault = 8; // colour; 0 to 7 are the ANSI colours
    struct Cell {
        std::uint8_t ch = ' ', fg = kDefault, bg = kDefault;
        bool bold = false, under = false, reverse = false;
    };
    using Row = std::array<Cell, kCols>;

    Vt100() { reset(); }
    void reset();
    void write(std::string_view);

    const Row &row(int r) const { return screen_[r]; }
    const std::vector<Row> &history() const { return history_; } // lines that scrolled off the top
    int cursor_row() const { return row_; }
    int cursor_col() const { return col_ < kCols ? col_ : kCols - 1; }
    bool cursor_on() const { return cursor_on_; }
    bool application_keys() const { return application_keys_; } // arrow keys send ESC O

    std::string take_answers(); // replies to status requests, to be sent back
    // New line mode: a line feed also goes to the start of the line. This sets it at reset; ESC [20h and
    // ESC [20l change it.
    void set_new_line(bool on) { new_line_ = new_line_at_reset_ = on; }

  private:
    void put(std::uint8_t);
    void escape(std::uint8_t);
    void csi(std::uint8_t);
    void attributes();
    void clear(int r0, int c0, int r1, int c1);
    void scroll(int top, int bottom, bool up);
    void line_feed();
    void reverse_line_feed();
    int par(int i, int def) const { return i < count_ && pars_[i] ? pars_[i] : def; }

    std::array<Row, kRows> screen_;
    std::vector<Row> history_;
    int row_ = 0, col_ = 0, top_ = 0, bottom_ = kRows - 1;
    Cell pen_, saved_pen_;
    int saved_row_ = 0, saved_col_ = 0;
    bool cursor_on_ = true, application_keys_ = false, new_line_ = false, new_line_at_reset_ = false;
    enum { Normal, Escape, Csi, Skip } state_ = Normal;
    static constexpr int kPars = 8;
    int pars_[kPars] = {}, count_ = 0;
    bool private_ = false;
    std::string answers_;
};
