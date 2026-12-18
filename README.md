# 2020 Super Baseball (Neo Geo CD) static recompilation

A static recompilation of *2020 Super Baseball* (SNK, Neo Geo CD, 1995) for native Linux and
Windows, made for RecompLauncher. It needs your own disc image; **no game data is in this
repository or its releases**, and nothing derived from it (recompiled C, entry lists, extracted
files, screenshots) is ever committed.

## What you need
- **The game**: a disc image of the Neo Geo CD version, made from your own disc: a `.chd`, or a
  `.cue` with its track files (`.bin`, or an `.iso` with the music as `.wav`, `.flac`, `.mp3` or
  `.ogg` files). The arcade and home cartridge ROMs won't work. No BIOS or other
  system files are needed.
- **The version**: the Japanese release. It still plays in English by default: the Japanese disc
  already has the game's English text, and the *Language* setting switches to Japanese. Other
  versions aren't supported: setup checks the game's files on the disc and refuses a disc whose
  files don't match. Any good copy of the Japanese disc works, whatever the format.
- **Linux**: x86-64 with glibc 2.35 or newer (SteamOS, Ubuntu 22.04+, Debian 12+, Fedora, Arch).
- **Windows**: Windows 10 (version 1903) or 11, x64.

## Playing a release
Download the AppImage (Linux; the tarball is the same thing as a folder) or the zip (Windows)
from the [latest release](https://github.com/owmyback/super-baseball-2020-recomp/releases/latest),
or install it with RecompLauncher, which asks for your disc image and builds the game as its
setup step. Without the launcher, start `super-baseball-2020-recomp` (Windows:
`super-baseball-2020-recomp.exe`, or drop the `.chd`/`.cue` on it): the first time it asks for
your disc image, checks it, keeps a copy (the music is read from it) and builds the game with the
compiler it carries, in a few seconds on a desktop PC. After that it just plays. Esc (or a pad's
Guide button) opens the menu; *How to Play* there explains the controls with your own keys and
buttons. Nothing of the game is in the download. `docs/release.md` has the details.

## Goals
- Native Linux and Windows builds, installed and started from RecompLauncher.
- Any window size or display, from a Steam Deck to 4K; aspect-correct scaling with no forced
  integer steps.
- 120/144 Hz output: the game still ticks at the Neo Geo's 59.19 Hz, with in-between frames
  drawn by interpolating sprites (see `docs/feasibility.md`, "Frame rate").
- A sharper picture than the original 320x224: higher internal resolution for scaled sprites,
  plus filters.
- Xbox and PlayStation controllers, and keyboard; the mouse for menus.
- Achievements: our own set (the game has none), reported to RecompLauncher.

## Status
Version 0.1.0 is out: phases 1 to 7 done (`docs/ROADMAP.md`). The recompiled program runs on
[neogeorecomp](https://github.com/sp00nznet/neogeorecomp) (MIT) with our Neo Geo CD board and
high-level BIOS (`patches/`): attract mode, menus and games, with all of its sound (the YM2610's
effects and voices, and the CD-audio music streamed from your disc image). No system files are
needed. Every recompiled block checks out against the interpreter (`--verify`, 0 mismatches, equal
cycle counts). It plays in an SDL3 window of any size or full screen, with Xbox, PlayStation and
Switch pads (two players) or the keyboard, remappable, and a menu for the display, sound,
controls and language (the game's own English text, or Japanese). The picture is drawn by our
own frame renderer at up to 4x, so shrunk sprites (distant players) keep their detail; it matches
the console's picture line for line at 1x. On a 120, 144 or 240 Hz display it draws in-between
frames, moving each object part of the way to its next place. 25 achievements of our own
(`docs/achievements.md`) are reported to RecompLauncher and listed in the menu. The release is a
Linux AppImage (and tarball) and a Windows zip that build the game on the player's PC from their
disc image, with RecompLauncher's `recomplauncher.json` and CI for both (`docs/release.md`).

## Building from source (Linux)
Needs git, CMake 3.20+, Ninja or make, a C/C++ compiler and SDL 3.2 or newer (Fedora: `SDL3-devel`;
Debian/Ubuntu: `libsdl3-dev`).
```
scripts/setup.sh                       # neogeorecomp v0.2.0 + our patches, libchdr, sound decoders
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSB2020_DISC="/path/to/2020 Super Baseball (JP).chd"
cmake --build build
build/sb2020                           # asks for the disc image the first time
```
The disc image can be a `.chd`, a `.cue` with its `.bin` file(s) (or with `.wav`, `.flac`, `.mp3`
or `.ogg` files for the music), or an `.iso` of the data track (no music then). The build recompiles the program from it, and the game reads its files and music
from it at run time; a build refuses a disc whose program is not the one it was made from.
`build/sb2020_disc IMAGE` lists the audio tracks (`--wav N OUT` writes one out).
`tools/extract_disc.py IMAGE --out game` (Python 3) extracts and SHA-1-checks the data files, for
`-DSB2020_GAME_DIR=game` and `--game-path game` instead.

## Playing
| | Keyboard | Pad |
|---|---|---|
| Move | arrows | d-pad, left stick |
| A B C D | Z X C V | south, east, west, north (A B X Y on Xbox; Cross Circle Square Triangle) |
| Start, Select | Enter, Backspace | Start (Menu, Options, +), Back (View, Share/Create, -) |
| Menu | Esc | Guide (Xbox, PS, Home), or Back + Start together |

How to play (also in the menu, *How to Play*, with your own keys or buttons; from the game's own
controls screen, and tried in the game):
- **Batting**: the stick moves your batter in the box; A swings; hold C to bunt. A strike costs $10.
- **Running**: B with the way to the next base (up for second) sends a runner: a steal as the
  pitcher gets set, or an extra base on a hit. A sends him back.
- **Pitching**: A pitches; hold a direction while the ball flies to bend it that way. B and a
  direction throws to that base (a pickoff).
- **Fielding**: you play the fielder nearest the ball; run him to it, A to jump. With the ball, A
  and a direction throws to that base (up second, right first, left third, down home); B and a
  direction runs there to touch it.
- **Time out**: D, between pitches: pinch hitter or runner, or Team Power-Up (armour, robots),
  paid for with the money good plays earn.
- **Saving**: *1P League* saves to the memory card at every change of sides, as the game always
  did, and also when a game ends (the game itself didn't), so you can stop between games: next
  time, *Data load OK?* and *Yes* show that game's result and go on to the next one.

The first pad is player 1, the second player 2; pads can come and go. In the menu (it pauses the
game): language, fielding, display (window or full screen; picture shape 4:3 / square pixels / stretch; resolution;
shrunk sprites; filter; integer scaling; motion; speed; sync), sound (music and effects volume) and
controls (up to four keys or buttons per control and player). Prompts name the buttons as your pad does. The
mouse works in the menu, and opens it with a right click or the button that shows when it moves; the
game itself doesn't use it. F11 or Alt+Enter switches to full screen, F12 saves a screenshot.

Achievements: 25 of our own, listed with how to earn them in `docs/achievements.md` and in the
menu (*Achievements*: what you have, when you got it, and *Pop-ups* on or off). Only games against
the computer count. Started from RecompLauncher, the game reports them to it and the launcher
shows its own toast instead of the game's.

Fielding: *Original* (default) is the game's own: one of ten set plays, picked by the direction
the ball was hit in, so the pitcher chases balls into the outfield and a baseman can stand on his
bag as a ball rolls by. *Improved* sends the fielders by where the ball comes down: the nearest
infielder goes for it, the pitcher stays in the infield, and first base is always covered. It is
the first of the fixes in `mods/README.md`, new and not much played yet; both sides field by it.

Language: *English* (default) or *Japanese*. The game has both: it picks its language from the
console's region, and shows English on overseas consoles (menus, team and player names, the
score panel, which also gets an elapsed-time clock). English runs it as a European console, which
changes nothing else on a home system: the arcade operator settings that differ by region (play
time, outs per credit) are only read on an arcade board. It changes live, from the next screen
the game draws. `--country 0|1|2` (Japan, USA, Europe) overrides it; `--headless` runs are
Japanese unless given one.

Resolution: *Auto* (default) draws the picture at 2x-4x, as tall as it is on screen or the next
step up (4x from 900 lines); *2x*-*4x* fix it; *Original* shows the console's own 320x224 picture,
drawn line by line. Above 1x, *Shrunk sprites: Smooth* (default) scales a shrunk sprite whole
instead of dropping its lines and pixels as the hardware does (*Original*); full-size sprites are
the same either way. The game shrinks sprites on about half its frames: distant fielders, the
ball, transitions. Filters: *Sharp* (default; even pixels at any size, edges antialiased),
*Smooth* (bilinear), *Pixels* (nearest), *CRT* (scanlines lit like a beam, wider on bright lines;
soft edges), *Smooth edges* (Scale2x twice from 1x: rounded diagonals).

Motion: *Smooth* (default) draws a picture for every refresh of a display faster than 72 Hz
(120, 144, 240 Hz...), with each object part of the way from where it was in the game's last frame
to where it is in its newest, so movement and scrolling step evenly instead of every second, third
or fourth refresh. The picture is one game frame (17 ms) later than without. It needs Sync *Vsync*
and a resolution and filter other than *Original* and *Smooth edges*; *Off* shows only the game's
own frames.

Sync: *Vsync* (default) shows the game's 59.19 Hz frames at the display's own refresh, repeating
a frame where needed (or drawing in-betweens, above). *Variable refresh*, for FreeSync/G-Sync displays, shows each frame once and
the display follows at 59.19 Hz. *Off* times the frames itself and may tear. Speed *Match display*
runs the game at the display's rate where one is close (60, 120, 240 Hz: 1.4% fast) for evenly
spaced frames; the music follows.

Your files (`--user-dir DIR` puts them all in DIR; from RecompLauncher, its data folder,
`RECOMPLAUNCHER_DATA`):
- Linux: `~/.config/super-baseball-2020-recomp/settings.ini`, and `saves/` (the memory card),
  `screenshots/` and `logs/` in `~/.local/share/super-baseball-2020-recomp/`
- Windows: all of them in `%LOCALAPPDATA%\super-baseball-2020-recomp\`

`settings.ini` is plain `key = value` lines; lines it doesn't know (RecompLauncher's) are kept.
`achievements.txt`, next to `saves/`, has the achievements you've earned and when.
The disc image is remembered there (`disc =`). `logs/sb2020.log` is the last run's log (the two
before are `.1` and `.2`); it goes to the terminal too.

## Testing
Useful runtime options: `--headless` (no window, as fast as it goes, none of your files touched),
`--input tests/play.txt` (scripted buttons), `--frames N`, `--screenshot N:FILE.png`, `--verify`,
`--interp`, `--memcard FILE`, `--country 0|1|2`, `--wav FILE`; `--help` lists the rest. Set
`NG_CDDA_LOG=1` to see the music requests, `SB2020_PACE_LOG=1` for frame and sound timing.
`tests/window_test.sh build DISC` drives the window, menu, pad and settings without a display
(SDL's offscreen driver and a virtual pad; the test hooks are described in `src/window.c`), then
runs as if on a 240 Hz display and checks the in-betweens' timing.
`build/sb2020_coverage_test` checks the fielding rules on made-up plays; `--cover-fix` turns them
on in a headless run and `--cover-log` prints each batted ball and what the fielders do
(`mods/infield-coverage.md`).
`build/sb2020_ach_test` (or `ctest --test-dir build`) checks the achievements' rules without the
game; `--ach-log` shows what they see in a headless run, and `tools/launcher_stand_in.py` plays
RecompLauncher's end of the channel (`docs/achievements.md`, "Testing").
`tests/render_test.sh build DISC` checks the frame renderer against the scanline renderer, every
line of 5600 frames (`--render-check`; `--render-check-dump DIR`, `--render-shot FRAME:FILE` and
`--render-bench SCALE` help with it), and that an in-between at the start is the frame before
(`--motion-shot FRAME:FILE` draws some).

## Layout
- `src/`       - the game (`main.c`), the generator (`recomp_main.c`), the disc reader (`disc.c`:
                 CHD via libchdr, CUE/BIN, ISO; `disc_audio.c`, a cue's sound files) and its tool (`disc_tool.c`); the window
                 (`window.c`), input (`input.c`), menu (`menu.c`), settings and folders
                 (`settings.c`), the log file (`log_file.c`); the frame renderer (`render.c`),
                 its check against the scanline renderer (`render_check.c`) and in-between
                 frames (`motion.c`); the achievements' rules (`ach_logic.c`), watching the game
                 for them (`achievements.c`) and the RecompLauncher channel (`launcher.c`); RAM
                 mapping tools for headless runs (`explore.c`)
- `mods/`      - gameplay fixes and a new look, built on the recompilation: the plan
                 (`mods/README.md`) and the first fix, infield coverage (`coverage.c`,
                 `coverage_logic.c`)
- `achievements/` - `sb2020.json`, the list RecompLauncher hosts (`sb2020 --achievements-json`)
- `patches/`   - our changes to neogeorecomp (Neo Geo CD board, high-level BIOS, CD audio) and to
                 Musashi
- `installer/` - `super-baseball-2020-recomp`, the program players start: checks the disc image,
                 keeps it, builds the game with the bundled toolchain, starts it (`docs/release.md`)
- `packaging/` - the release: `build_linux.sh` (in the `Containerfile`), `build_windows.sh`
                 (llvm-mingw; `cmake/llvm-mingw.cmake`), `check_kit.sh`, `notices.sh` and
                 `licenses/`, `sources.sh`, READMEs
- `recomplauncher.json` - RecompLauncher's description of the game: inputs, setup, settings, saves
- `scripts/`   - `setup.sh`: fetches neogeorecomp, libchdr and the sound decoders (dr_libs,
                 stb_vorbis) at pinned revisions, applies patches
- `tests/`     - input scripts for headless runs, `window_test.sh`, `render_test.sh`, `ach_test.c`,
                 `coverage_test.c`, `disc_audio_test.sh` (cue sheets with WAV/FLAC/MP3/Ogg music)
- `docs/`      - `ROADMAP.md` (goals and phases), `feasibility.md` (the analysis),
                 `achievements.md` (the list, and how the game is watched for it), `release.md`
- `tools/`     - `extract_disc.py` (the data files out of a CHD/CUE/ISO, SHA-1 checked),
                 `find_code.py` (68000 code discovery; needs `capstone`), `launcher_stand_in.py`
- `third_party/` - neogeorecomp, libchdr and `audio/` (the decoders), fetched by `setup.sh`; llvm-mingw and SDL3 for
                 Windows, by `build_windows.sh` (gitignored)
- `game/`      - extracted disc files, if you use them (gitignored, copyrighted)

## Licence
This project's code is free software: you can redistribute it and modify it under the terms of the
GNU General Public License as published by the Free Software Foundation, version 3 or (at your
option) any later version ([`LICENSE`](LICENSE)). It comes with no warranty. The patches in
`patches/` change neogeorecomp and Musashi, and are also offered under their licence (MIT), so
they can go upstream.
The releases also hold open-source tools and libraries under their own licences: `NOTICES.txt`,
in each download, lists them and where their source is. The source of the AppImage runtime's
libfuse (LGPL-2.1), which no distribution keeps, is attached to each release as
`third-party-sources.tar.xz`.

The licence covers this project's own code, never the game. 2020 Super Baseball and everything on
its disc belong to their owners. This project isn't affiliated with or endorsed by them, includes
none of the game, and needs your own copy of it.
