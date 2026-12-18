#!/usr/bin/env bash
# The Windows release: dist/super-baseball-2020-recomp-VERSION-windows-x64.zip (VERSION: git
# describe), and the same folder unpacked in dist/windows/. It holds no game content:
#   super-baseball-2020-recomp.exe   the program players start (installer/main.c)
#   recomplauncher.json, README.txt, NOTICES.txt, LICENSE.txt (this project's: GPL-3.0-or-later)
#   bundle/kit/        the runtime (static libraries, SDL3 too), headers and link arguments
#   bundle/toolchain/  llvm-mingw's Windows release, cut down to compiling C and linking: clang,
#                      lld, the MinGW-w64 headers and x86-64 libraries (UCRT), libc++, compiler-rt
#   bundle/VERSION     a hash of the above: a game built with another bundle is built again
#   bundle/MANIFEST.txt, bundle/NOTICES.txt
#
#   packaging/build_windows.sh [-j N] [--deps]
#
# Cross-compiled on Linux with llvm-mingw (on the host, not in the build container): it needs git,
# cmake, ninja, curl, python3, unzip and scripts/setup.sh's third_party/. --deps only fetches and
# builds the cross-compiler and SDL3 (third_party/llvm-mingw, third_party/win64). No game files.
set -euo pipefail
REPO=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$REPO"
APP=super-baseball-2020-recomp
LLVM_MINGW_TAG=20261104
LLVM_MINGW_SHA256=919380403de87dca3c581c2053230cd298af5e891286628ba0613b7fed370926      # Linux host
LLVM_MINGW_WIN_SHA256=552191b5754c49a5a20723276a6fc56541ea1922c4c50b7b669022333fc1b40f  # Windows host
SDL3_TAG=$(sed -n 's/^ARG SDL3_TAG=//p' packaging/Containerfile)
jobs=$(nproc 2>/dev/null || echo 4)
deps_only=0
while [ $# -gt 0 ]; do
    case "$1" in
        -j) shift; jobs=$1 ;;
        --deps) deps_only=1 ;;
        -h|--help) sed -n '2,17p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
say() { printf '[build-windows] %s\n' "$*"; }
die() { printf '[build-windows] ERROR: %s\n' "$*" >&2; exit 1; }
for tool in git cmake ninja curl python3; do command -v $tool >/dev/null 2>&1 || die "$tool is not installed"; done
[ -f third_party/neogeorecomp/src/cdbios.c ] && [ -f third_party/libchdr/CMakeLists.txt ] &&
    [ -f third_party/audio/stb_vorbis.c ] ||
    die "third_party/ is missing or unpatched: run scripts/setup.sh first"

TP=$REPO/third_party
LM=$TP/llvm-mingw
W=$TP/win64
DL=$TP/downloads/llvm-mingw-$LLVM_MINGW_TAG
mkdir -p "$DL" "$W"

fetch() { # fetch <file> <sha256>: a release file of llvm-mingw's, checked
    [ -f "$DL/$1" ] || { say "fetching $1"; curl -fsSL -o "$DL/$1" "https://github.com/mstorsjo/llvm-mingw/releases/download/$LLVM_MINGW_TAG/$1"; }
    echo "$2  $DL/$1" | sha256sum -c --quiet - || die "$DL/$1 doesn't match its checksum"
}

# 1. The cross-compiler: llvm-mingw's release for a Linux host
if [ "$(cat "$LM/.tag" 2>/dev/null)" != "$LLVM_MINGW_TAG" ]; then
    name=llvm-mingw-$LLVM_MINGW_TAG-ucrt-ubuntu-22.04-x86_64.tar.xz
    fetch "$name" "$LLVM_MINGW_SHA256"
    rm -rf "$LM" && mkdir -p "$LM"
    tar -xJf "$DL/$name" -C "$LM" --strip-components=1
    echo "$LLVM_MINGW_TAG" >"$LM/.tag"
fi
# 2. SDL3 for Windows, static, at the build container's tag
if [ "$(cat "$W/.sdl3" 2>/dev/null)" != "$SDL3_TAG" ]; then
    say "SDL3 $SDL3_TAG for Windows"
    src=$TP/downloads/src/sdl
    rm -rf "$src" && git -c advice.detachedHead=false clone -q --depth 1 -b "$SDL3_TAG" https://github.com/libsdl-org/SDL "$src"
    cmake -S "$src" -B "$src/b-win" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$REPO/cmake/llvm-mingw.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$W" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF >/dev/null
    cmake --build "$src/b-win" -j "$jobs" >/dev/null
    cmake --install "$src/b-win" >/dev/null
    echo "$SDL3_TAG" >"$W/.sdl3"
fi
[ $deps_only = 0 ] || { say "ready: cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/llvm-mingw.cmake"; exit 0; }

VERSION=${SB2020_VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}
NAME=$APP-$VERSION-windows-x64
OUT=dist/windows
STAGE=$OUT/$NAME
B=$STAGE/bundle
rm -rf "$STAGE" "dist/$NAME.zip"
mkdir -p "$B"

say "the program and the runtime kit ($VERSION)"
# Musashi's m68kmake makes its opcode tables at build time: built for this machine too, and run in
# place of the cross-compiled one (packaging/host_tool.sh)
mkdir -p $OUT/host
cc -O1 -w -o $OUT/host/m68kmake third_party/neogeorecomp/ext/musashi/m68kmake.c
cmake -S . -B $OUT/build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$REPO/cmake/llvm-mingw.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CROSSCOMPILING_EMULATOR="$REPO/packaging/host_tool.sh;$REPO/$OUT/host" \
    -DSB2020_VERSION="$VERSION" -DSB2020_DISC= -DSB2020_GAME_DIR= >/dev/null
