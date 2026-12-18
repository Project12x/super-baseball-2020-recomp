#!/usr/bin/env bash
# shellcheck disable=SC2016 # dpkg-query's '${Field}' formats aren't shell expansions
# The Linux release: one folder, packed twice, as RecompLauncher's guide asks:
#   dist/super-baseball-2020-recomp-VERSION-linux-x86_64.AppImage
#   dist/super-baseball-2020-recomp-VERSION-linux-x86_64.tar.xz
# (VERSION: git describe). The folder (dist/linux/AppDir) holds no game content:
#   AppRun, the .desktop file and icon, recomplauncher.json, README.txt, NOTICES.txt, LICENSE.txt
#   usr/bin/super-baseball-2020-recomp   the program players start (installer/main.c)
#   usr/lib/super-baseball-2020-recomp/  its bundle:
#     kit/        the runtime (static libraries, SDL3 too), headers and link arguments
#     toolchain/  clang and lld from apt.llvm.org, with the libraries they load (not glibc's)
#     sysroot/    Ubuntu 22.04's libc6, libc6-dev, linux-libc-dev, libgcc-12-dev and libstdc++
#                 (its static library only): the game a player builds needs glibc 2.35
#     VERSION     a hash of all of the above: a game built with another bundle is built again
#     MANIFEST.txt, NOTICES.txt  every part and version; every licence (packaging/notices.sh)
#
#   packaging/build_linux.sh [-j N]
#
# Runs in the build container (packaging/Containerfile), building and starting it with podman or
# docker (SB2020_CONTAINER_ENGINE picks one). Needs scripts/setup.sh's third_party/; no game files.
set -euo pipefail
REPO=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$REPO"
APP=super-baseball-2020-recomp
LLVM=/usr/lib/llvm-23
jobs=$(nproc 2>/dev/null || echo 4)
while [ $# -gt 0 ]; do
    case "$1" in
        -j) shift; jobs=$1 ;;
        -h|--help) sed -n '3,22p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
say() { printf '[build-linux] %s\n' "$*"; }
die() { printf '[build-linux] ERROR: %s\n' "$*" >&2; exit 1; }

# --- on the host: run this script in the build container -----------------------------------------
if [ ! -d "$LLVM" ] || [ ! -f /usr/local/share/appimage-runtime-x86_64 ]; then
    [ -f third_party/neogeorecomp/src/cdbios.c ] && [ -f third_party/libchdr/CMakeLists.txt ] &&
    [ -f third_party/audio/stb_vorbis.c ] ||
        die "third_party/ is missing or unpatched: run scripts/setup.sh first"
    if [ -n "${SB2020_CONTAINER_ENGINE:-}" ]; then engine=$SB2020_CONTAINER_ENGINE
    elif command -v podman >/dev/null 2>&1; then engine=podman
    elif command -v docker >/dev/null 2>&1; then engine=docker
    else die "needs podman or docker (it runs in the build container, packaging/Containerfile)"
    fi
    tag="sb2020-build:$(sha256sum packaging/Containerfile | cut -c1-12)"
    if ! "$engine" image inspect "$tag" >/dev/null 2>&1; then
        say "building the build container $tag (once, about 10 minutes)"
        "$engine" build -t "$tag" -f packaging/Containerfile packaging
    fi
    # The version is named here: git in the container may not trust a checkout someone else owns
    export SB2020_VERSION=${SB2020_VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}
    run=("$engine" run --rm -v "$REPO:/src" -w /src --security-opt label=disable -e SB2020_VERSION)
    if [ "$engine" = podman ]; then run+=(--userns=keep-id); else run+=(--user "$(id -u):$(id -g)" -e HOME=/tmp); fi
    exec "${run[@]}" "$tag" packaging/build_linux.sh -j "$jobs"
fi

# --- in the container ----------------------------------------------------------------------------
git config --global --add safe.directory '*' 2>/dev/null || true
VERSION=${SB2020_VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}
NAME=$APP-$VERSION-linux-x86_64
OUT=dist/linux
APPDIR=$OUT/AppDir
B=$APPDIR/usr/lib/$APP
rm -rf "$APPDIR" "dist/$NAME.AppImage" "dist/$NAME.tar.xz"
mkdir -p "$APPDIR/usr/bin" "$B" dist

