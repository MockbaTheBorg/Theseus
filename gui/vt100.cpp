// See vt100.h. SPDX-License-Identifier: AGPL-3.0-or-later
#include "vt100.h"

#include <algorithm>
#include <utility>

namespace {
constexpr std::size_t kHistory = 2000;
}

void Vt100::reset() {
    pen_ = {};
    saved_pen_ = {};
    top_ = 0;
    bottom_ = kRows - 1;
    row_ = col_ = saved_row_ = saved_col_ = 0;
    cursor_on_ = true;
    application_keys_ = false;
    new_line_ = new_line_at_reset_;
    state_ = Normal;
    clear(0, 0, kRows - 1, kCols - 1);
}

std::string Vt100::take_answers() { return std::exchange(answers_, {}); }

void Vt100::write(std::string_view s) {
    for (char c : s)
        put(static_cast<std::uint8_t>(c));
}

// Clears in reading order, both ends included. Erased cells keep the current colours only.
void Vt100::clear(int r0, int c0, int r1, int c1) {
    Cell blank;
    blank.fg = pen_.fg;
    blank.bg = pen_.bg;
    for (int r = r0; r <= r1; r++)
        for (int c = r == r0 ? c0 : 0; c <= (r == r1 ? c1 : kCols - 1); c++)
            screen_[r][c] = blank;
}

void Vt100::scroll(int top, int bottom, bool up) {
    if (up) {
        if (top == 0 && bottom == kRows - 1) {
            if (history_.size() >= kHistory)
                history_.erase(history_.begin(), history_.begin() + kHistory / 10);
            history_.push_back(screen_[0]);
        }
        std::move(screen_.begin() + top + 1, screen_.begin() + bottom + 1, screen_.begin() + top);
    } else {
        std::move_backward(screen_.begin() + top, screen_.begin() + bottom, screen_.begin() + bottom + 1);
    }
    const int r = up ? bottom : top;
    clear(r, 0, r, kCols - 1);
}

void Vt100::line_feed() {
    if (row_ == bottom_)
        scroll(top_, bottom_, true);
    else if (row_ < kRows - 1)
        row_++;
}

void Vt100::reverse_line_feed() {
    if (row_ == top_)
        scroll(top_, bottom_, false);
    else if (row_ > 0)
        row_--;
}

void Vt100::put(std::uint8_t ch) {
    switch (state_) {
    case Skip: // second byte of ESC ( ) # etc.
        state_ = Normal;
        return;
    case Escape:
        escape(ch);
        return;
    case Csi:
        if (ch >= '0' && ch <= '9') {
            count_ = std::max(count_, 1);
            if (count_ <= kPars)
                pars_[count_ - 1] = std::min(pars_[count_ - 1] * 10 + (ch - '0'), 9999);
        } else if (ch == ';') {
            count_ = std::min(std::max(count_, 1) + 1, kPars + 1);
            if (count_ <= kPars)
                pars_[count_ - 1] = 0;
        } else if (ch == '?') {
            private_ = true;
        } else if (ch >= 0x40 && ch <= 0x7e) {
            state_ = Normal;
            count_ = std::min(count_, kPars);
            csi(ch);
        } else if (ch == 0x18 || ch == 0x1a) { // CAN and SUB abort the sequence
            state_ = Normal;
        }
        return;
    case Normal:
        break;
    }
    switch (ch) {
    case 0x1b:
        state_ = Escape;
        break;
    case '\r':
        col_ = 0;
        break;
    case '\n':
    case 0x0b:
    case 0x0c:
        if (new_line_)
            col_ = 0;
        line_feed();
        break;
    case '\b':
        col_ = std::max(std::min(col_, kCols - 1) - 1, 0);
        break;
    case '\t':
        col_ = std::min((col_ + 8) & ~7, kCols - 1);
        break;
    default:
        if (ch < 0x20 || ch == 0x7f)
            break;
        if (col_ >= kCols) { // the wrap waits for the next character
            col_ = 0;
            line_feed();
        }
        screen_[row_][col_] = pen_;
        screen_[row_][col_].ch = ch;
        col_++;
    }
}

void Vt100::escape(std::uint8_t ch) {
    state_ = Normal;
    switch (ch) {
    case '[':
        state_ = Csi;
        count_ = 0;
        private_ = false;
        std::fill(std::begin(pars_), std::end(pars_), 0);
        break;
    case '7':
        saved_row_ = row_;
        saved_col_ = col_;
        saved_pen_ = pen_;
        break;
    case '8':
        row_ = saved_row_;
        col_ = saved_col_;
        pen_ = saved_pen_;
        break;
    case 'D':
        line_feed();
        break;
    case 'M':
        reverse_line_feed();
        break;
    case 'E':
        col_ = 0;
        line_feed();
        break;
    case 'c':
        reset();
        break;
    case 'Z':
        answers_ += "\x1b[?1;0c";
        break;
    case '(':
    case ')':
    case '#':
    case '%':
        state_ = Skip;
        break;
    default:
        break;
    }
}

