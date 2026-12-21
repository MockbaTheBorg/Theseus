// Static RAM chips. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The chips differ in size, pins and timing: each module gives a list of pin names and a SramTiming, and this
// class finds its pins by name. CS2 and OE are optional.
#pragma once

#include <algorithm>
#include <string_view>
#include <vector>

#include "theseus/module.h"

namespace theseus {

// Datasheet limits in nanoseconds.
struct SramTiming {
    double access, select, enable, off; // address, chip select and OE to valid data, and the way to high impedance
    double write, setup;                // shortest write pulse, data before its end
};

class Sram : public Module {
  public:
    Sram(const char *const *names, int count, int address_bits, int data_bits, const SramTiming &t)
        : mem_(std::size_t(1) << address_bits), t_(t), n_addr_(address_bits), n_data_(data_bits) {
        auto pin = [&](std::string_view wanted) {
            for (int i = 0; i < count; i++)
                if (wanted == names[i])
                    return i;
            return -1;
        };
        a_ = pin("A0"), d_ = pin("D0"), cs_ = pin("CS"), cs2_ = pin("CS2"), oe_ = pin("OE"), we_ = pin("WE");
        if (cs_ < 0)
            cs_ = pin("CS1");
    }

    void start() override {
        for (auto &b : mem_) // contents are undefined at power-up
            b = static_cast<std::uint8_t>(random() & low_bits(n_data_));
        // Datasheets give maximums; the other corners are estimates.
        const double k = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.7 : 0.4;
        t_access_ = ns(t_.access * k);
        t_select_ = ns(t_.select * k);
        t_oe_ = ns(t_.enable * k);
        t_off_ = ns(t_.off * k);
        sensitive(cs_);
        if (cs2_ >= 0)
            sensitive(cs2_);
    }

    void on_change() override {
        const bool selected = !bit(cs_) && (cs2_ < 0 || bit(cs2_, false));
        const bool write = selected && !bit(we_), enabled = oe_ < 0 || !bit(oe_);
        if (selected != selected_) { // a deselected chip ignores everything else
            selected_ = selected;
            if (oe_ >= 0)
                sensitive(oe_, selected ? Edge::Both : Edge::None);
            sensitive(we_, selected ? Edge::Both : Edge::None);
        }
        if (const bool busy = write || (selected && enabled); busy != busy_) {
            busy_ = busy;
            sensitive(a_, n_addr_, busy ? Edge::Both : Edge::None);
        }

        if (write && writing_ && bus(a_, n_addr_) != write_addr_) {
            warn("write-address", "address changed during a write");
            write_addr_ = static_cast<std::uint32_t>(bus(a_, n_addr_));
        }
        if (write && !writing_) {
            write_start_ = now();
            write_addr_ = static_cast<std::uint32_t>(bus(a_, n_addr_));
            if (!bus_known(a_, n_addr_))
                warn("address", "write to an undefined address");
        }
        if (!write && writing_) { // data is stored when the write ends
            require(now() - write_start_, ns(t_.write), "write-pulse", "write pulse is too short");
            mem_[write_addr_] = static_cast<std::uint8_t>(
                sample(d_, n_data_, ns(t_.setup), "write-setup", "data was not stable before the end of the write"));
        }
        writing_ = write;

        if (!selected || write || !enabled) {
            if (driving_)
                fill_bus(d_, n_data_, Level::Z, t_off_);
            driving_ = false;
            return;
        }
        driving_ = true;
        if (!bus_known(a_, n_addr_)) {
            fill_bus(d_, n_data_, Level::X, 0);
            warn("address", "read from an undefined address");
            return;
        }
        const Time select = std::max(changed_at(cs_), cs2_ < 0 ? 0 : changed_at(cs2_));
        Time ready = std::max({newest_change(a_, n_addr_) + t_access_, changed_at(we_) + t_access_,
                               select + t_select_, now()});
        if (oe_ >= 0)
            ready = std::max(ready, changed_at(oe_) + t_oe_);
        const std::uint8_t v = mem_[bus(a_, n_addr_)];
        if (ready > now())
            drive_bus(d_, n_data_, v, 0, false);
        drive_bus(d_, n_data_, v, ready - now());
    }

    std::vector<MemoryView> memories() override { return {{"RAM", mem_, true}}; }

  private:
    std::vector<std::uint8_t> mem_;
    SramTiming t_;
    int n_addr_, n_data_, a_, d_, cs_, cs2_, oe_, we_;
    Time t_access_ = 0, t_select_ = 0, t_oe_ = 0, t_off_ = 0, write_start_ = 0;
    std::uint32_t write_addr_ = 0;
    bool selected_ = false, busy_ = false, writing_ = false, driving_ = false;
};

} // namespace theseus