say "the program and the runtime kit ($VERSION)"
cmake -S . -B $OUT/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DSB2020_VERSION="$VERSION" -DSB2020_DISC= -DSB2020_GAME_DIR= >/dev/null
ninja -C $OUT/build -j "$jobs" sb2020_kit super-baseball-2020-recomp sb2020_ach_test sb2020_coverage_test >/dev/null
$OUT/build/sb2020_ach_test >/dev/null || die "the achievements' tests failed"
$OUT/build/sb2020_coverage_test >/dev/null || die "the coverage rules' tests failed"
cmake --install $OUT/build --component kit --prefix "$B/kit" >/dev/null
install -m 755 $OUT/build/$APP "$APPDIR/usr/bin/"
strip "$APPDIR/usr/bin/$APP"

say "toolchain: clang and lld $(clang --version | head -1 | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -1)"
T=$B/toolchain
mkdir -p "$T/bin" "$T/lib"
install -m 755 "$(readlink -f $LLVM/bin/clang)" "$T/bin/clang"
install -m 755 "$(readlink -f $LLVM/bin/lld)" "$T/bin/lld"
ln -s lld "$T/bin/ld.lld"
# Only the resource directory's headers: no sanitizer or profile runtimes are used
major=$(ls $LLVM/lib/clang)
mkdir -p "$T/lib/clang/$major"
cp -a "$LLVM/lib/clang/$major/include" "$T/lib/clang/$major/"
# The shared libraries clang and lld load, except glibc's own, which the player's system has
owners=()
for lib in $(ldd "$T/bin/clang" "$T/bin/lld" | awk '/=> \// { print $3 }' | sort -u); do
    case $(basename "$lib") in
        libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*|ld-linux*|libresolv.so.*) continue ;;
    esac
    install -m 644 "$(readlink -f "$lib")" "$T/lib/$(basename "$lib")"
    owner=$( { dpkg -S "$lib" || dpkg -S "$(readlink -f "$lib")"; } 2>/dev/null | head -1 | cut -d: -f1 || true)
    [ -n "$owner" ] && owners+=("$owner")
done

say "sysroot: Ubuntu 22.04's glibc, libgcc and libstdc++"
S=$B/sysroot
packages=(libc6 libc6-dev linux-libc-dev libgcc-12-dev libstdc++-12-dev)
mkdir -p "$S"
# Headers and libraries (not docs, programs, locales or gconv modules), links kept as links. The
# C++ headers stay out: the player's build compiles only C, and links libstdc++.a.
dpkg -L "${packages[@]}" | grep -E '^/(usr/)?(include|lib|lib64)/' |
    grep -vE '/(gconv|audit|locale)/|\.gz$|^/usr/include/(x86_64-linux-gnu/)?c\+\+/' | while IFS= read -r f; do
        { [ -f "$f" ] || [ -L "$f" ]; } && [ ! -d "$f" ] && printf '%s\n' "${f#/}"
    done | tar -C / -cf - --no-recursion -T - | tar -C "$S" -xf -
