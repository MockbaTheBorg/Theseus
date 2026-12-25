// An SD card in SPI mode, byte by byte. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: SD Specifications Part 1, Physical Layer Simplified Specification 9.10, chapter 7 (SPI mode).
// The card is a version 2 card: SDHC with block addresses, or SDSC with byte addresses. A module moves the
// bits: it gives each byte that came in on DI to exchange() and shifts the returned byte out on DO.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

class SdSpi {
  public:
    enum class Kind { Sdsc, Sdhc };

    // `megabytes` is the capacity the card tells. Only the part that holds data takes memory: the image, and
    // what the circuit writes beyond it.
    SdSpi(Kind kind, double megabytes, Time init, Time read, Time write)
        : kind_(kind), blocks_(static_cast<std::uint64_t>(megabytes * 2048)), t_init_(init), t_read_(read), t_write_(write) {}

    std::function<void(const char *code, const char *message)> warn;

    void load(const std::string &file) {
        std::ifstream f(file, std::ios::binary | std::ios::ate);
        if (!f) // a file that does not exist yet is a blank card; it is made when the simulation stops
            return;
        const auto size = static_cast<std::uint64_t>(f.tellg());
        if (size > blocks_ * 512)
            throw std::runtime_error("card image '" + file + "' is larger than the card");
        data_.assign(size, 0);
        load_image(file, data_);
    }
    std::vector<std::uint8_t> &data() { return data_; }

    // The power came on or went off: the card forgets everything.
    void power(bool on, Time now) {
        state_ = on ? State::Fresh : State::Off;
        out_.clear();
        frame_.clear();
        app_ = crc_on_ = false;
        multiple_ = Multiple::None;
        receiving_ = 0;
        clocks_ = 0;
        powered_ = now;
    }
    bool on() const { return state_ != State::Off; }

    // Clocks while CS is high. The card needs 74 of them after power-up before it takes commands.
    void idle_clocks(int n) { clocks_ += n; }
    void deselected() { // CS went high: a command in progress is lost, a reading goes on with the next select
        frame_.clear();
    }
    bool ready() const { return state_ == State::Ready; }

    std::uint8_t exchange(std::uint8_t in, Time now) {
        now_ = now;
        if (state_ == State::Off)
            return 0xff;
        if (receiving_)
            receive(in);
        else if (frame_.empty() && multiple_ == Multiple::Writing && in == 0xfc)
            receiving_ = 1, block_.clear();
        else if (frame_.empty() && multiple_ == Multiple::Writing && in == 0xfd)
            busy_until_ = std::max(busy_until_, now + t_write_ / 4), multiple_ = Multiple::None, out_.push_back(0xff);
        else if (frame_.empty() && waiting_block_ && in == 0xfe)
            receiving_ = 1, block_.clear(), waiting_block_ = false;
        else if (!frame_.empty() || (in & 0xc0) == 0x40)
            command_byte(in);
        return next();
    }

  private:
    enum class State { Off, Fresh, Idle, Ready };
    enum class Multiple { None, Reading, Writing };
    enum R1 : std::uint8_t { kIdle = 0x01, kEraseReset = 0x02, kIllegal = 0x04, kCrcError = 0x08, kAddressError = 0x20,
                             kParameterError = 0x40 };

    std::uint8_t next() {
        if (now_ < busy_until_ && out_.empty())
            return 0x00; // busy after a write
        if (out_.empty() && multiple_ == Multiple::Reading && now_ >= ready_at_)
            send_block(address_++);
        if (out_.empty() && pending_read_ && now_ >= ready_at_) {
            pending_read_ = false;
            send_block(address_);
        }
        if (out_.empty())
            return 0xff;
        const std::uint8_t b = out_.front();
        out_.pop_front();
        return b;
    }

    std::uint8_t r1() const { return state_ == State::Ready ? 0 : kIdle; }

