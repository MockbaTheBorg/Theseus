#!/bin/sh
# Makes the Windows icons logos/app/*.ico from the SVG icons beside them. Needs Inkscape and Python with Pillow.
# Run it from the top of the source tree after changing an icon.
set -e
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for icon in logos/app/*.svg; do
    name=$(basename "$icon" .svg)
    for size in 16 20 24 32 40 48 64 128 256; do
        inkscape --pipe --export-type=png --export-filename=- -w $size -h $size < "$icon" > "$work/$name-$size.png"
    done
    python3 -I -c '
import sys
from PIL import Image
folder, name, out = sys.argv[1:4]
sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
images = [Image.open(f"{folder}/{name}-{s}.png") for s in sizes]
images[-1].save(out, format="ICO", sizes=[(s, s) for s in sizes], append_images=images[:-1])
' "$work" "$name" "logos/app/$name.ico"
done