# Absolute links would point at the player's own files: made relative, inside the sysroot. Then
# links to what isn't there (the shared libstdc++: the game links it statically) are dropped.
find "$S" -type l | while IFS= read -r link; do
    target=$(readlink "$link")
    case $target in
        /*) ln -sfn "$(realpath -m --relative-to="$(dirname "$link")" "$S$target")" "$link" ;;
    esac
done
find "$S" -xtype l -delete

say "manifest, notices and the bundle's version"
deps=("${packages[@]}" "clang-$major" "lld-$major" "libllvm$major" "libclang-cpp$major")
for o in "${owners[@]}"; do deps+=("$o"); done
mapfile -t deps < <(printf '%s\n' "${deps[@]}" | sort -u)
{
    echo "2020 Super Baseball, recompiled: $APP $VERSION for Linux (x86-64), the parts in its bundle"
    echo "runtime kit $(cat "$B/kit/share/sb2020/version.txt")"
    echo "neogeorecomp $(git -C third_party/neogeorecomp rev-parse --short HEAD) + patches/"
    echo "libchdr $(git -C third_party/libchdr rev-parse --short HEAD)"
    echo "dr_libs $(cut -c1-12 third_party/audio/dr_libs.rev) (dr_wav, dr_flac, dr_mp3), stb $(cut -c1-12 third_party/audio/stb.rev) (stb_vorbis)"
    echo "SDL $(sed -n 's/^ARG SDL3_TAG=//p' packaging/Containerfile)"
    echo "Ubuntu 22.04 and apt.llvm.org packages:"
    for p in "${deps[@]}"; do dpkg-query -W -f='  ${Package} ${Version}\n' "$p" 2>/dev/null || echo "  $p"; done
} >"$B/MANIFEST.txt"
packaging/notices.sh "$B/NOTICES.txt" linux "${deps[@]}"
# What the program compares with the build's: everything the build is made with
(cd "$B" && find kit toolchain sysroot -type f -print0 | sort -z | xargs -0 sha256sum
 sha256sum "../../bin/$APP") | sha256sum | cut -c1-16 >"$B/VERSION"

say "AppImage and tarball"
cat >"$APPDIR/AppRun" <<'RUN'
#!/bin/sh
# Works unpacked too (RecompLauncher, the tarball, --appimage-extract): no APPIMAGE needed
HERE=$(dirname "$(readlink -f "$0")")
exec "$HERE/usr/bin/super-baseball-2020-recomp" "$@"
RUN
chmod 755 "$APPDIR/AppRun"
cat >"$APPDIR/$APP.desktop" <<DESK
[Desktop Entry]
Type=Application
Name=2020 Super Baseball (recompiled)
Comment=Builds 2020 Super Baseball from your own disc image, then plays it
Exec=$APP %f
Icon=$APP
Categories=Game;
Terminal=false
DESK
# A plain 1x1 PNG: no game imagery is shipped
printf '\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00\x1f\x15\xc4\x89\x00\x00\x00\rIDATx\x9cc\xf8\x0f\x04\x00\x09\xfb\x03\xfd\xe3U\xf2\x9c\x00\x00\x00\x00IEND\xaeB`\x82' \
    >"$APPDIR/$APP.png"
ln -s "$APP.png" "$APPDIR/.DirIcon"
install -m 644 recomplauncher.json "$APPDIR/recomplauncher.json"
install -m 644 packaging/README-linux.txt "$APPDIR/README.txt"
cp "$B/NOTICES.txt" "$APPDIR/NOTICES.txt"
install -m 644 LICENSE "$APPDIR/LICENSE.txt"

# Nothing from the game: no disc image, its files or anything made from them
found=$(find "$APPDIR" \( -iname '*.chd' -o -iname '*.cue' -o -iname '*.iso' -o -iname '*.prg' -o -iname '*.spr' \
    -o -iname 'recomp_*.c' -o -iname 'ipl.txt' \) -print)
[ -z "$found" ] || die "game files in the bundle: $found"

# -no-xattrs: the build machine's extended attributes (SELinux labels) don't belong in a release,
# and RecompLauncher's SquashFS reader can't read the extended inodes they make
mksquashfs "$APPDIR" $OUT/fs.squashfs -root-owned -noappend -no-xattrs -comp zstd -Xcompression-level 15 -quiet >/dev/null
cat /usr/local/share/appimage-runtime-x86_64 $OUT/fs.squashfs >"dist/$NAME.AppImage"
chmod 755 "dist/$NAME.AppImage"
rm -f $OUT/fs.squashfs
# The same folder as a tarball, under one top folder, files in a fixed order and owned by nobody
when=$(git log -1 --format=%ct 2>/dev/null || echo 0)
tar -C $OUT --transform "s|^AppDir|$NAME|" --sort=name --owner=0 --group=0 --numeric-owner --mtime="@$when" \
    -cf - AppDir | xz -T"$jobs" -9 >"dist/$NAME.tar.xz"

say "done: dist/$NAME.AppImage ($(du -h "dist/$NAME.AppImage" | cut -f1)), dist/$NAME.tar.xz ($(du -h "dist/$NAME.tar.xz" | cut -f1))"
say "  unpacked $(du -sh "$APPDIR" | cut -f1): toolchain $(du -sh "$T" | cut -f1), sysroot $(du -sh "$S" | cut -f1), kit $(du -sh "$B/kit" | cut -f1)"
