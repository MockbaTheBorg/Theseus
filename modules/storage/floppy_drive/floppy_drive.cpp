// 3.5" floppy disk drive with the 34-pin interface of a PC. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The disk keeps flux transitions, not bytes: each track is a ring of 400 000 places of 500 ns, one turn at
// 300 revolutions per minute. The image gives the tracks of a disk that a PC formatted, in MFM: 720 KB at
// 250 kb/s or 1.44 MB at 500 kb/s. A track that the controller writes keeps exactly what it wrote, and the
// sectors that it can read back in that format go back into the image.
//
// The drive answers while it is selected; the disk turns while the motor is on, and it reaches its speed at
// once. INDEX falls at the start of each turn for 2 ms. Each flux transition is a pulse of 300 ns on RDATA. The
// head steps at the rising edge of STEP, inwards while DIR is low; the drive warns about steps less than 3 ms
// apart. DSKCHG is low from power-up until a step with a disk in the drive. All outputs are open collector, and
// all inputs have their terminating resistors inside. DENSEL is not needed: the drive records whatever comes.
//
// A disk can be put in and taken out while the circuit runs: the bytes of an image on the input "insert", and
// "eject". Either way DSKCHG goes low until the next step with a disk in the drive. The light on the front of the
// drive, on while it is selected and its motor turns, goes out as one byte on the channel "light".
#include <algorithm>
#include <bit>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "../mfm.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { DENSEL, INDEX, MOTEA, DRVSB, DRVSA, MOTEB, DIR, STEP, WDATA, WGATE, TRK00, WPT, RDATA, SIDE1, DSKCHG };
const char *const kPins[] = {"DENSEL", "INDEX", "MOTEA", "DRVSB", "DRVSA", "MOTEB", "DIR",   "STEP",
                             "WDATA",  "WGATE", "TRK00", "WPT",   "RDATA", "SIDE1", "DSKCHG"};

constexpr Time kPlace = 500 * kNs;           // one place of a track
constexpr std::uint32_t kPlaces = 400'000;   // a turn of 200 ms
constexpr std::uint32_t kWindow = 64;        // places planned at once: 32 µs
constexpr Time kPulse = 300 * kNs, kIndexPulse = 2 * kMs;
constexpr int kCylinders = 83;               // how far the head goes

struct Media {
    std::size_t bytes;
    int cylinders, sectors, places_per_cell, gap3;
};
constexpr Media kMedia[] = {{1474560, 80, 18, 2, 108}, {737280, 80, 9, 4, 84}};

class Drive : public Module {
  public:
    explicit Drive(const Params &p) : protect_(p.flag("protect", false)) {
        tracks_.resize(kCylinders * 2);
        const std::string unit = p.str("select", "A");
        if (unit != "A" && unit != "B")
            throw std::runtime_error("floppy-drive: select must be A or B");
        select_ = unit == "A" ? DRVSA : DRVSB;
        motor_ = unit == "A" ? MOTEA : MOTEB;
        if (std::string f = p.str("image"); !f.empty() && p.flag("inserted", true)) {
            std::ifstream in(f, std::ios::binary);
            if (!in) {
                missing_ = true; // no disk in the drive
                return;
            }
            if (!load({std::istreambuf_iterator<char>(in), {}}))
                throw std::runtime_error("floppy-drive: the image must have 737280 bytes (720 KB) or 1474560 (1.44 MB)");
        }
    }

    void start() override {
        if (missing_)
            warn("no-disk", "the image file does not exist, so the drive is empty");
        for (const int pin : {select_, motor_, int(STEP), int(WGATE), int(SIDE1)})
            sensitive(pin);
        for (const int pin : {INDEX, TRK00, WPT, RDATA, DSKCHG})
            drive(pin, Level::Z, 0);
        update();
    }

    void on_change() override {
        if (changed(motor_)) {
            const bool on = !bit(motor_);
            if (on && !spinning_)
                origin_ = now() - Time(stopped_at_) * kPlace;
            else if (!on && spinning_)
                stopped_at_ = place();
            spinning_ = on;
        }
        const bool selected = !bit(select_);
        if (selected && changed(STEP) && bit(STEP)) {
            if (stepped_ && now() - last_step_ < 3 * kMs)
                warn("step-rate", "the head stepped less than 3 ms after the last step", now() - last_step_, 3 * kMs);
            stepped_ = true;
            last_step_ = now();
            cylinder_ = std::clamp(cylinder_ + (bit(DIR) ? -1 : 1), 0, kCylinders - 1);
            if (media_)
                changed_ = false;
        }
        const bool gate = selected && !bit(WGATE) && spinning_ && media_ && !protect_;
        if (gate && !writing_)
            begin_write();
        else if (!gate && writing_)
            end_write();
        if (writing_ && changed(WDATA) && !bit(WDATA))
            written_.push_back(place());
        if (!writing_)
            side_ = !bit(SIDE1);
        update();
    }