    void command_byte(std::uint8_t in) {
        frame_.push_back(in);
        if (frame_.size() < 6)
            return;
        const std::array<std::uint8_t, 6> f{frame_[0], frame_[1], frame_[2], frame_[3], frame_[4], frame_[5]};
        frame_.clear();
        const int cmd = f[0] & 0x3f;
        const std::uint32_t arg = static_cast<std::uint32_t>(f[1]) << 24 | f[2] << 16 | f[3] << 8 | f[4];
        if ((f[5] & 1) == 0) {
            warn("sd-frame", "the last byte of an SD command must end with a 1 bit");
        }
        out_.clear();
        out_.push_back(0xff); // NCR: one byte before the answer
        if (state_ == State::Fresh) {
            if (clocks_ < 74)
                warn("sd-power-up", "the SD card needs 74 clocks with CS high before its first command");
            if (cmd != 0) {
                warn("sd-not-spi", "the first command after power-up must be CMD0 with CS low, to enter SPI mode");
                out_.clear();
                return;
            }
        }
        const bool check = crc_on_ || cmd == 0 || cmd == 8;
        if (check && crc7(f.data(), 5) != (f[5] >> 1)) {
            out_.push_back(static_cast<std::uint8_t>(r1() | kCrcError));
            app_ = false;
            return;
        }
        const bool app = app_;
        app_ = false;
        if (multiple_ == Multiple::Reading && cmd != 12) {
            multiple_ = Multiple::None; // any command ends it as well, though not by the book
        }
        if (state_ != State::Ready && !(cmd == 0 || cmd == 1 || cmd == 8 || cmd == 55 || cmd == 58 || cmd == 59 || (app && cmd == 41))) {
            out_.push_back(kIdle | kIllegal);
            return;
        }
        if (app) {
            application(cmd, arg);
            return;
        }
        switch (cmd) {
        case 0: // GO_IDLE_STATE
            state_ = State::Idle;
            multiple_ = Multiple::None;
            pending_read_ = waiting_block_ = false;
            out_.push_back(kIdle);
            break;
        case 1: // SEND_OP_COND, as for an MMC
        case 41:
            start_up(cmd == 41 || kind_ == Kind::Sdsc || (arg & 0x40000000));
            break;
        case 8: // SEND_IF_COND
            out_.insert(out_.end(), {r1(), 0, 0, static_cast<std::uint8_t>(arg >> 8 & 0x0f), static_cast<std::uint8_t>(arg)});
            if ((arg >> 8 & 0x0f) != 1)
                warn("sd-voltage", "CMD8 asks for a voltage range other than 2.7 to 3.6 V");
            sent_if_cond_ = true;
            break;
        case 9: // SEND_CSD
            out_.push_back(r1());
            data_token(csd());
            break;
        case 10: // SEND_CID
            out_.push_back(r1());
            data_token(cid());
            break;
        case 12: // STOP_TRANSMISSION
            out_.clear();
            out_.push_back(0xff); // a stuff byte
            out_.push_back(0xff);
            out_.push_back(r1());
            multiple_ = Multiple::None;
            break;
        case 13: // SEND_STATUS
            out_.insert(out_.end(), {r1(), 0});
            break;
        case 16: // SET_BLOCKLEN
            out_.push_back(arg == 512 ? r1() : static_cast<std::uint8_t>(r1() | kParameterError));
            if (arg != 512)
                warn("sd-block-length", "only blocks of 512 bytes are modelled");
            break;
        case 17: // READ_SINGLE_BLOCK
        case 18: // READ_MULTIPLE_BLOCK
            if (!address(arg))
                break;
            out_.push_back(r1());
            ready_at_ = now_ + t_read_;
            if (cmd == 17)
                pending_read_ = true;
            else
                multiple_ = Multiple::Reading;
            break;
        case 24: // WRITE_BLOCK
        case 25: // WRITE_MULTIPLE_BLOCK
            if (!address(arg))
                break;
            out_.push_back(r1());
            if (cmd == 24)
                waiting_block_ = true;
            else
                multiple_ = Multiple::Writing;
            break;
        case 55: // APP_CMD
            app_ = true;
            out_.push_back(r1());
            break;
        case 58: // READ_OCR
            out_.insert(out_.end(), {r1(), static_cast<std::uint8_t>((state_ == State::Ready ? 0x80 : 0) |
                                                                     (state_ == State::Ready && kind_ == Kind::Sdhc ? 0x40 : 0)),
                                     0xff, 0x80, 0x00});
            break;
        case 59: // CRC_ON_OFF
            crc_on_ = arg & 1;
            out_.push_back(r1());
            break;
        default:
            out_.push_back(static_cast<std::uint8_t>(r1() | kIllegal));
        }
    }

