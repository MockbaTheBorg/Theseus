// MFM recording as on PC floppy disks: the cells, the marks with a missing clock, the CRC and the layout of a
// track in the IBM System 34 format. SPDX-License-Identifier: AGPL-3.0-or-later
//
// A data bit takes two cells, a clock cell and a data cell. A cell that holds a one is a flux transition. The
// clock cell is one only between two zero bits. The marks A1 and C2 leave out one clock, which no data can do,
// so they show where the bytes begin.
#pragma once

#include <cstdint>
#include <span>

namespace theseus::mfm {

inline constexpr std::uint16_t kSyncA1 = 0x4489; // A1 without the clock between bits 4 and 5
inline constexpr std::uint16_t kSyncC2 = 0x5224; // C2 without the clock between bits 3 and 4
inline constexpr std::uint8_t kIndexMark = 0xfc, kIdMark = 0xfe, kDataMark = 0xfb, kDeletedMark = 0xf8;
inline constexpr std::uint8_t kGap = 0x4e;

// CRC-CCITT, from FFFF, over the marks, the field and its two CRC bytes: zero when all is well.
inline std::uint16_t crc(std::uint16_t c, std::uint8_t b) {
    c ^= static_cast<std::uint16_t>(b << 8);
    for (int i = 0; i < 8; i++)
        c = static_cast<std::uint16_t>(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1);
    return c;
}
inline std::uint16_t crc(std::uint16_t c, std::span<const std::uint8_t> bytes) {
    for (const std::uint8_t b : bytes)
        c = crc(c, b);
    return c;
}

// Turns bytes into cells, sixteen to a byte, the first cell in bit 15.
class Encoder {
  public:
    std::uint16_t byte(std::uint8_t b) {
        std::uint16_t cells = 0;
        for (int i = 7; i >= 0; i--) {
            const bool d = b >> i & 1;
            cells = static_cast<std::uint16_t>(cells << 2 | (!last_ && !d) << 1 | d);
            last_ = d;
        }
        return cells;
    }
    std::uint16_t mark(std::uint16_t pattern) { // A1 or C2 with its missing clock
        last_ = pattern & 1; // the last data bit
        return pattern;
    }

  private:
    bool last_ = false;
};

// Turns cells back into bytes. The mark A1 sets where a byte begins. C2 is not looked for: its pattern also
// turns up between the bits of ordinary data.
class Decoder {
  public:
    enum Kind { None, Mark, Byte };
    struct Out {
        Kind kind;
        std::uint8_t value;
    };
    Out cell(bool one) {
        window_ = static_cast<std::uint16_t>(window_ << 1 | one);
        if (window_ == kSyncA1) {
            count_ = 0;
            return {Mark, 0xa1};
        }
        if (++count_ < 16)
            return {None, 0};
        count_ = 0;
        std::uint8_t b = 0;
        for (int i = 7; i >= 0; i--)
            b = static_cast<std::uint8_t>(b << 1 | (window_ >> (2 * i) & 1));
        return {Byte, b};
    }

  private:
    std::uint16_t window_ = 0;
    int count_ = 0;
};

// The layout of a track that a PC formats, in bytes.
struct Layout {
    int gap4a = 80, gap1 = 50, gap2 = 22, gap3 = 84, sync = 12;
};

// Writes a whole track in the System 34 format: `out(cells)` takes sixteen cells at a time, the first in bit
// 15. `sector(r)` gives the data of sector r, and `total` is the length of the track in bytes.
template <class Out, class Data>
void format_track(Out out, int cylinder, int head, int sectors, int size_code, const Layout &l, int total,
                  Data sector) {
    Encoder e;
    int written = 0;
    auto bytes = [&](std::uint8_t b, int n) {
        for (int i = 0; i < n; i++, written++)
            out(e.byte(b));
    };
    auto marks = [&](std::uint16_t pattern) {
        for (int i = 0; i < 3; i++, written++)
            out(e.mark(pattern));
    };
    auto field = [&](std::span<const std::uint8_t> f) {
        std::uint16_t c = crc(crc(crc(crc(0xffff, 0xa1), 0xa1), 0xa1), f);
        for (const std::uint8_t b : f)
            bytes(b, 1);
        bytes(static_cast<std::uint8_t>(c >> 8), 1);
        bytes(static_cast<std::uint8_t>(c), 1);
    };
    bytes(kGap, l.gap4a);
    bytes(0, l.sync);
    marks(kSyncC2);
    bytes(kIndexMark, 1);
    bytes(kGap, l.gap1);
    const int size = 128 << size_code;
    for (int r = 1; r <= sectors; r++) {
        bytes(0, l.sync);
        marks(kSyncA1);
        const std::uint8_t id[] = {kIdMark, static_cast<std::uint8_t>(cylinder), static_cast<std::uint8_t>(head),
                                   static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(size_code)};
        field(id);
        bytes(kGap, l.gap2);
        bytes(0, l.sync);
        marks(kSyncA1);
        const std::span<const std::uint8_t> data = sector(r);
        const std::uint16_t c = crc(crc(crc(crc(crc(0xffff, 0xa1), 0xa1), 0xa1), kDataMark), data.first(size));
        bytes(kDataMark, 1);
        for (int i = 0; i < size; i++)
            bytes(data[i], 1);
        bytes(static_cast<std::uint8_t>(c >> 8), 1);
        bytes(static_cast<std::uint8_t>(c), 1);
        bytes(kGap, l.gap3);
    }
    if (written < total)
        bytes(kGap, total - written);
}

} // namespace theseus::mfm
