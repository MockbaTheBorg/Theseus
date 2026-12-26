// WD37C65C floppy disk controller: the command set of the µPD765A with the data separator, the Operations
// Register and the Control Register of a PC AT inside. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the Western Digital datasheet of 1991. After RST the chip is in its base mode, as a µPD765A whose
// drive selects come from the unit of each command. A write to the Operations Register (LDOR) puts it in AT
// mode: then DS1, DS2, MO1 and MO2 come from that register, its bit 2 is a soft reset, and bit 3 lets IRQ and
// DMA out and lets DACK in. The Control Register (LDCR) chooses the data rate. TC ends a transfer; in AT mode
// only while DACK is low.
//
// The commands: SPECIFY, SENSE DRIVE STATUS, SENSE INTERRUPT STATUS, SEEK, RECALIBRATE, READ DATA, READ
// DELETED DATA, WRITE DATA, WRITE DELETED DATA, READ ID and FORMAT A TRACK, in MFM. READ A TRACK, the SCAN
// commands and FM are taken as invalid commands. The drive is always ready, as in the datasheet.
//
// The data separator measures the time between falling edges of RDD in cells of the data rate, and writing
// sends a falling edge on WD for each flux transition, as wide as a quarter of a cell. Precompensation is
// left out. The chip keeps its own time: the clocks on CLK1 and CLK2 are not looked at, and the data rates
// are those of a 16 MHz clock on CLK1. The head load and unload times are not waited for.
#include <array>
#include <deque>
#include <vector>

#include "../mfm.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

enum {
    RD, WR, CS, A0, DACK, TC, DB0, DMA = DB0 + 8, IRQ, LDOR, LDCR, RST, RDD, CLK2, DRV, CLK1, PCVAL, HS, WE, WD,
    DIRC, STEP, DS1, GND, DS2, MO1, MO2, HDL, RWC, WP, TR00, IDX, VCC
};
const char *const kPins[] = {"RD",   "WR",   "CS",  "A0",  "DACK", "TC",  "DB0",  "DB1",  "DB2",  "DB3",  "DB4",
                             "DB5",  "DB6",  "DB7", "DMA", "IRQ",  "LDOR", "LDCR", "RST",  "RDD",  "CLK2", "DRV",
                             "CLK1", "PCVAL", "HS", "WE",  "WD",   "DIRC", "STEP", "DS1",  "GND",  "DS2",  "MO1",
                             "MO2",  "HDL",  "RWC", "WP",  "TR00", "IDX",  "VCC"};

// Status bits
constexpr std::uint8_t kRqm = 0x80, kDio = 0x40, kExm = 0x20, kCb = 0x10;
constexpr std::uint8_t kAbnormal = 0x40, kInvalid = 0x80, kSeekEnd = 0x20, kEquipment = 0x10;
constexpr std::uint8_t kEndOfCylinder = 0x80, kDataError = 0x20, kOverrun = 0x10, kNoData = 0x04,
                       kNotWritable = 0x02, kMissingAddress = 0x01;
constexpr std::uint8_t kControlMark = 0x40, kDataErrorInData = 0x20, kWrongCylinder = 0x10, kBadCylinder = 0x02,
                       kMissingData = 0x01;

enum Tag : std::uint32_t { kStepTick = 1, kStepEnd, kWriteStart, kWriteByte };

class Fdc : public Module {
  public:
    explicit Fdc(const Params &) {}

    void start() override {
        for (const int pin : {RD, WR, CS, DACK, TC, LDOR, LDCR, RST})
            sensitive(pin);
        sensitive(IDX, Edge::Fall);
        fill_bus(DB0, 8, Level::Z, 0);
        for (const int pin : {DMA, IRQ})
            drive(pin, Level::Z, 0);
        for (const int pin : {HS, WE, WD, DIRC, STEP, DS1, DS2, MO1, MO2, HDL, RWC})
            drive(pin, Level::Z, 0);
        hard_reset();
    }

