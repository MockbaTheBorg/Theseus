// Memories that store whole pages: EEPROMs such as the 28C256 and flash chips that behave like one.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Bytes are loaded into a page buffer. When no further byte follows in time, the chip burns the page, and
// meanwhile reads return the complement of the last D7 and a toggling D6. Software data protection, the
// product codes and the locks of boot blocks work, but protection and locks are off again at the next
// power-up. The product codes by 12 V on A9 are not simulated.
#pragma once

#include <algorithm>
#include <initializer_list>
#include <string_view>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

struct PageFlashKind {
    const char *memory;        // its name in the memory viewer
    int address_bits;
    std::uint32_t page;
    bool keeps_rest;           // bytes of the page that were not loaded survive; otherwise they become FF
    int maker = -1, device = -1; // product codes
    std::uint32_t boot_block = 0; // size of the lockable blocks at both ends
    double load_us = 150;      // the next byte of a page must come within this time
    double burn_ms = 10, erase_ms = 20, identify_us = 10'000;
    double enable = 0.5, off = 50;  // OE to data as a part of the access time, the way to high impedance in ns
    double pulse = 100, setup = 50; // of a write, in ns
};

class PageFlash : public Module {
  public:
    PageFlash(const Params &p, const PageFlashKind &k, const char *const *names, int count)
        : kind_(k), mem_(std::size_t(1) << k.address_bits, 0xff), access_(p.num("access_ns", 150)) {
        auto pin = [&](std::string_view wanted) {
            for (int i = 0; i < count; i++)
                if (wanted == names[i])
                    return i;
            return -1;
        };
        a_ = pin("A0"), d_ = pin("D0"), ce_ = pin("CE"), oe_ = pin("OE"), we_ = pin("WE");
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_, piece_of(p.values));
    }

    void start() override {
        // Datasheets give maximums; the other corners are estimates.
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.7 : 0.4;
        t_access_ = ns(access_ * k_);
        t_oe_ = ns(access_ * kind_.enable * k_);
        t_off_ = ns(kind_.off * k_);
        for (int pin : {ce_, oe_, we_})
            sensitive(pin);
    }

    void on_change() override {
        const bool write = !bit(ce_) && !bit(we_) && bit(oe_);
        if (write && !writing_) {
            write_start_ = now();
            addr_ = static_cast<std::uint32_t>(bus(a_, kind_.address_bits));
            if (!bus_known(a_, kind_.address_bits))
                warn("address", "write to an undefined address");
        }
        if (!write && writing_)
            load();
        writing_ = write;

        const bool read = !bit(ce_) && !bit(oe_) && bit(we_);
        if (read != reading_) {
            reading_ = read;
            sensitive(a_, kind_.address_bits, read ? Edge::Both : Edge::None);
            if (!read)
                fill_bus(d_, 8, Level::Z, t_off_);
            else if (burning_ || !loaded_.empty())
                toggle_ ^= 0x40;
        }
        if (read)
            output();
    }

    void on_event(std::uint32_t tag) override {
        if (tag == LoadEnded) {
            if (!loaded_.empty() && !burning_ && now() >= last_load_ + load_time())
                burn();
        } else if (tag == Burnt) {
            burning_ = false;
            loaded_.clear();
            if (reading_)
                output();
        }
    }

    std::vector<MemoryView> memories() override { return {{kind_.memory, mem_, true, true}}; }

  private:
    enum : std::uint32_t { LoadEnded = 1, Burnt = 2 };
    struct Byte {
        std::uint32_t addr;
        std::uint8_t data;
    };

    Time load_time() const { return static_cast<Time>(kind_.load_us * kUs); }
    std::uint32_t size() const { return std::uint32_t(1) << kind_.address_bits; }

    void load() {
        require(now() - write_start_, ns(kind_.pulse), "write-pulse", "write pulse is too short");
        const auto v = static_cast<std::uint8_t>(
            sample(d_, 8, ns(kind_.setup), "write-setup", "data was not stable before the end of the write"));
        if (burning_) {
            warn("busy", "write ignored: the chip is still storing the previous one");
            return;
        }
        loaded_.push_back({addr_, v});
        last_load_ = now();
        schedule(load_time(), LoadEnded);
    }

    // Does the load begin with this command? The first chips look at fifteen address lines only.
    bool command(std::initializer_list<int> data) const {
        if (loaded_.size() < data.size())
            return false;
        static constexpr std::uint32_t kAddresses[] = {0x5555, 0x2aaa, 0x5555};
        std::size_t i = 0;
        for (int v : data) {
            if ((loaded_[i].addr & 0x7fff) != kAddresses[i % 3] || loaded_[i].data != v)
                return false;
            i++;
        }
        return true;
    }

    void busy_for(double nanoseconds) {
        burning_ = true;
        schedule(ns(nanoseconds * k_), Burnt);
    }

    // The block that contains this address: 1 is the first of the chip, 2 the last, 0 is none.
    int block(std::uint32_t addr) const {
        return addr < kind_.boot_block ? 1 : addr >= size() - kind_.boot_block ? 2 : 0;
    }

    void burn() {
        std::size_t first = 0;
        if (command({0xaa, 0x55, 0xa0})) {
            first = 3;
            protected_ = true;
        } else if (command({0xaa, 0x55, 0x80, 0xaa, 0x55, 0x20})) {
            first = 6;
            protected_ = false;
        } else if (kind_.maker >= 0 && command({0xaa, 0x55, 0x80, 0xaa, 0x55, 0x10})) {
            if (locked_)
                warn("locked", "the chip was not erased: a boot block is locked");
            else
                std::fill(mem_.begin(), mem_.end(), std::uint8_t(0xff));
            busy_for(kind_.erase_ms * 1e6);
            return;
        } else if (kind_.maker >= 0 && (command({0xaa, 0x55, 0x90}) || command({0xaa, 0x55, 0x80, 0xaa, 0x55, 0x60}))) {
            identifying_ = true;
            busy_for(kind_.identify_us * 1e3);
            return;
        } else if (kind_.maker >= 0 && command({0xaa, 0x55, 0xf0})) {
            identifying_ = false;
            busy_for(kind_.identify_us * 1e3);
            return;
        } else if (kind_.boot_block && command({0xaa, 0x55, 0x80, 0xaa, 0x55, 0x40}) && loaded_.size() > 6) {
            locked_ |= block(loaded_[6].addr);
            busy_for(20e6);
            return;
        } else if (protected_) {
            warn("protected", "write ignored: software data protection is on");
            if (kind_.maker >= 0)
                busy_for(kind_.burn_ms * 1e6); // flash chips go through the motions
            else
                loaded_.clear();
            return;
        }
        if (first < loaded_.size()) {
            const std::uint32_t page = loaded_.back().addr / kind_.page * kind_.page;
            if (locked_ & block(page)) {
                warn("locked", "write ignored: this boot block is locked");
                first = loaded_.size();
            } else if (!kind_.keeps_rest) {
                std::fill_n(mem_.begin() + page, kind_.page, std::uint8_t(0xff));
            }
            for (std::size_t i = first; i < loaded_.size(); i++) {
                if (loaded_[i].addr / kind_.page * kind_.page != page)
                    warn("page", "bytes of different pages were written together");
                mem_[page + loaded_[i].addr % kind_.page] = loaded_[i].data;
            }
        }
        busy_for(kind_.burn_ms * 1e6);
    }

    std::uint8_t product_code(std::uint32_t addr) const {
        if (addr & 2) // FE or FF tells whether a boot block is locked
            return !kind_.boot_block ? 0xff : static_cast<std::uint8_t>(0xfe | (locked_ & block(addr) ? 1 : 0));
        return static_cast<std::uint8_t>(addr & 1 ? kind_.device : kind_.maker);
    }

    void output() {
        if (!bus_known(a_, kind_.address_bits)) {
            fill_bus(d_, 8, Level::X, 0);
            warn("address", "read from an undefined address");
            return;
        }
        const auto addr = static_cast<std::uint32_t>(bus(a_, kind_.address_bits));
        std::uint8_t v = identifying_ ? product_code(addr) : mem_[addr];
        if (!loaded_.empty())
            v = static_cast<std::uint8_t>((~loaded_.back().data & 0x80) | toggle_ | (v & 0x3f));
        const Time select = std::max({newest_change(a_, kind_.address_bits), changed_at(ce_), changed_at(we_)});
        const Time ready = std::max({select + t_access_, changed_at(oe_) + t_oe_, now()});
        if (ready > now())
            drive_bus(d_, 8, v, 0, false);
        drive_bus(d_, 8, v, ready - now());
    }

    PageFlashKind kind_;
    std::vector<std::uint8_t> mem_;
    std::vector<Byte> loaded_;
    double access_, k_ = 1;
    int a_, d_, ce_, oe_, we_;
    Time t_access_ = 0, t_oe_ = 0, t_off_ = 0, write_start_ = 0, last_load_ = 0;
    std::uint32_t addr_ = 0;
    std::uint8_t toggle_ = 0;
    int locked_ = 0; // bits: first and last block
    bool writing_ = false, reading_ = false, burning_ = false, protected_ = false, identifying_ = false;
};

} // namespace theseus
