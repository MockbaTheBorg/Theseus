// Flash memories with the JEDEC command set. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Single bytes are programmed and whole sectors erased. Programming only turns ones into zeros. While the chip
// works, reads return the complement of D7 and a toggling D6. Locks of boot blocks are off again at the next
// power-up. Product codes by 12 V on A9, and what 12 V does on other pins, are not simulated.
#pragma once

#include <algorithm>
#include <string_view>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

struct FlashKind {
    int address_bits;
    std::uint32_t command_mask;   // address lines that commands look at
    int maker, device;
    Delay program, erase, erase_chip; // in nanoseconds
    std::uint32_t sector;         // size of a sector, when all are equal
    std::uint32_t boot_block = 0; // at the end of the chip; lockable by command
    bool amd = false;             // several sectors in one erase, suspend, resume, and the failure flag D5
    double enable = 0.5, off = 30;  // OE to data as a part of the access time, the way to high impedance in ns
    double pulse = 40, setup = 30;  // of a write, in ns
    // Where sectors differ: the first address of each, ending with the size of the chip.
    std::vector<std::uint32_t> sectors = {};
};

class Flash : public Module {
  public:
    Flash(const Params &p, const FlashKind &k, const char *const *names, int count)
        : kind_(k), mem_(std::size_t(1) << k.address_bits, 0xff), access_(p.num("access_ns", 70)) {
        auto pin = [&](std::string_view wanted) {
            for (int i = 0; i < count; i++)
                if (wanted == names[i])
                    return i;
            return -1;
        };
        a_ = pin("A0"), d_ = pin("D0"), ce_ = pin("CE"), oe_ = pin("OE"), we_ = pin("WE"), reset_ = pin("RESET");
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_, piece_of(p.values));
        if (kind_.sectors.empty())
            for (std::uint32_t a = 0; a <= mem_.size(); a += kind_.sector)
                kind_.sectors.push_back(a);
        chosen_.resize(kind_.sectors.size() - 1);
    }

    void start() override {
        // Datasheets give maximums of the read times; the other corners are estimates.
        const double k = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.7 : 0.4;
        t_access_ = ns(access_ * k);
        t_oe_ = ns(access_ * kind_.enable * k);
        t_off_ = ns(kind_.off * k);
        for (int pin : {ce_, oe_, we_, reset_})
            if (pin >= 0)
                sensitive(pin);
    }

    void on_change() override {
        const bool held = reset_ >= 0 && !bit(reset_);
        if (held && !held_) {
            if (job_ != Job::None)
                warn("aborted", "RESET stopped the chip while it was storing data");
            job_ = Job::None;
            serial_++;
            step_ = 0;
            identifying_ = suspended_ = failed_ = false;
        }
        held_ = held;
        const bool write = !held && !bit(ce_) && !bit(we_) && bit(oe_);
        if (write && !writing_) {
            write_start_ = now();
            addr_ = static_cast<std::uint32_t>(bus(a_, kind_.address_bits));
            if (!bus_known(a_, kind_.address_bits))
                warn("address", "write to an undefined address");
        }
        if (!write && writing_ && !held)
            finish_write();
        writing_ = write;

        const bool read = !held && !bit(ce_) && !bit(oe_) && bit(we_);
        if (read != reading_) {
            reading_ = read;
            sensitive(a_, kind_.address_bits, read ? Edge::Both : Edge::None);
            if (!read)
                fill_bus(d_, 8, Level::Z, t_off_);
            else if (job_ != Job::None)
                toggle_ ^= 0x40;
        }
        if (read)
            output();
    }

    void on_event(std::uint32_t tag) override {
        if (tag >> 2 != (serial_ & 0x3fffffff))
            return; // of a job that has been stopped
        switch (tag & 3) {
        case Finished:
            finish_job();
            break;
        case Begin:
            begin_erase();
            break;
        case TooLong:
            failed_ = true;
            break;
        }
        if (reading_)
            output();
    }

    std::vector<MemoryView> memories() override { return {{"FLASH", mem_, true, true}}; }

  private:
    enum class Job { None, Program, Waiting, EraseSectors, EraseChip };
    enum : std::uint32_t { Finished = 0, Begin = 1, TooLong = 2 };

    void after(Time delay, std::uint32_t what) { schedule(delay, (serial_ & 0x3fffffff) << 2 | what); }
    Time erase_time() const {
        const auto n = std::max<std::ptrdiff_t>(1, std::count(chosen_.begin(), chosen_.end(), true));
        return kind_.erase.at(corner()) * n;
    }
    std::size_t sector_of(std::uint32_t addr) const {
        return static_cast<std::size_t>(std::upper_bound(kind_.sectors.begin(), kind_.sectors.end(), addr) -
                                        kind_.sectors.begin()) - 1;
    }
    bool is_locked(std::uint32_t addr) const { return locked_ && addr >= mem_.size() - kind_.boot_block; }

    void finish_write() {
        require(now() - write_start_, ns(kind_.pulse), "write-pulse", "write pulse is too short");
        const auto v = static_cast<std::uint8_t>(
            sample(d_, 8, ns(kind_.setup), "write-setup", "data was not stable before the end of the write"));
        switch (job_) {
        case Job::None:
            write(v);
            break;
        case Job::Waiting: // more sectors may follow
            if (v == 0x30) {
                chosen_[sector_of(addr_)] = true;
                serial_++;
                after(50 * kUs, Begin);
            } else if (v == 0xb0) {
                suspend();
            } else {
                warn("erase-cancelled", "another command cancelled the erase before it had begun");
                job_ = Job::None;
                serial_++;
            }
            break;
        default:
            if (failed_ && v == 0xf0) {
                job_ = Job::None;
                failed_ = false;
                serial_++;
            } else if (kind_.amd && job_ == Job::EraseSectors && v == 0xb0) {
                suspend();
            } else {
                warn("busy", "write ignored: the chip is still storing the previous one");
            }
        }
    }

    // Commands are up to six writes long; step_ counts the correct ones.
    void write(std::uint8_t v) {
        const std::uint32_t mask = kind_.command_mask, at = addr_ & mask;
        const bool first = at == (0x5555 & mask), second = at == (0x2aaa & mask);
        switch (step_) {
        case 3: // the byte to program
            step_ = 0;
            program(v);
            return;
        case 0:
        case 4:
            if (first && v == 0xaa)
                step_++;
            else
                give_up(v);
            return;
        case 1:
        case 5:
            if (second && v == 0x55)
                step_++;
            else
                give_up(v);
            return;
        case 2:
            step_ = 0;
            if (first && v == 0xa0)
                step_ = 3;
            else if (first && v == 0x80)
                step_ = 4;
            else if (first && v == 0x90)
                identifying_ = true;
            else
                give_up(v);
            return;
        case 6:
            step_ = 0;
            if (first && v == 0x10 && !suspended_)
                erase_chip();
            else if (v == 0x30 && !suspended_)
                erase_sector();
            else if (first && v == 0x40 && kind_.boot_block)
                locked_ = true;
            else
                give_up(v);
        }
    }
    void give_up(std::uint8_t v) {
        step_ = 0;
        if (v == 0xf0) {
            identifying_ = false;
        } else if (suspended_ && v == 0x30) {
            suspended_ = false;
            job_ = Job::EraseSectors;
            serial_++;
            after(left_, Finished);
        } else {
            warn("command", "a write that is part of no command was ignored");
        }
    }

    void program(std::uint8_t v) {
        if (is_locked(addr_) || (suspended_ && chosen_[sector_of(addr_)])) {
            warn("locked", "write ignored: this block is locked or being erased");
            return;
        }
        const std::uint8_t old = mem_[addr_];
        mem_[addr_] = old & v;
        last_ = v;
        job_ = Job::Program;
        serial_++;
        if (mem_[addr_] != v) {
            warn("not-erased", "programming cannot turn a zero into a one; erase the sector first");
            if (kind_.amd) { // it goes on trying, until a reset command
                after(ns(kind_.program.max), TooLong);
                return;
            }
        }
        after(kind_.program.at(corner()), Finished);
    }

    void erase_chip() {
        last_ = 0xff;
        job_ = Job::EraseChip;
        serial_++;
        after(kind_.erase_chip.at(corner()), Finished);
    }
    void erase_sector() {
        if (is_locked(addr_)) {
            warn("locked", "erase ignored: the boot block is locked");
            return;
        }
        std::fill(chosen_.begin(), chosen_.end(), false);
        chosen_[sector_of(addr_)] = true;
        last_ = 0xff;
        job_ = Job::Waiting;
        serial_++;
        if (kind_.amd)
            after(50 * kUs, Begin);
        else
            begin_erase();
    }
    void begin_erase() {
        job_ = Job::EraseSectors;
        job_ends_ = now() + erase_time();
        after(erase_time(), Finished);
    }
    void suspend() {
        left_ = job_ == Job::Waiting ? erase_time() : job_ends_ - now();
        job_ = Job::None;
        suspended_ = true;
        serial_++;
    }
    void finish_job() {
        if (job_ == Job::EraseChip)
            std::fill(mem_.begin(), mem_.end() - (locked_ ? kind_.boot_block : 0), std::uint8_t(0xff));
        if (job_ == Job::EraseSectors)
            for (std::size_t i = 0; i < chosen_.size(); i++)
                if (chosen_[i])
                    std::fill(mem_.begin() + kind_.sectors[i], mem_.begin() + kind_.sectors[i + 1], std::uint8_t(0xff));
        job_ = Job::None;
    }

    std::uint8_t product_code(std::uint32_t addr) const {
        if (addr & 2)
            return locked_; // whether the boot block is locked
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
        if (job_ != Job::None)
            v = static_cast<std::uint8_t>((~last_ & 0x80) | toggle_ | failed_ << 5 | (job_ >= Job::EraseSectors) << 3);
        else if (suspended_ && !identifying_ && chosen_[sector_of(addr)])
            v = 0x80;
        const Time select = std::max({newest_change(a_, kind_.address_bits), changed_at(ce_), changed_at(we_)});
        const Time ready = std::max({select + t_access_, changed_at(oe_) + t_oe_, now()});
        if (ready > now())
            drive_bus(d_, 8, v, 0, false);
        drive_bus(d_, 8, v, ready - now());
    }

    FlashKind kind_;
    std::vector<std::uint8_t> mem_;
    std::vector<bool> chosen_; // sectors to erase
    double access_;
    int a_, d_, ce_, oe_, we_, reset_;
    Time t_access_ = 0, t_oe_ = 0, t_off_ = 0, write_start_ = 0, job_ends_ = 0, left_ = 0;
    Job job_ = Job::None;
    std::uint32_t addr_ = 0, serial_ = 0;
    std::uint8_t toggle_ = 0, last_ = 0;
    int step_ = 0;
    bool writing_ = false, reading_ = false, held_ = false, identifying_ = false, suspended_ = false, failed_ = false,
         locked_ = false;
};

} // namespace theseus
