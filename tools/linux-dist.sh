#!/bin/sh
# Builds Theseus for 64-bit Linux with its own Qt and packs it into a .tar.xz that runs where it is extracted.
#
#   tools/linux-dist.sh QT_FOLDER [BUILD_FOLDER]
#
# QT_FOLDER is Qt 6 for Linux from the Qt archive, such as ~/Qt/6.10.2/gcc_64: its libraries and plugins go into
# the package. The package runs on systems with a C library as new as the one of the computer that built it; older
# systems build Theseus from its sources. Needs patchelf. The package is written into the build folder,
# build-linux by default.
set -e
qt=${1:?"usage: $0 QT_FOLDER [BUILD_FOLDER]"}
qt=$(cd "$qt" && pwd)
top=$(cd "$(dirname "$0")/.." && pwd)
build=${2:-$top/build-linux}
version=$(sed -n 's/^set(THESEUS_VERSION "\(.*\)").*/\1/p' "$top/CMakeLists.txt")
name=Theseus-$version-linux-x64

cmake -S "$top" -B "$build" -DCMAKE_PREFIX_PATH="$qt" -DCMAKE_BUILD_TYPE=Release -DTHESEUS_NATIVE=OFF > /dev/null
cmake --build "$build" -j"$(nproc)"

out=$build/$name
rm -rf "$out" "$out.tar.xz"
mkdir -p "$out/lib"
cp "$build/theseus" "$build/theseus-gui" "$build/theseus-symbols" "$out/"
(cd "$build" && find modules themes -type f \( -name '*.json' -o -name '*.kicad_sym' -o -name '*.so' \) -print) |
    while read -r f; do
        mkdir -p "$out/$(dirname "$f")"
        cp "$build/$f" "$out/$f"
    done

# The plugins of Qt that the programs use: X11 and Wayland, the portal for file dialogs, compose keys, SVG.
for plugin in platforms/libqxcb platforms/libqwayland wayland-shell-integration/libxdg-shell \
              wayland-decoration-client/libadwaita wayland-decoration-client/libbradient \
              platformthemes/libqxdgdesktopportal platforminputcontexts/libcomposeplatforminputcontextplugin \
              imageformats/libqsvg imageformats/libqico iconengines/libqsvgicon; do
    mkdir -p "$out/plugins/$(dirname $plugin)"
    cp "$qt/plugins/$plugin.so" "$out/plugins/$plugin.so"
done
printf '[Paths]\nPrefix=.\nPlugins=plugins\n' > "$out/qt.conf"

# The libraries of Qt that they need, and those that these need in turn: they find each other in lib.
needed() { readelf -d "$@" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | sort -u; }
files="$out/theseus-gui $out/theseus-symbols $(find "$out/plugins" -name '*.so')"
while :; do
    added=
    for lib in $(needed $files); do
        if [ -e "$qt/lib/$lib" ] && [ ! -e "$out/lib/$lib" ]; then
            cp -L "$qt/lib/$lib" "$out/lib/$lib"
            files="$files $out/lib/$lib"
            added=1
        fi
    done
    [ -n "$added" ] || break
done
for program in theseus-gui theseus-symbols; do patchelf --set-rpath '$ORIGIN/lib' "$out/$program"; done
strip --strip-unneeded "$out/theseus" "$out/theseus-gui" "$out/theseus-symbols"
find "$out/modules" -name '*.so' -exec strip --strip-unneeded {} +

# What a user reads, and the examples as git has them.
(cd "$top" && git ls-files README.md LICENSE THIRD_PARTY.md docs circuits/examples) | while read -r f; do
    mkdir -p "$out/$(dirname "$f")"
    cp "$top/$f" "$out/$f"
done
mkdir -p "$out/licenses"
cp /usr/share/common-licenses/LGPL-3 "$out/licenses/Qt-LGPL-3.0.txt"
cp /usr/share/common-licenses/GPL-3 "$out/licenses/GPL-3.0.txt"
if ls "$out"/lib/libicu* > /dev/null 2>&1; then
    cp "$(ls -d /usr/share/doc/libicu*/copyright | head -n 1)" "$out/licenses/ICU.txt"
fi

(cd "$build" && tar -cJf "$name.tar.xz" "$name")
echo "$build/$name.tar.xz"