    void on_change() override {
        if (bit(RST)) {
            if (!held_) {
                held_ = true;
                hard_reset();
            }
            return;
        }
        held_ = false;
        if (changed(IDX) && !bit(IDX))
            on_index();
        if (changed(RDD) && !bit(RDD))
            on_flux();
        bus();
        if (phase_ == Phase::Exec && bit(TC) && (!at_mode_ || (!bit(DACK) && (dor_ & 8))))
            tc_ = true;
    }

    void on_event(std::uint32_t tag) override {
        const bool seeking = (tag & 7) == kStepTick || (tag & 7) == kStepEnd;
        if (tag >> 3 != (seeking ? seek_serial_ : serial_))
            return; // of a command that has ended
        switch (tag & 7) {
        case kStepTick:
            step_tick();
            break;
        case kStepEnd:
            drive(STEP, Level::Z, 0);
            break;
        case kWriteStart:
            begin_writing();
            break;
        case kWriteByte:
            write_byte();
            break;
        }
    }

  private:
    enum class Phase { Command, Exec, Result };
    enum class Op { None, Read, Write, ReadId, Format };
    enum class Look { Id, IdField, DataMark, DataField, Gap, Writing, Index };

    // ---------------------------------------------------------------- the bus of the host
    void bus() {
        const bool dack = !bit(DACK) && (!at_mode_ || (dor_ & 8));
        const bool read = !bit(RD) && (!bit(CS) || dack);
        if (read && !reading_) {
            reading_ = true;
            data_read_ = dack || bit(A0);
            if (base_pending_)
                enter_base(); // the first access after RST
            const std::uint8_t v = data_read_ ? read_data() : msr();
            drive_bus(DB0, 8, v, Delay{30, 60, 90}.at(corner())); // tRD; below the maximum: estimates
        } else if (!read && reading_) {
            reading_ = false;
            fill_bus(DB0, 8, Level::Z, Delay{10, 35, 65}.at(corner())); // tDF
            if (data_read_)
                took_data();
        }
        const bool write = !bit(WR) && (!bit(CS) || dack || !bit(LDOR) || !bit(LDCR));
        if (write && !writing_bus_) {
            writing_bus_ = true;
            target_ = !bit(LDOR) ? Target::Dor : !bit(LDCR) ? Target::Ccr : (dack || bit(A0)) ? Target::Data
                                                                                               : Target::Msr;
        } else if (!write && writing_bus_) {
            writing_bus_ = false;
            const auto v = static_cast<std::uint8_t>(
                sample(DB0, 8, ns(50), "data-setup", "the data changed less than 50 ns before WR rose"));
            switch (target_) {
            case Target::Dor:
                write_dor(v);
                break;
            case Target::Ccr:
                ccr_ = v & 3;
                break;
            case Target::Data:
                if (base_pending_)
                    enter_base();
                write_data(v);
                break;
            case Target::Msr:
                break; // power-down mode, which is not simulated
            }
        }
    }

    std::uint8_t msr() const {
        if (soft_reset_)
            return 0;
        std::uint8_t m = seeking_;
        switch (phase_) {
        case Phase::Command:
            m |= kRqm | (command_.empty() ? 0 : kCb);
            break;
        case Phase::Exec:
            m |= kCb | (dma_ ? 0 : kExm);
            if (op_ == Op::Write || op_ == Op::Format)
                m |= wants_byte() && !dma_ ? kRqm : 0;
            else
                m |= has_byte_ && !dma_ ? kRqm | kDio : kDio;
            break;
        case Phase::Result:
            m |= kRqm | kDio | kCb;
            break;
        }
        return m;
    }

    std::uint8_t read_data() const {
        if (phase_ == Phase::Result)
            return result_[result_at_];
        if (phase_ == Phase::Exec && op_ != Op::Write && op_ != Op::Format)
            return byte_;
        return 0xff;
    }

    void took_data() {
        if (phase_ == Phase::Result) {
            irq(false);
            if (++result_at_ >= result_.size())
                idle();
        } else if (phase_ == Phase::Exec && has_byte_) {
            has_byte_ = false;
            requests();
        }
    }

