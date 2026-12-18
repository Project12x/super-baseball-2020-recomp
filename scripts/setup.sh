#!/usr/bin/env bash
# Fetches what the build needs into third_party/: neogeorecomp at the
# revision this port is built on, with our patches (patches/: the Neo Geo CD
# board, the high-level CD BIOS and CD audio, a Musashi MULS timing fix),
# libchdr (reads CHD disc images) and the sound-file decoders (a cue sheet's
# WAV, FLAC, MP3 or Ogg Vorbis music tracks). Safe to run again: done steps are skipped.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
dir=$root/third_party/neogeorecomp
url=https://github.com/sp00nznet/neogeorecomp.git
rev=af96b2b4b39b42b392b17bcaa6a74a5f27088202     # v0.2.0
ngcd=$root/patches/neogeorecomp-ngcd.patch
muls=$root/patches/musashi-muls-timing.patch

if [ ! -d "$dir/.git" ]; then
    mkdir -p "$root/third_party"
    git clone --quiet "$url" "$dir"
fi
git -C "$dir" rev-parse --quiet --verify "$rev^{commit}" > /dev/null || git -C "$dir" fetch --quiet origin

applied() { git -C "$1" apply --reverse --check "$2" 2> /dev/null; }

if applied "$dir" "$ngcd"; then
    echo "neogeorecomp: already patched"
else
    if [ -n "$(git -C "$dir" status --porcelain --untracked-files=no -- . ':!ext')" ]; then
        echo "error: $dir has local changes that are not ours; move them aside first" >&2
        exit 1
    fi
    git -C "$dir" checkout --quiet "$rev"
    git -C "$dir" apply "$ngcd"
    echo "neogeorecomp: $rev + Neo Geo CD patch"
fi

git -C "$dir" submodule update --init --quiet
if applied "$dir/ext/musashi" "$muls"; then
    echo "musashi: already patched"
else
    git -C "$dir/ext/musashi" apply "$muls"
    echo "musashi: MULS timing patch"
fi

chdr=$root/third_party/libchdr
chdr_url=https://github.com/rtissera/libchdr.git
chdr_rev=72db197125ab29f1ef3bec4066884ec0e10851c8
if [ ! -d "$chdr/.git" ]; then
    git clone --quiet "$chdr_url" "$chdr"
fi
if [ "$(git -C "$chdr" rev-parse HEAD)" != "$chdr_rev" ]; then
    git -C "$chdr" rev-parse --quiet --verify "$chdr_rev^{commit}" > /dev/null || git -C "$chdr" fetch --quiet origin
    git -C "$chdr" checkout --quiet "$chdr_rev"
fi
echo "libchdr: $chdr_rev"

# Sound-file decoders for cue sheets whose music tracks are WAV, FLAC, MP3 or Ogg Vorbis files:
# single files, public domain or MIT, pinned by commit and checked. (libchdr has a dr_flac of its
# own, built without the checks and the fast seeking a music track wants: ours is apart from it.)
audio=$root/third_party/audio
dr_rev=dfbebc36e7a17a0f9511798c1bd77d96f0e74413
stb_rev=21866938dc8288aec83f31bb02e655a0d3847cd7
fetch() {   # URL FILE SHA256
    if [ ! -f "$audio/$2" ] || ! echo "$3  $audio/$2" | sha256sum --check --status; then
        mkdir -p "$audio"
        curl -fsSL --retry 3 -o "$audio/$2.part" "$1"
        echo "$3  $audio/$2.part" | sha256sum --check --status ||
            { echo "error: $1 is not the file this build expects" >&2; rm -f "$audio/$2.part"; exit 1; }
        mv "$audio/$2.part" "$audio/$2"
    fi
}
fetch "https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/dr_mp3.h" dr_mp3.h \
    bd539c0cafee96a73b6075607aa3caae375ca1eda7eeb8479b87b33b16212570
fetch "https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/dr_flac.h" dr_flac.h \
    bd569c910a7c465e481fd50af84e2871e81e2154e30ac510d98f953cc0d5a546
fetch "https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/dr_wav.h" dr_wav.h \
    b5e762adf507b1d7ed02bc479475b5520a80522f32fa8e25701c4279e50f5969
fetch "https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/LICENSE" dr_libs-LICENSE \
    dd1c647e6f767f8ff4b2dfae0fed314726600a01e0cf1ef556afddd5fa96ff15
fetch "https://raw.githubusercontent.com/nothings/stb/$stb_rev/stb_vorbis.c" stb_vorbis.c \
    97a8febc738e6a29fafc8d8bc557c7f17ad3db7ba6544485f59395cc6008b764
fetch "https://raw.githubusercontent.com/nothings/stb/$stb_rev/LICENSE" stb-LICENSE \
    eb36e45c704dd0b59730115523e089b051852625b4db0a6fe76c991900af20e7
echo "$dr_rev" >"$audio/dr_libs.rev"
echo "$stb_rev" >"$audio/stb.rev"
echo "sound decoders: dr_libs $dr_rev, stb $stb_rev"
