#!/bin/sh
# Cue sheets whose music tracks are sound files (src/disc_audio.c): the disc image made again as
# an ISO of the data track with WAV, FLAC, MP3 and Ogg Vorbis tracks, each read back against the
# image's own. WAV and FLAC must give the same samples; MP3 and Ogg Vorbis the same length (MP3:
# the LAME tag's) and the same music; every one the same frames however the player jumps about.
#   tests/disc_audio_test.sh BUILD_DIR DISC_IMAGE        (needs ffmpeg and python3)
set -eu
tool=$1/sb2020_disc
disc=$2
for t in ffmpeg python3; do command -v $t >/dev/null || { echo "disc audio: needs $t"; exit 2; }; done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

"$tool" "$disc" --iso "$tmp/data.iso" 2>/dev/null
"$tool" "$disc" 2>/dev/null | grep '^track' >"$tmp/all.txt"
# The first two music tracks and the last
tracks=$( (head -2 "$tmp/all.txt"; tail -1 "$tmp/all.txt") | awk '{ print $2 }')
for t in $tracks; do
    grep "^track *$t " "$tmp/all.txt" >>"$tmp/ref.txt"
    "$tool" "$disc" --wav "$t" "$tmp/ref-$t.wav" 2>/dev/null
done

# Correlation of the first 20 s of two WAVs (1 = the same music)
corr() {
    python3 -I -c '
import sys, wave, array, math
def load(p):
    w = wave.open(p); a = array.array("h"); a.frombytes(w.readframes(44100 * 20)); return a
a, b = load(sys.argv[1]), load(sys.argv[2])
n = min(len(a), len(b))
ab = sum(a[i] * b[i] for i in range(n)); aa = sum(v * v for v in a[:n]); bb = sum(v * v for v in b[:n])
print("%.3f" % (ab / math.sqrt(aa * bb) if aa and bb else 0))' "$1" "$2"
}

fail=0
for fmt in wav flac mp3 ogg; do
    d=$tmp/$fmt
    mkdir "$d"
    ln "$tmp/data.iso" "$d/data.iso" 2>/dev/null || cp "$tmp/data.iso" "$d/data.iso"
    printf 'FILE "data.iso" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n' >"$d/disc.cue"
    for t in $tracks; do
        n=$(printf %02d "$t")
        case $fmt in
            wav)  cp "$tmp/ref-$t.wav" "$d/$n.wav"; type=WAVE ;;
            flac) ffmpeg -nostdin -hide_banner -loglevel error -i "$tmp/ref-$t.wav" -c:a flac "$d/$n.flac"; type=WAVE ;;
            mp3)  ffmpeg -nostdin -hide_banner -loglevel error -i "$tmp/ref-$t.wav" -c:a libmp3lame -b:a 192k "$d/$n.mp3"; type=MP3 ;;
            ogg)  ffmpeg -nostdin -hide_banner -loglevel error -i "$tmp/ref-$t.wav" -c:a libvorbis -q:a 5 "$d/$n.ogg"; type=WAVE ;;
        esac
        printf 'FILE "%s.%s" %s\n  TRACK %s AUDIO\n    INDEX 01 00:00:00\n' "$n" "$fmt" "$type" "$n" >>"$d/disc.cue"
    done
    why=
    "$tool" "$d/disc.cue" 2>/dev/null | grep '^track' >"$d/list.txt" || true
    cmp -s "$tmp/ref.txt" "$d/list.txt" || why="$why, track lengths differ"
    for t in $tracks; do
        "$tool" "$d/disc.cue" --wav "$t" "$d/out-$t.wav" 2>/dev/null || { why="$why, track $t unreadable"; continue; }
        case $fmt in
            wav|flac) cmp -s "$tmp/ref-$t.wav" "$d/out-$t.wav" || why="$why, track $t's samples differ" ;;
            *) c=$(corr "$tmp/ref-$t.wav" "$d/out-$t.wav")
               python3 -I -c "import sys; sys.exit(0 if $c >= 0.95 else 1)" || why="$why, track $t isn't the music (correlation $c)" ;;
        esac
    done
    "$tool" "$d/disc.cue" --seek-check >"$d/seek.txt" 2>/dev/null || why="$why, $(cat "$d/seek.txt")"
    if [ -z "$why" ]; then
        echo "disc audio: $fmt ok"
    else
        echo "disc audio: $fmt FAILED${why}"
        fail=1
    fi
done
exit $fail
