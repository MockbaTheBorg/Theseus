#!/usr/bin/env python3
"""Reads and writes the files on a CompactFlash image of Grant Searle's CP/M computer.

usage: cpm_card.py CARD list [DRIVE]
       cpm_card.py CARD put DRIVE FILE...      replaces files of the same name
       cpm_card.py CARD get DRIVE NAME [FOLDER]
       cpm_card.py CARD remove DRIVE NAME...

CARD is the image, such as extras/circuits/searle-cpm/memory/CF1.bin. Stop the simulation first: it
rewrites the image when it ends. Only user area 0 is handled. The card must have been formatted.
"""
import os
import re
import sys
from pathlib import Path

BLOCK, ENTRIES, DRIVE = 4096, 512, 8 << 20
RESERVED = 16384  # CP/M itself, at the start of drive A
POINTERS = 8  # blocks of one directory entry, 32K


class Drive:
    def __init__(self, card, letter):
        n = ord(letter.upper().rstrip(":")) - ord("A")
        last = 7 if len(card) < 100 << 20 else 15
        if not 0 <= n <= last:
            sys.exit(f"the card has drives A to {chr(65 + last)}")
        self.card, self.base = card, n * DRIVE + (RESERVED if n == 0 else 0)
        size = (1280 if last == 7 else 512) * BLOCK if n == last else DRIVE
        self.blocks = (size - (RESERVED if n == 0 else 0)) // BLOCK
        for i in range(ENTRIES):
            if card[self.base + 32 * i] not in (*range(32), 0xE5):
                sys.exit("this drive is not formatted")

    def entries(self):
        """Position and contents of every entry in use."""
        for i in range(ENTRIES):
            at = self.base + 32 * i
            if self.card[at] != 0xE5:
                yield at, self.card[at:at + 32]

    @staticmethod
    def name_of(entry):
        text = bytes(c & 0x7F for c in entry[1:12]).decode("ascii")
        return text[:8].rstrip() + ("." + text[8:].rstrip() if text[8:].strip() else "")

    def files(self):
        out = {}
        for _, e in self.entries():
            if e[0] == 0:
                extent = e[12] + 32 * e[14]
                out.setdefault(self.name_of(e), []).append((extent, e))
        return {n: [e for _, e in sorted(list_, key=lambda x: x[0])] for n, list_ in out.items()}

    def read(self, name):
        data = bytearray()
        for e in self.files()[name]:
            extent, records = e[12] + 32 * e[14], e[15]
            start = extent // 2 * 32768
            length = extent % 2 * 16384 + records * 128
            data.extend(bytes(max(0, start - len(data))))
            part = bytearray()
            for i in range(POINTERS):
                b = int.from_bytes(e[16 + 2 * i:18 + 2 * i], "little")
                part += self.card[self.base + b * BLOCK:self.base + (b + 1) * BLOCK] if b else bytes(BLOCK)
            data += part[:length]
        return bytes(data)

    def remove(self, name):
        for at, e in list(self.entries()):
            if e[0] == 0 and self.name_of(e) == name:
                self.card[at] = 0xE5

    def write(self, name, data):
        self.remove(name)
        used = {int.from_bytes(e[16 + 2 * i:18 + 2 * i], "little") for _, e in self.entries() for i in range(POINTERS)}
        free = [b for b in range(ENTRIES * 32 // BLOCK, self.blocks) if b not in used]
        slots = [a for a in range(self.base, self.base + 32 * ENTRIES, 32) if self.card[a] == 0xE5]
        data += b"\x1a" * (-len(data) % 128)
        chunks = [data[i:i + 32768] for i in range(0, len(data), 32768)] or [b""]
        if sum(-(-len(c) // BLOCK) for c in chunks) > len(free) or len(chunks) > len(slots):
            sys.exit(f"{name}: the drive is full")
        base, _, kind = name.partition(".")
        for n, c in enumerate(chunks):
            extent = 2 * n + (1 if len(c) > 16384 else 0)
            records = (len(c) - extent % 2 * 16384) // 128
            blocks = [free.pop(0) for _ in range(-(-len(c) // BLOCK))]
            for i, b in enumerate(blocks):
                at, piece = self.base + b * BLOCK, c[i * BLOCK:(i + 1) * BLOCK]
                self.card[at:at + len(piece)] = piece
            self.card[slots[n]:slots[n] + 32] = (
                b"\0" + base.ljust(8).encode() + kind.ljust(3).encode()
                + bytes([extent % 32, 0, extent // 32, records])
                + b"".join(b.to_bytes(2, "little") for b in blocks).ljust(16, b"\0"))


def cpm_name(path):
    name = Path(path).name.upper()
    if not re.fullmatch(r"[^\s.,;:=?*<>\[\]]{1,8}(\.[^\s.,;:=?*<>\[\]]{0,3})?", name) or not name.isascii():
        sys.exit(f"{path}: not a CP/M file name (8 letters, a dot, 3 letters)")
    return name.rstrip(".")


def main():
    args = sys.argv[1:]
    needs = {"list": 2, "put": 4, "get": 4, "remove": 4}
    if len(args) < 2 or len(args) < needs.get(args[1], 99):
        sys.exit(__doc__)
    path, command, rest = Path(args[0]), args[1], args[2:]
    card = bytearray(path.read_bytes())
    if command == "list":
        for letter in rest[:1] or [chr(65 + i) for i in range(8 if len(card) < 100 << 20 else 16)]:
            files = Drive(card, letter).files()
            if files or rest:
                print(f"{letter.upper().rstrip(':')}:")
            for name in sorted(files):
                e = files[name][-1]
                print(f"  {name:13}{((e[12] + 32 * e[14]) * 128 + e[15]) / 8:8.1f}K")
        return
    drive = Drive(card, rest[0])
    if command == "get":
        name = cpm_name(rest[1])
        if name not in drive.files():
            sys.exit(f"no file {name}")
        (Path(rest[2] if len(rest) > 2 else ".") / name).write_bytes(drive.read(name))
        return
    for f in rest[1:]:
        if command == "put":
            drive.write(cpm_name(f), Path(f).read_bytes())
        else:
            drive.remove(cpm_name(f))
    new = path.with_name(path.name + ".new")
    new.write_bytes(card)
    os.replace(new, path)


main()
