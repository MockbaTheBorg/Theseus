#!/usr/bin/env python3
# Makes an SD card image for the Searle CP/M computer with an SD card. SPDX-License-Identifier: AGPL-3.0-or-later
#
# The layout is that of Grant Searle's 128 MB CompactFlash BIOS: 512-byte blocks, drive N from block N * 16384,
# 32 blocks to a track, 4K allocation blocks, 512 directory entries in the first four. A: keeps CCP and BDOS in
# its reserved track. CP/M itself is not part of Theseus: it comes from CPM22.HEX of Searle's z80sbcFiles.zip,
# and so do the programs, from his package file. The file has holes where nothing was written; copy it to a
# card with: dd if=card.img of=/dev/sdX bs=512 conv=sparse
#
#   mkimage.py CPM22.HEX OUTPUT [--package CPM211FilesPkg.txt] [--com NAME.COM=FILE.HEX ...] [--drives 16]
import argparse, sys

BLOCK = 512
DRIVE = 16384 * BLOCK          # bytes from one drive to the next
TRACK = 32 * BLOCK
ALLOC = 4096
DIRECTORY = 512 * 32           # bytes of directory: four allocation blocks
DRIVE_BLOCKS = [2044] + [2048] * 14 + [512]


def intel_hex(path):
    memory = {}
    for line in open(path):
        line = line.strip()
        if not line.startswith(':'):
            continue
        data = bytes.fromhex(line[1:])
        if sum(data) & 0xff:
            sys.exit(f"{path}: bad checksum in {line}")
        count, address, kind = data[0], data[1] << 8 | data[2], data[3]
        if kind == 1:
            break
        if kind == 0:
            for i in range(count):
                memory[address + i] = data[4 + i]
    return memory


def package(path):
    """Searle's package format: A:DOWNLOAD NAME, U0, then :HEX...>LLSS (length low byte, checksum)."""
    files, name = [], None
    for line in open(path):
        line = line.strip()
        if line.upper().startswith('A:DOWNLOAD '):
            name = line[11:].strip().upper()
        elif line.startswith(':') and name:
            text, _, tail = line[1:].partition('>')
            data = bytes.fromhex(text)
            if len(tail) >= 4 and (int(tail[0:2], 16) != len(data) & 0xff or int(tail[2:4], 16) != sum(data) & 0xff):
                sys.exit(f"{path}: {name} does not match its length or checksum")
            files.append((name, data))
            name = None
    return files


class Drive:
    def __init__(self, image, number):
        self.image, self.number = image, number
        self.start = number * DRIVE + (TRACK if number == 0 else 0)   # A: has one reserved track
        self.blocks = DRIVE_BLOCKS[number]
        self.next_block, self.next_entry = 4, 0
        image.put(self.start, b'\xe5' * DIRECTORY)

    def add(self, name, data):
        base, _, ext = name.partition('.')
        records = (len(data) + 127) // 128
        data += b'\x1a' * (records * 128 - len(data))
        blocks = []
        for at in range(0, len(data), ALLOC):
            if self.next_block >= self.blocks:
                sys.exit(f"drive {chr(65 + self.number)}: full")
            blocks.append(self.next_block)
            self.image.put(self.start + self.next_block * ALLOC, data[at:at + ALLOC])
            self.next_block += 1
        # Each entry holds eight blocks, two logical extents of 128 records.
        for e in range(max(1, (len(blocks) + 7) // 8)):
            mine = blocks[e * 8:e * 8 + 8]
            count = min(records - e * 256, 256)
            last = (count - 1) // 128 if count else 0
            entry = bytes([0]) + base.ljust(8)[:8].encode() + ext.ljust(3)[:3].encode()
            entry += bytes([e * 2 + last, 0, 0, count - last * 128])
            entry += b''.join(b.to_bytes(2, 'little') for b in mine).ljust(16, b'\0')
            if self.next_entry >= 512:
                sys.exit("directory full")
            self.image.put(self.start + self.next_entry * 32, entry)
            self.next_entry += 1


class Image:
    def __init__(self, path):
        self.file = open(path, 'wb')
        self.size = 0

    def put(self, at, data):
        self.file.seek(at)
        self.file.write(data)
        self.size = max(self.size, at + len(data))


def main():
    a = argparse.ArgumentParser(description="SD card image for the Searle CP/M computer with an SD card")
    a.add_argument('cpm', help="CPM22.HEX: CCP and BDOS from D000h")
    a.add_argument('output')
    a.add_argument('--package', help="Searle's package of programs for A:")
    a.add_argument('--com', action='append', default=[], help="NAME.COM=FILE.HEX, a program for A:, from the lowest address of the file")
    a.add_argument('--drives', type=int, default=16, help="drives with an empty directory, from A:")
    o = a.parse_args()

    memory = intel_hex(o.cpm)
    system = bytes(memory.get(0xd000 + i, 0) for i in range(11 * BLOCK))
    if not any(system[:16]):
        sys.exit(f"{o.cpm}: nothing at D000h")
    image = Image(o.output)
    image.put(0, system)
    drives = [Drive(image, n) for n in range(max(1, min(o.drives, 16)))]
    for spec in o.com:
        name, _, path = spec.partition('=')
        m = intel_hex(path)
        # From its lowest address: Searle's DOWNLOAD2.HEX holds code for 0100h at 4100h, as his monitor loads it.
        drives[0].add(name.upper(), bytes(m.get(a, 0) for a in range(min(m), max(m) + 1)))
    if o.package:
        for name, data in package(o.package):
            drives[0].add(name, data)
    image.file.truncate(image.size)
    print(f"{o.output}: {len(drives)} drives, {drives[0].next_entry} files on A:")


main()
