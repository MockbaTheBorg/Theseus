// Dynamic memories with one data bit. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Rows must be refreshed, by RAS alone, by any access, or by CAS before RAS on chips that can do that. Datasheets
// promise the contents for a few milliseconds only, which gives a warning. Real cells at room temperature hold them
// far longer, so bits are lost only after the time of the parameter `holds`. Times of the datasheets are maximums and
// minimums; the other corners are estimates.
#pragma once

#include <algorithm>
#include <vector>

#include "theseus/module.h"

namespace theseus {

struct DramTiming { // nanoseconds
    int grade;      // access time from RAS
    double cac;     // access time from CAS
    double aa = 0;  // and from the column address, where it matters
    double off, rp, ras, cas, rah, cah, dh, wp, cp;
};

struct DramKind {
    int address_pins;
    int refresh_bits;    // of the row address
    double refresh_ms;
    bool cas_before_ras; // has a counter of its own for the refresh
    double longest_us;   // that RAS may stay low
    std::vector<DramTiming> grades;
};

// Pins: the address lines, then D, Q, W, RAS, CAS.
class Dram : public Module {
  public:
    Dram(const Params &p, const DramKind &k)
        : kind_(k), mem_((std::size_t(1) << (2 * k.address_pins)) / 8), rows_(std::size_t(1) << k.refresh_bits) {
        const int grade = static_cast<int>(p.num("access_ns", k.grades.front().grade));
        for (const DramTiming &g : k.grades)
            if (g.grade >= grade || &g == &k.grades.back()) {
                t_ = g;
                break;
            }
        holds_ = static_cast<Time>(p.num("holds", 1) * 1e12);
        d_ = k.address_pins, q_ = d_ + 1, w_ = d_ + 2, ras_ = d_ + 3, cas_ = d_ + 4;
    }

    void start() override {
        speed_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.7 : 0.4;
        for (std::uint8_t &b : mem_)
            b = static_cast<std::uint8_t>(random());
        for (int pin : {ras_, cas_, w_})
            sensitive(pin);
        was_ras_ = !bit(ras_), was_cas_ = !bit(cas_), was_w_ = !bit(w_);
        ras_rose_ = cas_rose_ = -kSec;
        born_ = now();
    }

    void on_change() override {
        const bool ras = !bit(ras_), cas = !bit(cas_), w = !bit(w_);
        if (ras && !was_ras_)
            open_row(cas);
        if (!ras && was_ras_)
            close_row();
        if (cas && !was_cas_) {
            require(now() - cas_rose_, ns(t_.cp), "cas-precharge", "CAS was not high for long enough");
            cas_fell_ = now();
        }
        // The column counts once both are low, unless this is only a refresh.
        const bool active = ras && cas && open_;
        if (active && !active_)
            open_column(w);
        else if (active && w && !was_w_)
            store(); // late write: the output keeps the old bit
        if (active_ && !active)
            check_holds();
        if (!cas && was_cas_) {
            require(now() - cas_fell_, ns(t_.cas), "cas-pulse", "CAS was not low for long enough");
            cas_rose_ = now();
            if (driving_)
                drive(q_, Level::Z, ns(t_.off * speed_));
            driving_ = false;
        }
        if (!w && was_w_)
            require(now() - w_fell_, active || active_ ? ns(t_.wp) : 0, "write-pulse", "write pulse is too short");
        if (w && !was_w_)
            w_fell_ = now();
        active_ = active, was_ras_ = ras, was_cas_ = cas, was_w_ = w;
    }

    std::vector<MemoryView> memories() override { return {{"DRAM", mem_, true, false}}; }

