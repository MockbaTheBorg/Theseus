// EPROMs, read only. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

// Pins: addresses, D0 to D7, CE, OE, then those that only a programmer uses. Without kOe the pin after CE is
// one that a programmer uses, and CE alone turns the outputs on.
template <int kAddr, bool kOe = true> class Eprom : public Module {
    enum { A0 = 0, D0 = kAddr, CE = D0 + 8, OE };

  public:
    explicit Eprom(const Params &p) : mem_(1 << kAddr, 0xff), access_(p.num("access_ns", 200)), oe_(p.num("oe_ns", 75)) {
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_, piece_of(p.values));
    }

    void start() override {
        // Datasheets give maximums; the other corners are estimates.
        double k = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.7 : 0.4;
        t_access_ = ns(access_ * k);
        t_oe_ = ns(oe_ * k);
        t_off_ = ns(55 * k);
        sensitive(CE);
        if (kOe)
            sensitive(OE);
    }

    void on_change() override {
        if (bit(CE) || (kOe && bit(OE))) {
            if (driving_) {
                fill_bus(D0, 8, Level::Z, t_off_);
                sensitive(A0, kAddr, Edge::None);
            }
            driving_ = false;
            return;
        }
        if (!driving_)
            sensitive(A0, kAddr, Edge::Both);
        driving_ = true;
        if (!bus_known(A0, kAddr)) {
            fill_bus(D0, 8, Level::X, 0);
            schedule(ns(1)); // an address that is unknown for no time at all, while drivers hand over, is no read
            return;
        }
        Time addr = newest_change(A0, kAddr);
        Time ce = changed_at(CE) + (kOe ? t_access_ : t_oe_), oe = kOe ? changed_at(OE) + t_oe_ : 0;
        Time ready = std::max({addr + t_access_, ce, oe, now()});
        std::uint8_t v = mem_[bus(A0, kAddr)];
        if (ready > now())
            drive_bus(D0, 8, v, 0, false);
        drive_bus(D0, 8, v, ready - now());
    }

    void on_event(std::uint32_t) override {
        if (driving_ && !bus_known(A0, kAddr))
            warn("address", "read from an undefined address");
    }

    std::vector<MemoryView> memories() override { return {{"EPROM", mem_, false}}; }

  private:
    std::vector<std::uint8_t> mem_;
    double access_, oe_;
    Time t_access_ = 0, t_oe_ = 0, t_off_ = 0;
    bool driving_ = false;
};

} // namespace theseus
