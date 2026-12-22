#!/bin/sh
# Builds Theseus for 64-bit Windows on Linux and packs it into a zip that runs where it is extracted.
#
#   tools/windows-dist.sh QT_FOLDER [BUILD_FOLDER]
#
# QT_FOLDER is Qt 6 for Windows, its MinGW build, such as ~/Qt/6.10.2/mingw_64. The Qt of this computer must have
# the same version: its moc and rcc are used. Needs MinGW-w64 (g++, posix threads) and zip. The zip is written into
# the build folder, build-windows by default.
set -e
qt=${1:?"usage: $0 QT_FOLDER [BUILD_FOLDER]"}
qt=$(cd "$qt" && pwd)
top=$(cd "$(dirname "$0")/.." && pwd)
build=${2:-$top/build-windows}
version=$(sed -n 's/^set(THESEUS_VERSION "\(.*\)").*/\1/p' "$top/CMakeLists.txt")
name=Theseus-$version-windows-x64
runtime=$(dirname "$(x86_64-w64-mingw32-g++-posix -print-libgcc-file-name)")

cmake -S "$top" -B "$build" -DCMAKE_TOOLCHAIN_FILE="$top/cmake/mingw-w64.cmake" -DCMAKE_PREFIX_PATH="$qt" \
      -DCMAKE_BUILD_TYPE=Release -DTHESEUS_NATIVE=OFF > /dev/null
cmake --build "$build" -j"$(nproc)"

out=$build/$name
rm -rf "$out" "$out.zip"
mkdir -p "$out"
cp "$build/theseus.exe" "$build/theseus-gui.exe" "$build/theseus-symbols.exe" "$out/"
# The modules as the programs read them, without what Linux builds leave there.
(cd "$build" && find modules themes -type f \( -name '*.json' -o -name '*.kicad_sym' -o -name '*.dll' \) -print) |
    while read -r f; do
        mkdir -p "$out/$(dirname "$f")"
        cp "$build/$f" "$out/$f"
    done

# The runtime of the compiler: the one of this compiler, which Qt runs with too.
for dll in libstdc++-6.dll libgcc_s_seh-1.dll; do cp "$runtime/$dll" "$out/"; done
cp "$(x86_64-w64-mingw32-g++-posix -print-file-name=libwinpthread-1.dll)" "$out/" 2>/dev/null ||
    cp /usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll "$out/"
for dll in Qt6Core Qt6Gui Qt6Widgets Qt6Svg; do cp "$qt/bin/$dll.dll" "$out/"; done
for plugin in platforms/qwindows styles/qmodernwindowsstyle imageformats/qsvg imageformats/qico iconengines/qsvgicon; do
    mkdir -p "$out/$(dirname $plugin)"
    cp "$qt/plugins/$plugin.dll" "$out/$plugin.dll"
done
find "$out" -name '*.exe' -o -name '*.dll' | xargs x86_64-w64-mingw32-strip --strip-unneeded

# What a user reads, and the examples as git has them.
(cd "$top" && git ls-files README.md LICENSE THIRD_PARTY.md docs circuits/examples) | while read -r f; do
    mkdir -p "$out/$(dirname "$f")"
    cp "$top/$f" "$out/$f"
done
mkdir -p "$out/licenses"
cp /usr/share/common-licenses/LGPL-3 "$out/licenses/Qt-LGPL-3.0.txt"
cp /usr/share/common-licenses/GPL-3 "$out/licenses/GPL-3.0.txt"
cp /usr/share/doc/gcc-mingw-w64-base/copyright "$out/licenses/GCC-runtime.txt"
cp /usr/share/doc/mingw-w64-common/copyright "$out/licenses/MinGW-w64.txt"

(cd "$build" && zip -qr9 "$name.zip" "$name")
echo "$build/$name.zip"
