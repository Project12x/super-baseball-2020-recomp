#!/bin/sh
# The window, menu, input and settings without a display: SDL's offscreen
# video, no sound, a virtual PS5 pad (real pads ignored) and the keyboard.
#   tests/window_test.sh BUILD_DIR DISC_IMAGE
# Starts a game with the pad, takes a screenshot (F12), lowers the music in
# the menu with the keys, binds R1 to A with the pad, turns achievement
# pop-ups off, switches Fielding to Improved, and quits from the menu (the
# moves follow the main menu's rows: Resume, How to Play, Display, Sound,
# Controls 1 and 2, Achievements, Language, Gameplay, Lineup & Positions, Quit Game).
# Then 12 seconds as if on a 240 Hz display: in-between frames, four presents
# a game frame, each a quarter of the way further.
set -eu
build=$1
disc=$2
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
mkdir -p "$dir/user"
printf '# kept as is\nlauncher_key = keep me\n' > "$dir/user/settings.ini"

events="900:pad:start,960:key:F12"
events="$events,1000:key:Escape,1010:key:Down,1013:key:Down,1016:key:Down,1020:key:Return,1030:key:Left,1040:key:Escape"
events="$events,1050:pad:dpdown,1060:pad:a,1070:pad:dpdown,1075:pad:dpdown,1080:pad:dpdown,1085:pad:dpdown"
events="$events,1100:pad:a,1110:pad:rightshoulder,1130:pad:b,1134:key:Down,1136:key:Down,1138:key:Return,1140:key:Return"
events="$events,1142:key:Escape,1144:key:Down,1146:key:Down,1148:key:Return,1150:key:Down,1152:key:Return,1154:key:Escape,1156:key:Down,1158:key:Down,1162:key:Return"

SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x054c/0x0ce6 \
SB2020_TEST_PAD=ps5 SB2020_TEST_EVENTS=$events \
    "$build/sb2020" --user-dir "$dir/user" --disc "$disc" --frames 3000 >"$dir/out.txt" 2>&1 || {
    cat "$dir/out.txt"; echo "FAIL: exit code"; exit 1; }

fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
ini=$dir/user/settings.ini
check "settings.ini keeps other lines" "grep -q '^# kept as is' '$ini' && grep -q '^launcher_key = keep me' '$ini'"
check "music volume 90" "grep -q '^music_volume = 90' '$ini'"
check "English by default" "grep -q '^language = english' '$ini' && grep -q 'country 2' '$dir/out.txt'"
check "R1 bound to A" "grep -q '^p1_a = key:Z, pad:a, pad:rightshoulder' '$ini'"
check "achievement pop-ups off" "grep -q '^achievement_popups = 0' '$ini'"
check "a screenshot" "ls '$dir/user/screenshots/'*.png >/dev/null 2>&1"
check "the log" "grep -q '^\[window\]' '$dir/user/logs/sb2020.log'"
check "fielding switched to improved" "grep -q '^fix_infield_coverage = 1' '$ini' && grep -q 'infield coverage: our rules' '$dir/out.txt'"
check "quit from the menu" "grep -q 'quit from the menu' '$dir/out.txt'"
[ $fail = 0 ] || { cat "$dir/out.txt"; exit 1; }

shots=""
for p in $(seq 2400 2440); do shots="$shots,$p:$dir/m$p.png"; done
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x054c/0x0ce6 \
SB2020_TEST_REFRESH=240 SB2020_PACE_LOG=1 SB2020_TEST_SHOTS=${shots#,} \
    "$build/sb2020" --user-dir "$dir/user" --disc "$disc" --frames 700 >"$dir/motion.txt" 2>&1 || {
    cat "$dir/motion.txt"; echo "FAIL: exit code (240 Hz)"; exit 1; }
check "in-between frames on at 240 Hz" "grep -q 'in-between frames on' '$dir/motion.txt'"
# each shot's in-between: 0-1, and a quarter (0.2-0.3) on from the one before (less 1 at a new frame);
# not counting the first step, which reading the first shot back can make a refresh late
check "in-betweens evenly spaced" "grep '^\[test\] shot' '$dir/motion.txt' | awk '{ a = \$NF; if (a < 0 || a > 1) bad++;
    if (n++ > 1) { d = a - p; if (d < 0) d += 1; if (d < 0.2 || d > 0.3) bad++ } p = a } END { exit !(n == 41 && !bad) }'"
check "240 presents and 59.2 frames a second" "awk '/^\[pace\]/ { if (\$2 < 58.6 || \$2 > 59.8 || \$4 < 237 || \$4 > 243) bad++; n++ }
    END { exit !(n >= 1 && !bad) }' '$dir/motion.txt'"
[ $fail = 0 ] || { cat "$dir/motion.txt"; exit 1; }
echo "window test passed"