    void application(int cmd, std::uint32_t arg) {
        switch (cmd) {
        case 41: // SD_SEND_OP_COND
            if (kind_ == Kind::Sdhc && !(arg & 0x40000000) && sent_if_cond_)
                warn("sd-hcs", "ACMD41 without the HCS bit: an SDHC card stays busy for hosts that only know SDSC");
            start_up(kind_ == Kind::Sdsc || (arg & 0x40000000));
            break;
        case 13: { // SD_STATUS
            out_.insert(out_.end(), {r1(), 0});
            data_token(std::vector<std::uint8_t>(64, 0));
            break;
        }
        case 22: // SEND_NUM_WR_BLOCKS
            out_.push_back(r1());
            data_token({0, 0, 0, static_cast<std::uint8_t>(written_)});
            break;
        case 23: // SET_WR_BLK_ERASE_COUNT
            out_.push_back(r1());
            break;
        case 51: // SEND_SCR
            out_.push_back(r1());
            data_token({0x02, 0x35, 0x80, 0x00, 0, 0, 0, 0}); // SD 2.0, bus widths 1 and 4
            break;
        default:
            out_.push_back(static_cast<std::uint8_t>(r1() | kIllegal));
        }
    }

    void start_up(bool can) {
        if (state_ == State::Idle && !can) {
            out_.push_back(kIdle); // never ready
            return;
        }
        if (state_ == State::Idle && !starting_) {
            starting_ = true;
            ready_at_ = now_ + t_init_;
        }
        if (state_ == State::Idle && now_ >= ready_at_) {
            state_ = State::Ready;
            starting_ = false;
        }
        out_.push_back(r1());
    }

    bool address(std::uint32_t arg) {
        std::uint64_t block = arg;
        if (kind_ == Kind::Sdsc) {
            if (arg % 512) {
                out_.push_back(static_cast<std::uint8_t>(r1() | kAddressError));
                return false;
            }
            block = arg / 512;
        }
        if (block >= blocks_) {
            out_.push_back(static_cast<std::uint8_t>(r1() | kParameterError));
            return false;
        }
        address_ = block;
        return true;
    }

    void send_block(std::uint64_t block) {
        if (block >= blocks_) {
            out_.push_back(0x08); // data error token: out of range
            multiple_ = Multiple::None;
            return;
        }
        std::vector<std::uint8_t> b(512, 0);
        const std::uint64_t at = block * 512;
        if (at < data_.size())
            std::copy_n(data_.begin() + static_cast<std::ptrdiff_t>(at), std::min<std::uint64_t>(512, data_.size() - at), b.begin());
        data_token(b);
        ready_at_ = now_ + t_read_ / 4; // the next block of a multiple read comes sooner
    }

    void data_token(const std::vector<std::uint8_t> &b) {
        out_.push_back(0xfe);
        out_.insert(out_.end(), b.begin(), b.end());
        const std::uint16_t c = crc16(b.data(), b.size());
        out_.push_back(static_cast<std::uint8_t>(c >> 8));
        out_.push_back(static_cast<std::uint8_t>(c));
    }

