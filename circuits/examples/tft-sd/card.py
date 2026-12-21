# Makes card.img for the demo: block 0 with the mark "THS" and a count of starts, blocks 1 to 48 with a
# picture of 128 x 96 dots in RGB565, high byte first. SPDX-License-Identifier: AGPL-3.0-or-later
import math, struct, sys

out = bytearray(512)
out[0:4] = b"THS1"
for y in range(96):
    for x in range(128):
        # rings of colour around two centres, over a dark sky
        a = math.hypot(x - 40, y - 48) / 6
        b = math.hypot(x - 92, y - 40) / 9
        v = (math.sin(a) + math.sin(b) + 2) / 4
        r = int(31 * (0.5 + 0.5 * math.sin(6.28 * v)))
        g = int(63 * (0.5 + 0.5 * math.sin(6.28 * v + 2.1)))
        bl = int(31 * (0.5 + 0.5 * math.sin(6.28 * v + 4.2)))
        out += struct.pack(">H", r << 11 | g << 5 | bl)
open(sys.argv[1] if len(sys.argv) > 1 else "card.img", "wb").write(out)
