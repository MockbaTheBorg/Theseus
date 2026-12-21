// Loads raw binary or Intel HEX images into a memory. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace theseus {

// The part of an image that one chip takes. A program can be spread over several chips: each begins at its own
// address of the file, and on a wide bus each takes every second byte (or every fourth).
struct Piece {
    std::int64_t offset = -1; // address in the file of the first byte of the chip; -1: the file is for this chip alone
    int every = 1, lane = 0;  // takes the bytes at offset + lane, offset + lane + every, ...
};

// The parameters "offset" and "lanes" that the library adds to an image with "pieces": true.
inline Piece piece_of(const std::map<std::string, std::string> &params) {
    Piece p;
    const auto offset = params.find("offset");
    if (offset != params.end() && !offset->second.empty()) {
        std::size_t used = 0;
        p.offset = static_cast<std::int64_t>(std::stoull(offset->second, &used, 0)); // 0x4000 or 16384
        if (used != offset->second.size())
            throw std::runtime_error("offset '" + offset->second + "' is not an address");
    }
    const auto lanes = params.find("lanes");
    if (lanes != params.end() && lanes->second != "all") {
        p.every = 2;
        p.lane = lanes->second == "odd";
        if (p.offset < 0)
            p.offset = 0;
    }
    return p;
}

inline void load_image(const std::string &path, std::span<std::uint8_t> mem, Piece piece = {}) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        throw std::runtime_error("cannot open image '" + path + "'");
    std::vector<char> data((std::istreambuf_iterator<char>(f)), {});
    auto fail = [&](const char *why) { throw std::runtime_error("image '" + path + "': " + why); };
    const bool whole = piece.offset < 0;
    auto put = [&](std::uint64_t address, std::uint8_t b) {
        if (whole) {
            if (address >= mem.size())
                fail("data outside the memory");
            mem[address] = b;
            return;
        }
        if (address < static_cast<std::uint64_t>(piece.offset))
            return;
        const std::uint64_t at = address - static_cast<std::uint64_t>(piece.offset);
        if (at % static_cast<std::uint64_t>(piece.every) == static_cast<std::uint64_t>(piece.lane) &&
            at / static_cast<std::uint64_t>(piece.every) < mem.size())
            mem[at / static_cast<std::uint64_t>(piece.every)] = b; // what lies outside belongs to another chip
    };

    // An image as large as the memory is binary, even if its first byte looks like HEX.
    if (data.empty() || data[0] != ':' || (whole && data.size() == mem.size())) {
        if (whole && data.size() > mem.size())
            fail("larger than the memory");
        for (std::size_t i = 0; i < data.size(); i++)
            put(i, static_cast<std::uint8_t>(data[i]));
        return;
    }
    std::size_t pos = 0;
    auto nibble = [&]() -> unsigned {
        if (pos >= data.size())
            fail("truncated HEX record");
        char c = data[pos++];
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        fail("invalid HEX digit");
        return 0;
    };
    std::uint32_t base = 0;
    while (pos < data.size()) {
        if (data[pos] != ':') { // line ends, trailing ^Z
            pos++;
            continue;
        }
        pos++;
        unsigned sum = 0;
        auto byte = [&] {
            unsigned hi = nibble(), b = hi << 4 | nibble();
            sum += b;
            return b;
        };
        unsigned len = byte(), addr = byte() << 8;
        addr |= byte();
        unsigned type = byte();
        std::vector<std::uint8_t> rec(len);
        for (auto &b : rec)
            b = static_cast<std::uint8_t>(byte());
        byte();
        if (sum & 0xff)
            fail("HEX checksum error");
        if (type == 1)
            return;
        if ((type == 2 || type == 4) && len == 2)
            base = (rec[0] << 8 | rec[1]) << (type == 2 ? 4 : 16);
        if (type == 0)
            for (unsigned i = 0; i < len; i++) {
                put(std::uint64_t(base) + addr + i, rec[i]);
            }
    }
}

inline void save_image(const std::string &path, std::span<const std::uint8_t> mem, bool hex) {
    std::ofstream f(path, std::ios::binary);
    if (!hex) {
        f.write(reinterpret_cast<const char *>(mem.data()), static_cast<std::streamsize>(mem.size()));
    } else {
        std::string out;
        unsigned sum = 0;
        auto byte = [&](std::size_t v) {
            out += "0123456789ABCDEF"[v >> 4 & 15];
            out += "0123456789ABCDEF"[v & 15];
            sum += static_cast<unsigned>(v);
        };
        auto record = [&](std::size_t addr, unsigned type, std::span<const std::uint8_t> bytes) {
            out += ':';
            sum = 0;
            byte(bytes.size());
            byte(addr >> 8 & 0xff);
            byte(addr & 0xff);
            byte(type);
            for (std::uint8_t b : bytes)
                byte(b);
            byte(-sum & 0xff);
            out += '\n';
        };
        for (std::size_t a = 0; a < mem.size(); a += 16) {
            if (a && !(a & 0xffff)) {
                const std::uint8_t high[] = {static_cast<std::uint8_t>(a >> 24), static_cast<std::uint8_t>(a >> 16)};
                record(0, 4, high);
            }
            record(a & 0xffff, 0, mem.subspan(a, mem.size() - a < 16 ? mem.size() - a : 16));
        }
        record(0, 1, {});
        f.write(out.data(), static_cast<std::streamsize>(out.size()));
    }
    if (!f.flush())
        throw std::runtime_error("cannot write '" + path + "'");
}

} // namespace theseus