  private:
    void open_row(bool cas) {
        require(now() - ras_rose_, ns(t_.rp), "ras-precharge", "RAS was not high for long enough");
        ras_fell_ = now();
        if (cycles_ < 8)
            cycles_++;
        if (cas && was_cas_) { // CAS before RAS
            if (kind_.cas_before_ras) {
                refresh(counter_);
                counter_ = (counter_ + 1) % rows_.size();
            }
            return; // others take it as the end of a hidden refresh without an address
        }
        row_ = static_cast<std::uint32_t>(sample(0, kind_.address_pins, 0, "row-address", "row address is undefined"));
        open_ = true;
        refresh(row_ % rows_.size());
    }
    void close_row() {
        require(now() - ras_fell_, ns(t_.ras), "ras-pulse", "RAS was not low for long enough");
        if (now() - ras_fell_ > ns(kind_.longest_us * 1e3) && open_)
            warn("ras-long", "RAS was low for longer than the chip allows", now() - ras_fell_, ns(kind_.longest_us * 1e3));
        ras_rose_ = now();
        open_ = false;
    }
    void refresh(std::size_t group) {
        Row &r = rows_[group];
        const Time idle = now() - r.last;
        if (r.used && idle > ns(kind_.refresh_ms * 1e6))
            warn("refresh", "a row was left without refresh for longer than the datasheet allows", idle,
                 ns(kind_.refresh_ms * 1e6));
        if (idle > holds_)
            for (std::size_t row = group; row < std::size_t(1) << kind_.address_pins; row += rows_.size())
                for (std::size_t i = 0, n = std::size_t(1) << kind_.address_pins >> 3; i < n; i++)
                    mem_[row * n + i] = static_cast<std::uint8_t>(random());
        r.last = now();
    }

    void open_column(bool w) {
        if (cycles_ < 8 || now() - born_ < 100 * kUs)
            warn("wake-up", "used before the pause of 100 us and 8 cycles of RAS that it needs after power-up");
        const Time moved = newest_change(0, kind_.address_pins);
        if (moved > ras_fell_)
            require(moved - ras_fell_, ns(t_.rah), "row-hold", "row address changed too soon after RAS");
        column_ = static_cast<std::uint32_t>(
            sample(0, kind_.address_pins, 0, "column-address", "column address is undefined"));
        opened_ = now();
        if (w) {
            store(); // early write: the output stays open
            return;
        }
        const bool v = cell() >> (column_ & 7) & 1;
        const Time ready = std::max({ras_fell_ + ns(t_.grade * speed_), now() + ns(t_.cac * speed_),
                                     moved + ns(t_.aa * speed_), now()});
        drive(q_, settling(v), 0);
        drive(q_, level(v), ready - now(), Strength::Strong, DelayMode::Transport);
        driving_ = true;
    }
    void store() {
        const bool v = sample(d_, 1, 0, "data-setup", "data was not stable when the write began");
        stored_ = now();
        std::uint8_t &c = cell();
        const auto mask = static_cast<std::uint8_t>(1 << (column_ & 7));
        c = static_cast<std::uint8_t>(v ? c | mask : c & ~mask);
        rows_[row_ % rows_.size()].used = true;
    }
    void check_holds() {
        const Time moved = newest_change(0, kind_.address_pins);
        if (moved > opened_)
            require(moved - opened_, ns(t_.cah), "column-hold", "column address changed too soon after CAS");
        if (stored_ >= opened_ && changed_at(d_) > stored_)
            require(changed_at(d_) - stored_, ns(t_.dh), "data-hold", "data changed too soon after the write began");
    }
    std::uint8_t &cell() { return mem_[((std::size_t(row_) << kind_.address_pins) + column_) >> 3]; }

    struct Row {
        Time last = 0;
        bool used = false;
    };
    DramKind kind_;
    DramTiming t_{};
    std::vector<std::uint8_t> mem_; // a bit each, rows after one another
    std::vector<Row> rows_;         // those that one refresh reaches together
    int d_, q_, w_, ras_, cas_, cycles_ = 0;
    double speed_ = 1;
    Time holds_, born_ = 0, ras_fell_ = 0, ras_rose_ = 0, cas_fell_ = 0, cas_rose_ = 0, w_fell_ = 0, opened_ = 0,
                 stored_ = -1;
    std::uint32_t row_ = 0, column_ = 0;
    std::size_t counter_ = 0;
    bool was_ras_ = false, was_cas_ = false, was_w_ = false, open_ = false, active_ = false, driving_ = false;
};

} // namespace theseus