void Vt100::csi(std::uint8_t cmd) {
    const int n = par(0, 1), col = std::min(col_, kCols - 1);
    if (private_) {
        if (cmd == 'h' || cmd == 'l')
            for (int i = 0; i < count_; i++) {
                if (pars_[i] == 25)
                    cursor_on_ = cmd == 'h';
                if (pars_[i] == 1)
                    application_keys_ = cmd == 'h';
            }
        return;
    }
    if (cmd == 'h' || cmd == 'l')
        for (int i = 0; i < count_; i++)
            if (pars_[i] == 20)
                new_line_ = cmd == 'h';
    auto row_to = [&](int r) { row_ = std::clamp(r, 0, kRows - 1); };
    auto col_to = [&](int c) { col_ = std::clamp(c, 0, kCols - 1); };
    const bool inside = row_ >= top_ && row_ <= bottom_;
    Row &line = screen_[row_];
    Cell blank;
    blank.fg = pen_.fg;
    blank.bg = pen_.bg;
    switch (cmd) {
    case 'H':
    case 'f':
        row_to(par(0, 1) - 1);
        col_to(par(1, 1) - 1);
        break;
    case 'A':
        row_ = std::max(row_ - n, row_ >= top_ ? top_ : 0);
        break;
    case 'B':
        row_ = std::min(row_ + n, row_ <= bottom_ ? bottom_ : kRows - 1);
        break;
    case 'C':
        col_to(col + n);
        break;
    case 'D':
        col_to(col - n);
        break;
    case 'E':
        row_to(row_ + n);
        col_ = 0;
        break;
    case 'F':
        row_to(row_ - n);
        col_ = 0;
        break;
    case 'G':
    case '`':
        col_to(n - 1);
        break;
    case 'd':
        row_to(n - 1);
        break;
    case 'J':
        if (par(0, 0) == 0)
            clear(row_, col, kRows - 1, kCols - 1);
        else if (par(0, 0) == 1)
            clear(0, 0, row_, col);
        else
            clear(0, 0, kRows - 1, kCols - 1);
        break;
    case 'K':
        clear(row_, par(0, 0) == 0 ? col : 0, row_, par(0, 0) == 1 ? col : kCols - 1);
        break;
    case 'L':
    case 'M':
        if (inside)
            for (int i = 0; i < std::min(n, bottom_ - row_ + 1); i++)
                scroll(row_, bottom_, cmd == 'M');
        col_ = 0;
        break;
    case '@': {
        const int k = std::min(n, kCols - col);
        std::move_backward(line.begin() + col, line.end() - k, line.end());
        std::fill_n(line.begin() + col, k, blank);
        break;
    }
    case 'P': {
        const int k = std::min(n, kCols - col);
        std::move(line.begin() + col + k, line.end(), line.begin() + col);
        std::fill_n(line.end() - k, k, blank);
        break;
    }
    case 'X':
        clear(row_, col, row_, std::min(col + n - 1, kCols - 1));
        break;
    case 'r': {
        const int t = par(0, 1) - 1, b = par(1, kRows) - 1;
        const bool good = t < b && b < kRows;
        top_ = good ? t : 0;
        bottom_ = good ? b : kRows - 1;
        row_ = col_ = 0;
        break;
    }
    case 's':
        saved_row_ = row_;
        saved_col_ = col_;
        break;
    case 'u':
        row_ = saved_row_;
        col_ = saved_col_;
        break;
    case 'm':
        attributes();
        break;
    case 'n':
        if (par(0, 0) == 5)
            answers_ += "\x1b[0n";
        if (par(0, 0) == 6)
            answers_ += "\x1b[" + std::to_string(row_ + 1) + ";" + std::to_string(col + 1) + "R";
        break;
    case 'c':
        answers_ += "\x1b[?1;0c";
        break;
    default:
        break;
    }
}

void Vt100::attributes() {
    for (int i = 0; i < std::max(count_, 1); i++) {
        const int p = pars_[i];
        if (p == 0)
            pen_ = {};
        else if (p == 1 || p == 5) // blink shows as bold
            pen_.bold = true;
        else if (p == 4)
            pen_.under = true;
        else if (p == 7)
            pen_.reverse = true;
        else if (p == 22 || p == 25)
            pen_.bold = false;
        else if (p == 24)
            pen_.under = false;
        else if (p == 27)
            pen_.reverse = false;
        else if (p >= 30 && p <= 37)
            pen_.fg = static_cast<std::uint8_t>(p - 30);
        else if (p == 39)
            pen_.fg = kDefault;
        else if (p >= 40 && p <= 47)
            pen_.bg = static_cast<std::uint8_t>(p - 40);
        else if (p == 49)
            pen_.bg = kDefault;
    }
}