    void write_data(std::uint8_t v) {
        if (phase_ == Phase::Exec) {
            if ((op_ == Op::Write || op_ == Op::Format) && wants_byte()) {
                buffer_.push_back(v);
                requests();
            }
            return;
        }
        if (phase_ != Phase::Command)
            return;
        command_.push_back(v);
        if (command_.size() >= length(command_[0]))
            execute();
    }

    // ---------------------------------------------------------------- registers and modes
    void hard_reset() {
        at_mode_ = false;
        base_pending_ = true;
        dor_ = 0;
        ccr_ = 2; // 250 kb/s
        reset_engine();
        soft_reset_ = true; // until the first access
        outputs();
    }

    void enter_base() {
        base_pending_ = false;
        soft_reset_ = false;
        polls_ready();
        outputs();
    }

    void write_dor(std::uint8_t v) {
        at_mode_ = true;
        base_pending_ = false;
        const bool reset = !(v & 4);
        dor_ = v;
        if (reset && !soft_reset_) {
            soft_reset_ = true;
            reset_engine();
        } else if (!reset && soft_reset_) {
            soft_reset_ = false;
            polls_ready();
        }
        outputs();
    }

    // After a reset the chip finds all four drives ready, and asks for an interrupt for each.
    void polls_ready() {
        pending_.clear();
        for (int u = 0; u < 4; u++)
            pending_.push_back({static_cast<std::uint8_t>(0xc0 | u), pcn_[u]});
        irq_pending();
    }

    void reset_engine() {
        serial_++;
        seek_serial_++;
        phase_ = Phase::Command;
        op_ = Op::None;
        command_.clear();
        pending_.clear();
        seeking_ = 0;
        for (auto &s : seek_)
            s = {};
        has_byte_ = false;
        buffer_.clear();
        writer_.clear();
        listen(false);
        irq_ = false;
        drive(WE, Level::Z, 0);
        drive(WD, Level::Z, 0);
        drive(STEP, Level::Z, 0);
        drive(HDL, Level::Z, 0);
    }

    void idle() {
        phase_ = Phase::Command;
        op_ = Op::None;
        command_.clear();
        drive(HDL, Level::Z, 0);
        outputs();
    }

    // The data rate in bits per second, from the Control Register and DRV.
    double rate() const {
        switch (ccr_) {
        case 0:
            return 500e3;
        case 1:
            return bit(DRV) ? 300e3 : 250e3;
        default:
            return 250e3;
        }
    }
    Time cell() const { return static_cast<Time>(1e12 / rate() / 2); }
    Time mcy() const { return static_cast<Time>(1e12 / rate() / 16); } // the period of the internal clock

    void outputs() {
        auto low = [](bool on) { return on ? Level::Low : Level::Z; };
        if (at_mode_) {
            drive(DS1, low((dor_ & 3) == 0 && dor_ & 0x10), ns(50));
            drive(DS2, low((dor_ & 3) == 1 && dor_ & 0x20), ns(50));
            drive(MO1, low(dor_ & 0x10), ns(50));
            drive(MO2, low(dor_ & 0x20), ns(50));
            drive(RWC, low(ccr_ == 1), ns(50)); // RPM: low for the slower rates of two-speed drives
        } else {
            drive(DS1, low(!soft_reset_ && unit_ == 0), ns(50));
            drive(DS2, low(!soft_reset_ && unit_ == 1), ns(50));
            drive(MO1, low(!soft_reset_ && unit_ == 2), ns(50)); // DS3
            drive(MO2, low(!soft_reset_ && unit_ == 3), ns(50)); // DS4
            drive(RWC, Level::Z, ns(50));
        }
        const bool out = !at_mode_ || (dor_ & 8);
        drive(IRQ, out ? level(irq_ || (phase_ == Phase::Exec && !dma_ && (msr() & kRqm))) : Level::Z, ns(150));
        drive(DMA, out ? level(phase_ == Phase::Exec && dma_ && (has_byte_ || wants_byte())) : Level::Z, ns(150));
    }

    void irq(bool on) {
        irq_ = on;
        outputs();
    }
    void irq_pending() { irq(!pending_.empty()); }