    void on_event(std::uint32_t tag) override {
        if (tag != serial_)
            return; // planned before the drive changed
        plan();
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t> bytes) override {
        if (channel == "set") {
            const std::string_view text(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            if (text.starts_with("protect="))
                protect_ = text == "protect=true" || text == "protect=1";
        } else if (channel == "insert") {
            if (!load({bytes.begin(), bytes.end()}))
                warn("image", "the image must have 737280 bytes (720 KB) or 1474560 (1.44 MB), so the drive stays empty");
        } else if (channel == "eject") {
            load({});
        } else {
            return;
        }
        update();
    }

    std::vector<MemoryView> memories() override {
        if (image_.empty())
            return {};
        return {{"disk", image_, true, true}};
    }

  private:
    // Puts a disk in the drive, or takes it out with no bytes. False: they are no image, and the drive is empty.
    bool load(std::vector<std::uint8_t> bytes) {
        if (writing_) { // what was being written is lost
            writing_ = false;
            sensitive(WDATA, Edge::None);
        }
        const bool none = bytes.empty();
        image_ = std::move(bytes);
        media_ = nullptr;
        for (const Media &m : kMedia)
            if (m.bytes == image_.size())
                media_ = &m;
        if (!media_)
            image_.clear();
        for (auto &t : tracks_)
            t.clear();
        changed_ = true;
        track_ = -1; // plans the pulses again
        return media_ || none;
    }

    std::uint32_t place() const {
        if (!spinning_)
            return stopped_at_;
        return static_cast<std::uint32_t>((now() - origin_) / kPlace % kPlaces);
    }
    bool answering() const { return !bit(select_) && media_; }

    // The outputs, and the plan of the pulses of the next window.
    void update() {
        const bool selected = !bit(select_);
        drive(TRK00, selected && cylinder_ == 0 ? Level::Low : Level::Z, ns(500));
        drive(WPT, selected && media_ && protect_ ? Level::Low : Level::Z, ns(500));
        drive(DSKCHG, selected && changed_ ? Level::Low : Level::Z, ns(500));
        if (const bool lit = selected && spinning_; lit != lit_) {
            lit_ = lit;
            const std::uint8_t b = lit ? 255 : 0;
            emit("light", {&b, 1});
        }
        const bool reading = answering() && spinning_;
        const int track = cylinder_ * 2 + side_;
        if (reading != reading_ || track != track_) {
            reading_ = reading;
            track_ = track;
            serial_++;
            drive(RDATA, Level::Z, 0); // cancels the pulses that were planned
            drive(INDEX, Level::Z, 0);
            if (reading_)
                plan();
        }
    }

    // Puts the flux transitions and the index pulse of the next window on the pins.
    void plan() {
        const std::uint32_t at = place();
        const Time into = (now() - origin_) % kPlace; // where the current place began
        const std::vector<std::uint64_t> &bits = track(track_);
        for (std::uint32_t i = 0; i < kWindow; i++) {
            const std::uint32_t p = (at + i) % kPlaces;
            const Time when = Time(i) * kPlace - into;
            if (when < 0)
                continue; // began before now
            if (p == 0) {
                drive(INDEX, Level::Low, when, Strength::Strong, DelayMode::Transport);
                drive(INDEX, Level::Z, when + kIndexPulse, Strength::Strong, DelayMode::Transport);
            }
            if (!writing_ && !bits.empty() && bits[p >> 6] >> (p & 63) & 1) {
                drive(RDATA, Level::Low, when, Strength::Strong, DelayMode::Transport);
                drive(RDATA, Level::Z, when + kPulse, Strength::Strong, DelayMode::Transport);
            }
        }
        schedule(Time(kWindow) * kPlace - into, serial_);
    }

    // The flux of the track under the head; made from the image the first time.
    std::vector<std::uint64_t> &track(int number) {
        std::vector<std::uint64_t> &t = tracks_[number];
        if (!t.empty() || !media_ || number / 2 >= media_->cylinders)
            return t;
        t.assign(kPlaces / 64 + 1, 0);
        const int size = 512, per = media_->places_per_cell;
        std::uint32_t at = 0;
        auto out = [&](std::uint16_t cells) {
            for (int i = 15; i >= 0; i--, at += per)
                if (cells >> i & 1 && at < kPlaces)
                    t[at >> 6] |= std::uint64_t(1) << (at & 63);
        };
        const std::size_t first = std::size_t(number) * media_->sectors * size;
        mfm::format_track(out, number / 2, number % 2, media_->sectors, 2, {.gap3 = media_->gap3},
                          static_cast<int>(kPlaces / per / 16), [&](int r) {
                              return std::span<const std::uint8_t>(image_).subspan(first + std::size_t(r - 1) * size,
                                                                                   size);
                          });
        return t;
    }

    void begin_write() {
        writing_ = true;
        write_track_ = cylinder_ * 2 + side_;
        write_start_ = place();
        written_.clear();
        sensitive(WDATA); // open collector without a pull-up: from Z to low
        track(write_track_); // made before it changes
    }

    void end_write() {
        writing_ = false;
        sensitive(WDATA, Edge::None);
        std::vector<std::uint64_t> &t = tracks_[write_track_];
        if (t.empty())
            t.assign(kPlaces / 64 + 1, 0);
        const std::uint32_t end = place();
        const std::uint32_t length = (end + kPlaces - write_start_) % kPlaces;
        for (std::uint32_t i = 0; i < length; i++) {
            const std::uint32_t p = (write_start_ + i) % kPlaces;
            t[p >> 6] &= ~(std::uint64_t(1) << (p & 63));
        }
        for (const std::uint32_t p : written_)
            t[p >> 6] |= std::uint64_t(1) << (p & 63);
        read_back(write_track_);
    }

    // Finds the sectors of a track in the format of the image, and stores those with good CRCs.
    void read_back(int number) {
        const int cylinder = number / 2, head = number % 2;
        if (cylinder >= media_->cylinders)
            return;
        const std::vector<std::uint64_t> &t = tracks_[number];
        const int per = media_->places_per_cell;
        mfm::Decoder d;
        int marks = 0, want = 0, got = 0, sector = -1;
        bool id = false;
        std::uint8_t field[520];
        auto cell_at = [&](std::uint32_t p) {
            // A transition counts for the cell that it falls in, so a controller a little off the beat is read too.
            for (std::uint32_t q = p; q < p + static_cast<std::uint32_t>(per); q++) {
                const std::uint32_t r = (q + kPlaces - static_cast<std::uint32_t>(per) / 2) % kPlaces;
                if (t[r >> 6] >> (r & 63) & 1)
                    return true;
            }
            return false;
        };
        int stored = 0;
        // One turn and a sector, so that a sector across the index is found too.
        const std::uint32_t span = kPlaces + 700u * 16u * static_cast<std::uint32_t>(per);
        for (std::uint32_t p = 0; p < span; p += static_cast<std::uint32_t>(per)) {
            const mfm::Decoder::Out o = d.cell(cell_at(p % kPlaces));
            if (o.kind == mfm::Decoder::None)
                continue;
            if (o.kind == mfm::Decoder::Mark) {
                marks = o.value == 0xa1 ? marks + 1 : 0;
                want = got = 0;
                continue;
            }
            if (want) {
                field[got++] = o.value;
                if (got < want)
                    continue;
                std::uint16_t c = mfm::crc(mfm::crc(mfm::crc(0xffff, 0xa1), 0xa1), 0xa1);
                c = mfm::crc(c, std::span<const std::uint8_t>(field, static_cast<std::size_t>(got)));
                if (id) {
                    sector = c == 0 && field[1] == cylinder && field[2] == head && field[3] >= 1 &&
                                     field[3] <= media_->sectors && field[4] == 2
                                 ? field[3]
                                 : -1;
                } else if (c == 0 && sector > 0) {
                    const std::size_t at = (std::size_t(number) * media_->sectors + std::size_t(sector - 1)) * 512;
                    std::copy_n(field + 1, 512, image_.begin() + static_cast<std::ptrdiff_t>(at));
                    stored++;
                    sector = -1;
                }
                want = got = 0;
                marks = 0;
                continue;
            }
            if (marks >= 3 && o.value == mfm::kIdMark) {
                id = true, want = 7, got = 0;
                field[got++] = o.value;
            } else if (marks >= 3 && (o.value == mfm::kDataMark || o.value == mfm::kDeletedMark)) {
                id = false, want = 515, got = 0;
                field[got++] = o.value;
            }
            marks = 0;
        }
        if (!stored)
            warn("format", "a written track has no sector in the format of the image, so the image keeps the old one");
    }

    bool protect_;
    bool missing_ = false;
    int select_ = DRVSA, motor_ = MOTEA;
    std::vector<std::uint8_t> image_;
    const Media *media_ = nullptr;
    std::vector<std::vector<std::uint64_t>> tracks_; // cylinder * 2 + side; empty until used

    int cylinder_ = 0, side_ = 0, track_ = -1;
    bool spinning_ = false, reading_ = false, changed_ = true, stepped_ = false, lit_ = false;
    Time origin_ = 0, last_step_ = 0;
    std::uint32_t stopped_at_ = 0;
    std::uint32_t serial_ = 0;

    bool writing_ = false;
    int write_track_ = 0;
    std::uint32_t write_start_ = 0;
    std::vector<std::uint32_t> written_;
};

} // namespace

THESEUS_MODULE("floppy-drive", Drive, kPins)