    void receive(std::uint8_t in) {
        block_.push_back(in);
        if (block_.size() < 514)
            return;
        receiving_ = 0;
        const std::uint16_t c = static_cast<std::uint16_t>(block_[512] << 8 | block_[513]);
        if (crc_on_ && c != crc16(block_.data(), 512)) {
            out_.push_back(0x0b); // data rejected: CRC error
            multiple_ = Multiple::None;
            return;
        }
        const std::uint64_t at = address_ * 512;
        if (data_.size() < at + 512)
            data_.resize(at + 512, 0);
        std::copy_n(block_.begin(), 512, data_.begin() + static_cast<std::ptrdiff_t>(at));
        written_++;
        address_++;
        out_.push_back(0x05); // data accepted
        busy_until_ = now_ + t_write_;
    }

    std::vector<std::uint8_t> csd() const {
        std::vector<std::uint8_t> c(16, 0);
        if (kind_ == Kind::Sdhc) { // CSD version 2.0
            const std::uint32_t size = static_cast<std::uint32_t>(blocks_ / 1024 - 1);
            c = {0x40, 0x0e, 0x00, 0x32, 0x5b, 0x59, 0x00, static_cast<std::uint8_t>(size >> 16 & 0x3f),
                 static_cast<std::uint8_t>(size >> 8), static_cast<std::uint8_t>(size), 0x7f, 0x80, 0x0a, 0x40, 0x00, 0};
        } else { // CSD version 1.0 with READ_BL_LEN 9 (512 bytes): blocks = (C_SIZE + 1) << (C_SIZE_MULT + 2)
            int mult = 0; // up to 1 GB
            while (mult < 7 && (blocks_ >> (mult + 2)) > 4096)
                mult++;
            const std::uint32_t size = static_cast<std::uint32_t>(std::min<std::uint64_t>((blocks_ >> (mult + 2)) - 1, 4095));
            c = {0x00, 0x26, 0x00, 0x32, 0x5f, 0x59, static_cast<std::uint8_t>(0x80 | (size >> 10)),
                 static_cast<std::uint8_t>(size >> 2), static_cast<std::uint8_t>((size & 3) << 6 | 0x2d),
                 static_cast<std::uint8_t>(0x80 | mult >> 1), static_cast<std::uint8_t>((mult & 1) << 7 | 0x7f), 0x80, 0x0a, 0x40, 0x00, 0};
        }
        c[15] = static_cast<std::uint8_t>(crc7(c.data(), 15) << 1 | 1);
        return c;
    }
    std::vector<std::uint8_t> cid() const {
        std::vector<std::uint8_t> c{0x54, 'T', 'S', 'T', 'H', 'E', 'S', 'E', 0x10, 0x00, 0x00, 0x00, 0x01, 0x01, 0x6a, 0};
        c[15] = static_cast<std::uint8_t>(crc7(c.data(), 15) << 1 | 1);
        return c;
    }

    static std::uint8_t crc7(const std::uint8_t *d, std::size_t n) {
        std::uint8_t crc = 0;
        for (std::size_t i = 0; i < n; i++)
            for (int b = 7; b >= 0; b--) {
                const bool bit = (d[i] >> b & 1) ^ (crc >> 6 & 1);
                crc = static_cast<std::uint8_t>((crc << 1) & 0x7f);
                if (bit)
                    crc ^= 0x09;
            }
        return crc;
    }
    static std::uint16_t crc16(const std::uint8_t *d, std::size_t n) {
        std::uint16_t crc = 0;
        for (std::size_t i = 0; i < n; i++) {
            crc ^= static_cast<std::uint16_t>(d[i] << 8);
            for (int b = 0; b < 8; b++)
                crc = static_cast<std::uint16_t>(crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1);
        }
        return crc;
    }

    Kind kind_;
    std::uint64_t blocks_;
    Time t_init_, t_read_, t_write_;
    State state_ = State::Off;
    Multiple multiple_ = Multiple::None;
    std::vector<std::uint8_t> data_, frame_, block_;
    std::deque<std::uint8_t> out_;
    std::uint64_t address_ = 0;
    std::uint32_t written_ = 0;
    int receiving_ = 0, clocks_ = 0;
    bool app_ = false, crc_on_ = false, pending_read_ = false, waiting_block_ = false, starting_ = false, sent_if_cond_ = false;
    Time now_ = 0, ready_at_ = 0, busy_until_ = 0, powered_ = 0;
};