    // ---------------------------------------------------------------- commands
    static std::size_t length(std::uint8_t c) {
        switch (c & 0x1f) {
        case 0x03: return 3; // specify
        case 0x04: return 2; // sense drive status
        case 0x05: case 0x06: case 0x09: case 0x0c: return 9;
        case 0x07: return 2; // recalibrate
        case 0x0a: return 2; // read id
        case 0x0d: return 6; // format
        case 0x0f: return 3; // seek
        default: return 1;
        }
    }

    void execute() {
        const std::uint8_t c = command_[0];
        const int code = c & 0x1f;
        if (command_.size() > 1) {
            unit_ = command_[1] & 3;
            head_ = command_[1] >> 2 & 1;
        }
        switch (code) {
        case 0x03:
            srt_ = command_[1] >> 4;
            dma_ = !(command_[2] & 1);
            idle();
            return;
        case 0x04: {
            std::uint8_t st3 = static_cast<std::uint8_t>(0x20 | head_ << 2 | unit_);
            if (!bit(WP))
                st3 |= 0x40;
            if (!bit(TR00))
                st3 |= 0x10;
            results({st3});
            return;
        }
        case 0x08:
            if (pending_.empty()) {
                results({kInvalid});
            } else {
                const auto [st0, pcn] = pending_.front();
                pending_.pop_front();
                results({st0, pcn});
                irq_pending();
            }
            return;
        case 0x07:
        case 0x0f:
            seek(unit_, code == 0x07 ? -1 : command_[2]);
            idle();
            return;
        case 0x05: case 0x06: case 0x09: case 0x0c: case 0x0a: case 0x0d:
            if (!(c & 0x40))
                break; // FM
            begin_transfer(code);
            return;
        default:
            break;
        }
        results({kInvalid});
    }

    void results(std::vector<std::uint8_t> r) {
        result_ = std::move(r);
        result_at_ = 0;
        phase_ = Phase::Result;
        outputs();
    }

    // ---------------------------------------------------------------- seek and recalibrate
    struct Seek {
        bool on = false, recalibrating = false;
        int target = 0, steps = 0;
        std::uint8_t head = 0;
    };

    void seek(int u, int target) {
        Seek &s = seek_[u];
        s = {true, target < 0, target < 0 ? 0 : target, 0, static_cast<std::uint8_t>(head_)};
        const bool ticking = seeking_ != 0;
        seeking_ |= static_cast<std::uint8_t>(1 << u);
        if (!ticking)
            schedule(mcy() * 8, seek_serial_ << 3 | kStepTick);
    }

    // One step for each drive that still moves, at the step rate of SPECIFY.
    void step_tick() {
        bool more = false;
        for (int u = 0; u < 4; u++) {
            Seek &s = seek_[u];
            if (!s.on)
                continue;
            if (s.recalibrating ? !bit(TR00) : pcn_[u] == s.target) {
                finish_seek(u, kSeekEnd);
                continue;
            }
            if (s.recalibrating && s.steps >= 77) {
                finish_seek(u, kAbnormal | kSeekEnd | kEquipment);
                continue;
            }
            const bool in = !s.recalibrating && s.target > pcn_[u];
            drive(DIRC, in ? Level::Low : Level::Z, 0);
            drive(STEP, Level::Low, mcy() * 4, Strength::Strong, DelayMode::Transport); // tDST after DIRC
            schedule(mcy() * 28, seek_serial_ << 3 | kStepEnd);                                 // tSTP
            pcn_[u] = static_cast<std::uint8_t>(pcn_[u] + (in ? 1 : -1));
            s.steps++;
            more = true;
        }
        if (more) {
            const double ms = (16 - srt_) * 500e3 / rate();
            schedule(static_cast<Time>(ms * kMs), seek_serial_ << 3 | kStepTick);
        }
    }

    void finish_seek(int u, std::uint8_t status) {
        Seek &s = seek_[u];
        s.on = false;
        if (s.recalibrating && status == kSeekEnd)
            pcn_[u] = 0;
        seeking_ &= static_cast<std::uint8_t>(~(1 << u));
        pending_.push_back({static_cast<std::uint8_t>(status | s.head << 2 | u), pcn_[u]});
        irq_pending();
    }

