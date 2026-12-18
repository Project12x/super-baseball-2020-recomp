#!/usr/bin/env bash
# shellcheck disable=SC2016 # dpkg-query's '${Field}' formats aren't shell expansions
# The release's NOTICES.txt: every third-party part the bundle carries, with its licence and where
# its source is. Called by build_linux.sh (in the build container) and build_windows.sh. This
# project's own code is under LICENSE (GPL-3.0-or-later), which the release carries as LICENSE.txt.
#
#   packaging/notices.sh OUT linux PACKAGE...     the Ubuntu packages copied into the bundle
#   packaging/notices.sh OUT windows LLVM_MINGW_DIR TAG
set -euo pipefail
REPO=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$1 system=$2
shift 2
TP=$REPO/third_party

section() { printf '\n%s\n%s\n' "================================================================================" "$1"; }
# The comment a source file starts with, for the parts whose licence is only there
leading_comment() { awk 'NR==1 && !/^\/\*/ { exit } { print } /\*\// { exit }' "$1"; }
pin() { sed -n "s/^ARG $1=//p" "$REPO/packaging/Containerfile"; }

{
    echo "2020 Super Baseball, recompiled: third-party notices"
    echo
    echo "This program and its bundle hold no game content: the game is built on your PC from your own"
    echo "disc image. This project's own code (the program, and the game's runtime in kit/) is free"
    echo "software under the GNU General Public License, version 3 or any later version: LICENSE.txt."
    echo "Its source: https://github.com/$(sed -n 's/^ *"repo": *"\([^"]*\)".*/\1/p' "$REPO/recomplauncher.json"), commit"
    echo "$(git -C "$REPO" rev-parse HEAD 2>/dev/null || echo unknown). The bundle also carries the parts below, each under its"
    echo "own licence."

    section "neogeorecomp (MIT): the Neo Geo runtime and 68000 recompiler"
    echo "https://github.com/sp00nznet/neogeorecomp $(git -C "$TP/neogeorecomp" rev-parse HEAD 2>/dev/null || echo af96b2b),"
    echo "with this project's patches (patches/ in its repository)"
    echo
    cat "$TP/neogeorecomp/LICENSE"

    section "Musashi (MIT): the 68000 interpreter, part of neogeorecomp"
    echo "https://github.com/kstenerud/Musashi, with this project's patches"
    echo
    sed -n '/^LICENSE AND COPYRIGHT/,/^AVAILABILITY/p' "$TP/neogeorecomp/ext/musashi/readme.txt" | sed '$d'

    section "z80 (MIT): the Z80 emulator, part of neogeorecomp"
    echo "https://github.com/superzazu/z80"
    echo
    cat "$TP/neogeorecomp/ext/z80/LICENSE"

    section "ymfm (BSD-3-Clause): the YM2610 sound chip, part of neogeorecomp"
    echo "https://github.com/aaronsgiles/ymfm"
    echo
    cat "$TP/neogeorecomp/ext/ymfm/LICENSE"

    section "libchdr (BSD-3-Clause): reads CHD disc images"
    echo "https://github.com/rtissera/libchdr $(git -C "$TP/libchdr" rev-parse HEAD 2>/dev/null)"
    echo
    cat "$TP/libchdr/LICENSE.txt"

    section "LZMA SDK (public domain), in libchdr"
    cat "$TP"/libchdr/deps/lzma-*/LICENSE

    section "miniz (MIT), in libchdr"
    leading_comment "$(ls "$TP"/libchdr/deps/miniz-*/miniz.h)"
    echo "miniz is distributed under the MIT licence: https://github.com/richgel999/miniz/blob/master/LICENSE"

    section "Zstandard (BSD-3-Clause), in libchdr"
    leading_comment "$(ls "$TP"/libchdr/deps/zstd-*/zstd.h)"
    echo "https://github.com/facebook/zstd/blob/dev/LICENSE"

    section "dr_wav, dr_flac and dr_mp3 (public domain or MIT No Attribution): a cue sheet's music files"
    echo "https://github.com/mackron/dr_libs $(cat "$TP/audio/dr_libs.rev")"
    echo
    cat "$TP/audio/dr_libs-LICENSE"

    section "stb_vorbis (public domain or MIT): a cue sheet's Ogg Vorbis music files"
    echo "https://github.com/nothings/stb $(cat "$TP/audio/stb.rev")"
    echo
    cat "$TP/audio/stb-LICENSE"

    section "dr_flac (public domain or MIT No Attribution), in libchdr"
    sed -n '/^This software is available as a choice of the following licenses/,$p' \
        "$TP/libchdr/include/dr_libs/dr_flac.h" | sed '/^\*\//,$d'

    case $system in
    linux)
        section "SDL3 (zlib)"
        cat /usr/local/share/licenses/SDL3/SOURCE
        echo
        cat /usr/local/share/licenses/SDL3/LICENSE.txt

        section "The AppImage runtime (MIT, with LGPL-2.1, BSD and MIT libraries built in)"
        echo "The start of the AppImage file. libfuse's source, with the runtime's patch to it, is in"
        echo "third-party-sources.tar.xz, attached to each release."
        echo
        cat "$REPO/packaging/licenses/appimage-runtime.txt"

        section "Packages from Ubuntu 22.04 and apt.llvm.org"
        echo "The toolchain (clang and lld, with the libraries they load) and the sysroot the game is"
        echo "linked with (glibc, libgcc, libstdc++, the Linux headers) are these packages' files,"
        echo "unchanged. Each one's source is linked below, at its version; each one's licence is its"
        echo "Debian copyright file, and the licence texts those refer to come last."
        # One copyright file per text: a library and its -dev package share one
        declare -A shown=()
        licences=()
        for p in $(printf '%s\n' "$@" | sort -u); do
            version=$(dpkg-query -W -f='${Version}' "$p")
            src=$(dpkg-query -W -f='${source:Package}' "$p")
            srcversion=$(dpkg-query -W -f='${source:Version}' "$p")
            case $src in
                llvm-toolchain-*)
                    commit=$(sed -n 's/.*+\([0-9a-f]\{12\}\)-.*/\1/p' <<<"$srcversion")
                    where="apt.llvm.org's $src $srcversion, LLVM at https://github.com/llvm/llvm-project commit ${commit:-(see the version)}" ;;
                *) where="https://launchpad.net/ubuntu/+source/$src/$srcversion" ;;
            esac
            f=/usr/share/doc/$p/copyright
            section "$p $version, from $where"
            if [ ! -f "$f" ]; then echo "(no copyright file of its own: see its source package)"; continue; fi
            key=$(sha256sum <"$f" | cut -c1-16)
            if [ -n "${shown[$key]:-}" ]; then
                echo "(its copyright file is the same as ${shown[$key]}'s, above)"
                continue
            fi
            shown[$key]=$p
            cat "$f"
            while IFS= read -r l; do licences+=("$l"); done < <(grep -o '/usr/share/common-licenses/[A-Za-z0-9.+_-]*[A-Za-z0-9+_-]' "$f" || true)
        done
        # The licence texts they refer to, each once (GPL is a link to GPL-3, LGPL to LGPL-3)
        declare -A names=()
        for l in $(printf '%s\n' "${licences[@]}" | sort -u); do
            [ -f "$l" ] || continue
            r=$(readlink -f "$l")
            names[$r]="${names[$r]:+${names[$r]}, }$l"
        done
        for r in $(printf '%s\n' "${!names[@]}" | sort); do
            case ", ${names[$r]}," in
                *", $r,"*) section "${names[$r]}" ;;
                *) section "${names[$r]} (the text of $r)" ;;
            esac
            cat "$r"
        done
        ;;
    windows)
        lm=$1 tag=$2
        section "SDL3 (zlib)"
        echo "https://github.com/libsdl-org/SDL $(pin SDL3_TAG)"
        echo
        cat "$TP/downloads/src/sdl/LICENSE.txt"

        section "llvm-mingw $tag: clang, lld, compiler-rt, libc++, libunwind and MinGW-w64"
        echo "https://github.com/mstorsjo/llvm-mingw/releases/tag/$tag"
        echo
        cat "$lm/LICENSE.TXT"
        for f in "$lm"/x86_64-w64-mingw32/share/mingw32/COPYING*; do
            [ -f "$f" ] || continue
            section "MinGW-w64: $(basename "$f")"
            cat "$f"
        done
        ;;
    *) echo "unknown system: $system" >&2; exit 2 ;;
    esac
} >"$out"