// A module with a slot for an SD card: moves the bits of SPI mode 0 between the pins and the card. The card
// takes DI at the rising edge of CLK and changes DO after the falling one; DO floats while CS is high.
class SdSlot : public Module {
  protected:
    struct Pins {
        int cs, clk, di, out, supply = -1; // supply: checked against the inputs, if given
    };

    // Before start(): the parameters "card" (none, sdsc or sdhc), "card_mb", "image" and the times.
    void make_card(const Params &p) {
        const std::string kind = p.str("card", "sdhc");
        if (kind == "none")
            return;
        if (kind != "sdsc" && kind != "sdhc")
            throw std::runtime_error("card must be none, sdsc or sdhc");
        const double mb = p.num("card_mb", kind == "sdhc" ? 4096 : 1024);
        if (kind == "sdsc" ? mb > 1024 : mb < 4096 || mb > 32768)
            throw std::runtime_error(kind == "sdsc" ? "an SDSC card here holds up to 1024 MB" : "an SDHC card holds 4096 to 32768 MB");
        card_ = std::make_unique<SdSpi>(kind == "sdhc" ? SdSpi::Kind::Sdhc : SdSpi::Kind::Sdsc, mb, ns(p.num("init_ms", 50) * 1e6),
                                        ns(p.num("read_us", 200) * 1e3), ns(p.num("write_us", 800) * 1e3));
        card_->warn = [this](const char *code, const char *message) { warn(code, message); };
        if (const std::string f = p.str("image"); !f.empty())
            card_->load(f);
    }

    void start_card(Pins pins, bool powered) {
        pins_ = pins;
        if (!card_)
            return;
        release_out();
        sensitive(pins.cs, Edge::Both);
        sensitive(pins.clk, Edge::Both);
        card_->power(powered, now());
    }

    // From on_change().
    void card_change() {
        if (!card_ || !card_->on())
            return;
        if (changed(pins_.cs)) {
            count_ = 0;
            if (bit(pins_.cs)) {
                card_->deselected();
                release_out();
            } else {
                out_ = 0xff, fresh_ = false;
                drive(pins_.out, Level::High, ns(10));
                if (pins_.supply >= 0)
                    for (const int pin : {pins_.cs, pins_.clk, pins_.di})
                        if (voltage(pin) > voltage(pins_.supply) + 0.5)
                            warn("sd-over-voltage", "an input of the SD card is above its supply: a 5 V signal needs a level shifter");
            }
        }
        if (!changed(pins_.clk))
            return;
        if (bit(pins_.cs)) { // clocks that wake the card up
            if (bit(pins_.clk))
                card_->idle_clocks(1);
            return;
        }
        if (bit(pins_.clk)) {
            require(now() - rose_, ns(card_->ready() ? 40 : 2500), "sd-clock",
                    card_->ready() ? "the SD clock is faster than 25 MHz" : "the SD clock is faster than 400 kHz before the card is ready");
            rose_ = now();
            shift_ = static_cast<std::uint8_t>(shift_ << 1 | bit(pins_.di));
            if (++count_ == 8) {
                count_ = 0;
                out_ = card_->exchange(shift_, now());
                fresh_ = true;
            }
        } else if (fresh_) { // the first bit of the next byte
            fresh_ = false;
            drive(pins_.out, (out_ >> 7 & 1) != 0, ns(14));
        } else if (count_ > 0) {
            drive(pins_.out, (out_ >> (7 - count_) & 1) != 0, ns(14));
        }
    }

    std::vector<MemoryView> card_memories() {
        if (!card_)
            return {};
        return {{"Card", card_->data(), true, true}};
    }

    std::unique_ptr<SdSpi> card_;

  private:
    void release_out() { drive(pins_.out, Level::Z, ns(14)); }

    Pins pins_{};
    std::uint8_t shift_ = 0, out_ = 0xff;
    int count_ = 0;
    bool fresh_ = false;
    Time rose_ = -kSec;
};

} // namespace theseus