    // ---------------------------------------------------------------- reading and writing
    void begin_transfer(int code) {
        const std::uint8_t c = command_[0];
        op_ = code == 0x05 || code == 0x09 ? Op::Write : code == 0x0a ? Op::ReadId : code == 0x0d ? Op::Format
                                                                                                 : Op::Read;
        deleted_ = code == 0x09 || code == 0x0c;
        multitrack_ = c & 0x80;
        skip_ = c & 0x20;
        if (op_ == Op::Read || op_ == Op::Write) {
            id_ = {command_[2], command_[3], command_[4], command_[5]};
            eot_ = command_[6];
            gpl_ = command_[7];
            dtl_ = command_[8];
        } else if (op_ == Op::Format) {
            id_[3] = command_[2];
            sectors_ = command_[3];
            gpl_ = command_[4];
            filler_ = command_[5];
        }
        st0_ = static_cast<std::uint8_t>(head_ << 2 | unit_);
        st1_ = st2_ = 0;
        tc_ = false;
        has_byte_ = false;
        buffer_.clear();
        phase_ = Phase::Exec;
        outputs();
        drive(HS, head_ ? Level::Low : Level::Z, 0);
        drive(HDL, Level::Low, 0);
        if (op_ == Op::Write && !bit(WP)) {
            st1_ |= kNotWritable;
            end(true);
            return;
        }
        indexes_ = 0;
        seen_id_ = false;
        wrong_cylinder_ = false;
        look_ = op_ == Op::Format ? Look::Index : Look::Id;
        listen(op_ != Op::Format);
    }

    void listen(bool on) {
        sensitive(RDD, on ? Edge::Fall : Edge::None);
        decoder_ = {};
        last_flux_ = now();
        marks_ = 0;
    }

    void on_index() {
        if (phase_ != Phase::Exec)
            return;
        if (op_ == Op::Format) {
            if (look_ == Look::Index) {
                look_ = Look::Writing;
                plan_format();
                begin_writing();
            } else if (writing_data_) {
                end_of_track_ = true;
            }
            return;
        }
        if (look_ != Look::Id && look_ != Look::IdField)
            return;
        if (++indexes_ >= 2) { // the sector is not on this track
            if (!seen_id_) {
                st1_ |= kMissingAddress;
            } else {
                st1_ |= kNoData;
                if (wrong_cylinder_)
                    st2_ |= kWrongCylinder | (bad_cylinder_ ? kBadCylinder : 0);
            }
            end(true);
        }
    }

    // The data separator.
    void on_flux() {
        if (phase_ != Phase::Exec)
            return;
        const Time c = cell();
        long n = static_cast<long>((now() - last_flux_ + c / 2) / c);
        last_flux_ = now();
        n = std::clamp(n, 1L, 40L);
        for (long i = 1; i <= n; i++) {
            const mfm::Decoder::Out o = decoder_.cell(i == n);
            if (o.kind != mfm::Decoder::None)
                on_byte(o.kind == mfm::Decoder::Mark, o.value);
            if (phase_ != Phase::Exec || look_ == Look::Writing)
                return;
        }
    }

    void on_byte(bool mark, std::uint8_t v) {
        if (mark) {
            marks_ = v == 0xa1 ? marks_ + 1 : 0;
            if (look_ == Look::IdField || look_ == Look::DataField) // a field cut short
                look_ = look_ == Look::IdField ? Look::Id : Look::DataMark;
            return;
        }
        const bool marked = marks_ >= 3;
        marks_ = 0;
        switch (look_) {
        case Look::Id:
            if (marked && v == mfm::kIdMark) {
                look_ = Look::IdField;
                field_.assign(1, v);
            }
            break;
        case Look::IdField:
            field_.push_back(v);
            if (field_.size() == 7)
                id_field();
            break;
        case Look::DataMark:
            if (marked && (v == mfm::kDataMark || v == mfm::kDeletedMark)) {
                data_mark(v == mfm::kDeletedMark);
            } else if (marked && v == mfm::kIdMark) {
                st1_ |= kMissingAddress;
                st2_ |= kMissingData;
                end(true);
            } else if (++gap_ > 60) {
                st1_ |= kMissingAddress;
                st2_ |= kMissingData;
                end(true);
            }
            break;
        case Look::DataField:
            data_byte(v);
            break;
        case Look::Gap:
            if (++gap_ >= 22) { // the gap after the ID: the data field begins here
                look_ = Look::Writing;
                plan_write();
                begin_writing();
            }
            break;
        default:
            break;
        }
    }

