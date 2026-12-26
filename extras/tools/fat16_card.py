#!/usr/bin/env python3
"""Makes a CompactFlash image with one FAT16 partition, and files in its root directory.

usage: fat16_card.py CARD SIZE_MB [FILE[=NAME]...]

SIZE_MB is that of the card in the circuit: 16, 32, 64 or 128. Each FILE is copied under its own name, or
under NAME, in capitals and in the 8.3 form. The image is as big as the card that Theseus simulates.
"""
import struct
import sys
from pathlib import Path

SECTOR = 512
GEOMETRY = {16: (245, 4), 32: (490, 4), 64: (490, 8), 128: (980, 8)}  # cylinders and heads, 32 sectors a track
START = 32  # the first sector of the partition, past the master boot record
ENTRIES = 512  # of the root directory


def short_name(name):
    stem, _, ext = name.upper().rpartition(".") if "." in name else (name.upper(), "", "")
    if not stem or len(stem) > 8 or len(ext) > 3:
        sys.exit(f"{name}: not an 8.3 name")
    return stem.ljust(8).encode() + ext.ljust(3).encode()


def main():
    if len(sys.argv) < 3 or int(sys.argv[2]) not in GEOMETRY:
        sys.exit(__doc__)
    cylinders, heads = GEOMETRY[int(sys.argv[2])]
    total = cylinders * heads * 32
    size = total - START
    per_cluster = 1
    while size // per_cluster > 65524 or per_cluster < 4:  # FAT16 wants 4085 to 65524 clusters
        per_cluster *= 2
    root = ENTRIES * 32 // SECTOR
    fat = 1
    while True:  # the FAT has room for the clusters that remain beside it
        clusters = (size - 1 - 2 * fat - root) // per_cluster
        if (clusters + 2) * 2 <= fat * SECTOR:
            break
        fat += 1
    card = bytearray(total * SECTOR)

    # The master boot record, with one partition.
    kind = 0x06 if size >= 65536 else 0x04
    card[446:462] = struct.pack("<B3sB3sII", 0x00, b"\0\1\0", kind, b"\xfe\xff\xff", START, size)
    card[510:512] = b"\x55\xaa"

    # The boot sector of the partition: its BIOS parameter block.
    boot = START * SECTOR
    bpb = struct.pack("<3s8sHBHBHHBHHHII", b"\xeb\x3c\x90", b"THESEUS ", SECTOR, per_cluster, 1, 2, ENTRIES,
                      size if size < 65536 else 0, 0xF8, fat, 32, heads, START, size if size >= 65536 else 0)
    bpb += struct.pack("<BBBI11s8s", 0x80, 0, 0x29, 0x12345678, b"THESEUS    ", b"FAT16   ")
    card[boot:boot + len(bpb)] = bpb
    card[boot + 510:boot + 512] = b"\x55\xaa"

    fats = boot + SECTOR
    table = [0xFFF8, 0xFFFF]
    directory = fats + 2 * fat * SECTOR
    data = directory + root * SECTOR
    card[directory:directory + 32] = b"THESEUS    " + b"\x08" + bytes(20)  # the volume label
    for n, arg in enumerate(sys.argv[3:], start=1):
        path, _, name = arg.partition("=")
        content = Path(path).read_bytes()
        count = -(-len(content) // (per_cluster * SECTOR))
        first = len(table) if count else 0
        if first + count - 2 > clusters or n >= ENTRIES:
            sys.exit(f"{path}: the card is full")
        for i in range(count):
            table.append(first + i + 1 if i < count - 1 else 0xFFFF)
        at = data + (first - 2) * per_cluster * SECTOR
        card[at:at + len(content)] = content
        entry = short_name(name or Path(path).name) + struct.pack("<B10sHHHI", 0x20, bytes(10), 0, 0x5821, first,
                                                                  len(content))
        card[directory + 32 * n:directory + 32 * n + 32] = entry
    packed = struct.pack(f"<{len(table)}H", *table)
    for i in range(2):
        card[fats + i * fat * SECTOR:fats + i * fat * SECTOR + len(packed)] = packed
    Path(sys.argv[1]).write_bytes(card)


main()