ninja -C $OUT/build -j "$jobs" sb2020_kit $APP sb2020_ach_test sb2020_coverage_test >/dev/null
cmake --install $OUT/build --component kit --prefix "$B/kit" >/dev/null
install -m 755 $OUT/build/$APP.exe "$STAGE/"
"$LM/bin/llvm-strip" "$STAGE/$APP.exe"

say "toolchain: llvm-mingw $LLVM_MINGW_TAG for Windows, cut down"
zip=llvm-mingw-$LLVM_MINGW_TAG-ucrt-x86_64.zip
fetch "$zip" "$LLVM_MINGW_WIN_SHA256"
LW=$OUT/llvm-mingw-win
if [ "$(cat "$LW/.tag" 2>/dev/null)" != "$LLVM_MINGW_TAG" ]; then
    rm -rf "$LW" && mkdir -p "$LW"
    python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$DL/$zip" "$LW"
    echo "$LLVM_MINGW_TAG" >"$LW/.tag"
fi
L=$LW/llvm-mingw-$LLVM_MINGW_TAG-ucrt-x86_64
T=$B/toolchain
major=$(ls "$L/lib/clang")
mkdir -p "$T/bin" "$T/lib/clang/$major/lib/windows" "$T/x86_64-w64-mingw32"
# clang.exe is llvm-mingw's small starter for clang-NN.exe; the .cfg files give clang its defaults
# (compiler-rt, libunwind, libc++, lld); the DLLs are what they load
for f in clang.exe "clang-$major.exe" ld.lld.exe "libLLVM-$major.dll" libclang-cpp.dll libc++.dll libunwind.dll \
    libwinpthread-1.dll x86_64-w64-windows-gnu.cfg x86_64-pc-windows-gnu.cfg mingw32-common.cfg; do
    [ -f "$L/bin/$f" ] || die "llvm-mingw $LLVM_MINGW_TAG has no bin/$f: this list is for its layout"
    cp "$L/bin/$f" "$T/bin/"
done
# The C headers (not C++: the game's C is all that's compiled here), the libraries
mkdir -p "$T/include"
(cd "$L/include" && tar --exclude=./c++ -cf - .) | tar -C "$T/include" -xf -
cp -r "$L/lib/clang/$major/include" "$T/lib/clang/$major/"
cp "$L/lib/clang/$major/lib/windows/libclang_rt.builtins-x86_64.a" "$T/lib/clang/$major/lib/windows/"
cp -r "$L/x86_64-w64-mingw32/lib" "$T/x86_64-w64-mingw32/"
cp "$L/LICENSE.TXT" "$T/"

say "manifest, notices and the bundle's version"
{
    echo "2020 Super Baseball, recompiled: $APP $VERSION for Windows (x64), the parts in its bundle"
    echo "runtime kit $(cat "$B/kit/share/sb2020/version.txt")"
    echo "neogeorecomp $(git -C third_party/neogeorecomp rev-parse --short HEAD) + patches/"
    echo "libchdr $(git -C third_party/libchdr rev-parse --short HEAD)"
    echo "dr_libs $(cut -c1-12 third_party/audio/dr_libs.rev) (dr_wav, dr_flac, dr_mp3), stb $(cut -c1-12 third_party/audio/stb.rev) (stb_vorbis)"
    echo "SDL $SDL3_TAG"
    echo "llvm-mingw $LLVM_MINGW_TAG ($zip, sha256 $LLVM_MINGW_WIN_SHA256): clang and lld $major, MinGW-w64 (UCRT), libc++, compiler-rt"
} >"$B/MANIFEST.txt"
packaging/notices.sh "$B/NOTICES.txt" windows "$L" "$LLVM_MINGW_TAG"
(cd "$B" && find kit toolchain -type f -print0 | sort -z | xargs -0 sha256sum
 sha256sum "../$APP.exe") | sha256sum | cut -c1-16 >"$B/VERSION"

install -m 644 recomplauncher.json "$STAGE/recomplauncher.json"
sed -e 's/$/\r/' packaging/README-windows.txt >"$STAGE/README.txt"
cp "$B/NOTICES.txt" "$STAGE/NOTICES.txt"
sed -e 's/$/\r/' LICENSE >"$STAGE/LICENSE.txt"

found=$(find "$STAGE" \( -iname '*.chd' -o -iname '*.cue' -o -iname '*.iso' -o -iname '*.prg' -o -iname '*.spr' \
    -o -iname 'recomp_*.c' -o -iname 'ipl.txt' \) -print)
[ -z "$found" ] || die "game files in the bundle: $found"

say "zip"
# The same inputs make the same archive: names sorted, one date (the commit's)
python3 -I - "$OUT" "$NAME" "dist/$NAME.zip" "$(git log -1 --format=%ct 2>/dev/null || echo 0)" <<'EOF'
import os, sys, time, zipfile
out, name, target, when = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
date = time.gmtime(max(when, 315532800))[:6]  # a zip's dates start in 1980
paths = []
for root, dirs, files in os.walk(os.path.join(out, name)):
    dirs.sort()
    paths += [os.path.join(root, f) for f in sorted(files)]
with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for p in paths:
        info = zipfile.ZipInfo(os.path.relpath(p, out).replace(os.sep, "/"), date)
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o644 << 16
        with open(p, "rb") as f:
            z.writestr(info, f.read(), compresslevel=9)
EOF
say "done: dist/$NAME.zip ($(du -h "dist/$NAME.zip" | cut -f1)), unpacked $(du -sh "$STAGE" | cut -f1): toolchain $(du -sh "$T" | cut -f1), kit $(du -sh "$B/kit" | cut -f1)"