    static std::uint16_t crc_of(std::span<const std::uint8_t> f) {
        return mfm::crc(mfm::crc(mfm::crc(mfm::crc(0xffff, 0xa1), 0xa1), 0xa1), f);
    }

    void id_field() {
        const bool good = crc_of(field_) == 0;
        look_ = Look::Id;
        if (op_ == Op::ReadId) {
            if (!good)
                return;
            last_id_ = {field_[1], field_[2], field_[3], field_[4]};
            end(false);
            return;
        }
        if (!good) {
            seen_id_ = true;
            return;
        }
        seen_id_ = true;
        const std::array<std::uint8_t, 4> got = {field_[1], field_[2], field_[3], field_[4]};
        if (got[0] != id_[0]) {
            wrong_cylinder_ = true;
            bad_cylinder_ = got[0] == 0xff;
            return;
        }
        if (got != id_)
            return;
        if (op_ == Op::Write) {
            look_ = Look::Gap;
            gap_ = 0;
        } else {
            look_ = Look::DataMark;
            gap_ = 0;
        }
    }

    std::size_t sector_size() const { return id_[3] ? std::size_t(128) << std::min<int>(id_[3], 7) : dtl_; }

    void data_mark(bool deleted) {
        if (deleted != deleted_) {
            st2_ |= kControlMark;
            if (skip_) {
                next_sector();
                return;
            }
        }
        look_ = Look::DataField;
        field_.assign(1, deleted ? mfm::kDeletedMark : mfm::kDataMark);
        transferred_ = 0;
    }

    void data_byte(std::uint8_t v) {
        field_.push_back(v);
        const std::size_t size = id_[3] ? std::size_t(128) << std::min<int>(id_[3], 7) : 128;
        if (field_.size() <= size + 1) {
            if (!tc_ && transferred_ < sector_size()) {
                if (has_byte_) {
                    st1_ |= kOverrun;
                    end(true);
                    return;
                }
                byte_ = v;
                has_byte_ = true;
                transferred_++;
                requests();
            }
            return;
        }
        if (field_.size() < size + 3)
            return;
        if (crc_of(field_) != 0) {
            st1_ |= kDataError;
            st2_ |= kDataErrorInData;
            end(true);
            return;
        }
        if (st2_ & kControlMark) { // a sector with the other mark was read: the command ends after it
            advance_result();
            end(false);
            return;
        }
        next_sector();
    }

    // After a sector: TC, the end of the track, or the next sector.
    void next_sector() {
        if (tc_) {
            advance_result();
            end(false);
            return;
        }
        if (id_[2] == eot_) {
            if (multitrack_ && !(head_)) {
                head_ = 1;
                id_[1] ^= 1;
                id_[2] = 1;
                st0_ |= 4;
                drive(HS, Level::Low, 0);
            } else {
                st1_ |= kEndOfCylinder;
                advance_result();
                end(true);
                return;
            }
        } else {
            id_[2]++;
        }
        indexes_ = 0;
        look_ = Look::Id;
        listen(true);
    }

    void advance_result() {
        if (id_[2] == eot_) {
            id_[0]++;
            id_[2] = 1;
            if (multitrack_)
                id_[1] ^= 1;
        } else {
            id_[2]++;
        }
    }

    void end(bool abnormal) {
        listen(false);
        serial_++;
        drive(WE, Level::Z, 0);
        writing_data_ = false;
        if (abnormal)
            st0_ |= kAbnormal;
        const auto &r = op_ == Op::ReadId ? last_id_ : id_;
        has_byte_ = false;
        buffer_.clear();
        results({st0_, st1_, st2_, r[0], r[1], r[2], r[3]});
        irq(true);
    }

    // ---- the writer: pieces of a field, sent one byte each 16 cells
    struct Piece {
        enum Kind { Bytes, Marks, Host, Crc, Start, Fill } kind;
        std::uint8_t value;
        int count;
    };

    void plan_write() {
        writer_ = {{Piece::Bytes, 0, 12},
                   {Piece::Start, 0, 0},
                   {Piece::Marks, 0xa1, 3},
                   {Piece::Bytes, deleted_ ? mfm::kDeletedMark : mfm::kDataMark, 1},
                   {Piece::Host, 0, static_cast<int>(sector_size())},
                   {Piece::Crc, 0, 2},
                   {Piece::Bytes, mfm::kGap, 1}};
        if (!id_[3] && dtl_ < 128) // DTL bytes, and zeros to the end of the sector
            writer_.insert(writer_.begin() + 5, {Piece::Bytes, 0, static_cast<int>(128 - sector_size())});
        requests();
    }

    void plan_format() {
        const int size = 128 << std::min<int>(id_[3], 7);
        writer_ = {{Piece::Bytes, mfm::kGap, 80}, {Piece::Bytes, 0, 12},     {Piece::Marks, 0xc2, 3},
                   {Piece::Bytes, mfm::kIndexMark, 1}, {Piece::Bytes, mfm::kGap, 50}};
        for (int s = 0; s < sectors_; s++) {
            const Piece sector[] = {{Piece::Bytes, 0, 12},           {Piece::Start, 0, 0},
                                    {Piece::Marks, 0xa1, 3},         {Piece::Bytes, mfm::kIdMark, 1},
                                    {Piece::Host, 0, 4},             {Piece::Crc, 0, 2},
                                    {Piece::Bytes, mfm::kGap, 22},   {Piece::Bytes, 0, 12},
                                    {Piece::Start, 0, 0},            {Piece::Marks, 0xa1, 3},
                                    {Piece::Bytes, mfm::kDataMark, 1}, {Piece::Bytes, filler_, size},
                                    {Piece::Crc, 0, 2},              {Piece::Bytes, mfm::kGap, gpl_}};
            writer_.insert(writer_.end(), std::begin(sector), std::end(sector));
        }
        writer_.push_back({Piece::Fill, mfm::kGap, 0});
        end_of_track_ = false;
        requests();
    }

    bool wants_byte() const {
        if (!buffer_.empty() || phase_ != Phase::Exec)
            return false;
        for (const Piece &p : writer_)
            if (p.kind == Piece::Host && p.count > 0)
                return true;
        return false;
    }

    void requests() { outputs(); }

    void begin_writing() {
        listen(false);
        writing_data_ = true;
        encoder_ = {};
        drive(WE, Level::Low, 0);
        write_at_ = now();
        schedule(0, serial_ << 3 | kWriteByte);
    }

    // Sends the next byte of the pieces.
    void write_byte() {
        while (!writer_.empty() && writer_.front().count <= 0 && writer_.front().kind != Piece::Fill &&
               writer_.front().kind != Piece::Start)
            writer_.pop_front();
        if (writer_.empty()) {
            finished_writing();
            return;
        }
        Piece &p = writer_.front();
        std::uint16_t cells = 0;
        switch (p.kind) {
        case Piece::Start:
            crc_ = 0xffff;
            writer_.pop_front();
            write_byte();
            return;
        case Piece::Fill:
            if (end_of_track_) {
                writer_.clear();
                finished_writing();
                return;
            }
            cells = encoder_.byte(p.value);
            break;
        case Piece::Marks:
            cells = encoder_.mark(p.value == 0xa1 ? mfm::kSyncA1 : mfm::kSyncC2);
            crc_ = mfm::crc(crc_, p.value);
            p.count--;
            break;
        case Piece::Bytes:
            cells = encoder_.byte(p.value);
            crc_ = mfm::crc(crc_, p.value);
            p.count--;
            break;
        case Piece::Host: {
            std::uint8_t v = 0;
            if (buffer_.empty()) {
                st1_ |= kOverrun;
            } else {
                v = buffer_.front();
                buffer_.pop_front();
            }
            if (op_ == Op::Format)
                format_id_[static_cast<std::size_t>(4 - p.count)] = v;
            cells = encoder_.byte(v);
            crc_ = mfm::crc(crc_, v);
            if (--p.count == 0 && op_ == Op::Format)
                id_ = format_id_;
            if (tc_ && op_ == Op::Write) // the rest of the sector is zeros
                buffer_.assign(static_cast<std::size_t>(p.count), 0);
            break;
        }
        case Piece::Crc: {
            const auto v = static_cast<std::uint8_t>(p.count == 2 ? crc_ >> 8 : crc_);
            cells = encoder_.byte(v);
            p.count--;
            break;
        }
        }
        const Time c = cell();
        for (int i = 15; i >= 0; i--)
            if (cells >> i & 1) {
                const Time at = Time(15 - i) * c;
                drive(WD, Level::Low, at, Strength::Strong, DelayMode::Transport);
                drive(WD, Level::Z, at + c / 4, Strength::Strong, DelayMode::Transport);
            }
        requests();
        if (st1_ & kOverrun) {
            drive(WE, Level::Z, 16 * c);
            writing_data_ = false;
            end(true);
            return;
        }
        write_at_ += 16 * c;
        schedule(write_at_ - now(), serial_ << 3 | kWriteByte);
    }

    void finished_writing() {
        drive(WE, Level::Z, 0);
        writing_data_ = false;
        if (op_ == Op::Format) {
            end(false);
            return;
        }
        next_sector();
    }

    // ---------------------------------------------------------------- state
    enum class Target { Dor, Ccr, Data, Msr };
    bool held_ = false, reading_ = false, writing_bus_ = false, data_read_ = false;
    Target target_ = Target::Msr;
    bool at_mode_ = false, base_pending_ = true, soft_reset_ = true;
    std::uint8_t dor_ = 0, ccr_ = 2;
    std::uint32_t serial_ = 0, seek_serial_ = 0; // of the events of transfers and of seeks

    Phase phase_ = Phase::Command;
    std::vector<std::uint8_t> command_, result_;
    std::size_t result_at_ = 0;
    std::deque<std::pair<std::uint8_t, std::uint8_t>> pending_; // interrupts: ST0 and PCN
    bool irq_ = false;
    int srt_ = 0;
    bool dma_ = true;
    int unit_ = 0, head_ = 0;
    std::array<std::uint8_t, 4> pcn_{};
    std::array<Seek, 4> seek_{};
    std::uint8_t seeking_ = 0;

    Op op_ = Op::None;
    Look look_ = Look::Id;
    bool deleted_ = false, multitrack_ = false, skip_ = false, tc_ = false;
    std::array<std::uint8_t, 4> id_{}, last_id_{}, format_id_{};
    std::uint8_t eot_ = 0, gpl_ = 0, dtl_ = 0, sectors_ = 0, filler_ = 0;
    std::uint8_t st0_ = 0, st1_ = 0, st2_ = 0;
    int indexes_ = 0, gap_ = 0, marks_ = 0;
    bool seen_id_ = false, wrong_cylinder_ = false, bad_cylinder_ = false;
    std::vector<std::uint8_t> field_;
    std::size_t transferred_ = 0;
    std::uint8_t byte_ = 0;
    bool has_byte_ = false;
    mfm::Decoder decoder_;
    Time last_flux_ = 0;

    std::deque<Piece> writer_;
    std::deque<std::uint8_t> buffer_;
    mfm::Encoder encoder_;
    std::uint16_t crc_ = 0xffff;
    Time write_at_ = 0;
    bool writing_data_ = false, end_of_track_ = false;
};

} // namespace

THESEUS_MODULE("wd37c65", Fdc, kPins)
