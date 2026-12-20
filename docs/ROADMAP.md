# Roadmap

## Goals
- Native **Linux and Windows** builds, installed and started from RecompLauncher.
- **Any screen size and resolution**: aspect-correct scaling to any window, from a Steam Deck to 4K,
  windowed or full screen.
- **120/144 Hz**: the game ticks at 59.19 Hz; in-between frames come from sprite interpolation.
- **A sharper picture** than 320x224: shrunk sprites drawn with true scaling at a higher internal
  resolution, plus filters.
- **Xbox and PlayStation controllers and keyboard; the mouse for menus.**
- **Achievements**: our own set (the game has none), reported to RecompLauncher.

## Phase 0 - feasibility (done, 2026-12-06)
- `docs/feasibility.md`: Neo Geo CD disc; ~25K 68000 instructions; no overlays, self-modifying code
  or raster effects; 9 BIOS calls; CD audio through the Z80's `$FEF8` hand-off.
- neogeorecomp (`af96b2b`, v0.2.0, MIT) tried on `030_P1.PRG` in its raw-image mode, seeded with
  the 3 vectors and 4 header entries:
  - 44 ms; 3,093 routines, 6,164 dispatch entries; 26,563 unique instructions in the code region
    (+568 harmless guesses in data). It covers all 6 indirect sites `tools/find_code.py` left open;
    only 3 of our 19,812 addresses are missing from it (the interpreter fallback catches those).
  - The 8 generated files compile with `gcc -O2` in ~5 s (~3.6 MB of code).
  - Its runtime is the MVS board and runs the real MVS BIOS, so the CD board and a high-level BIOS
    are ours to add.

## Phase 1 - boot to the title screen, headless (done, 2026-12-06)
neogeorecomp pinned in `third_party/` by `scripts/setup.sh`, our changes in `patches/`:
- **Neo Geo CD board** (`ng_main_cd`): IPL.TXT loader; 2 MB program RAM at `$000000` holding the
  vectors and work RAM; sprite, fix, PCM and Z80 RAM from the disc's files; 8 KB memory card at
  `$800000` (odd bytes); VBlank on IRQ2 and the timer on IRQ1; latch bits that swap in system ROM
  data do nothing.
- **High-level BIOS** (`src/cdbios.c`): native entries at the jump table addresses, checked before
  recompiled code and kept out of `--verify`. Boot, SYSTEM_INT1, SYSTEM_RETURN, SYSTEM_IO (pads,
  repeat, Start into PLAYER_START), CREDIT_CHECK and CREDIT_DOWN (home system: no credits), CARD
  (its own 8 KB layout, saved with `--memcard`), CARD_ERROR, FIX_CLEAR, VIDEOEN; other entries log
  once and return. The stand-in ROM image at `$C00000` says "home system" to code that reads it.
- **L0 shrink table** generated, byte-identical to `000-lo.lo` (CRC32 `5a86cff2`): no system files
  needed.
- **Generator** `ng_recomp_main_cd` (program RAM as the one region; vectors and header entries as
  seeds) and our `CMakeLists.txt`, which recompiles at build time from `SB2020_GAME_DIR`.
- **Cycle accuracy**: MULU/MULS cost 38+2n on a 68000, and `Scc Dn` 6 when true. The emitter
  charged neither, and Musashi missed one bit pair on positive MULS operands (manual: 17-bit source).
  Fixed in both, and `--verify` now totals native against interpreted cycles: equal.

Results:
- Attract mode (intro, title, demos) and Start -> mode select -> team select -> a game, all
  headless. The disc's `.SPR` files have the C ROM layout, but each tile row's four bytes hold
  bitplanes 1, 0, 3, 2 where a C ROM pair interleaved has 0, 2, 1, 3; that went unseen (every
  sprite's colours picked from the wrong entries of the right palette) until a player compared
  it with the hardware, after phase 7, and the loader now puts each row in order (`patches/`).
  A first fix swapped byte pairs, which only got the colours that look the same either way right
  (the score boxes); the field stayed wrong (grey base paths and ground, orange blocks) until
  the order was read from the NeoCD core's sprite decoder.
- `--verify`: 3.36M blocks over 93 s of play, 0 mismatches, cycles equal; 0 interpreted
  instructions and 0 uncovered entry points, so no profile seeds are needed yet.
- `--interp` and native give identical frames (30 s of attract compared).
- 93 s of play runs in 1.7 s headless (3.2 s with `--verify`).
- Sound effects and voices (YM2610 FM/ADPCM) already play; the music is CD audio (phase 2).

## Phase 2 - sound (done, 2026-12-06)
- **Disc reader** (`src/disc.c`): `.chd` through libchdr (BSD-3; bundled LZMA, zlib, zstd and
  FLAC), `.cue` with one or many `.bin` files (INDEX 00/01, MODE1/2048 or /2352, MOTOROLA), `.iso`.
  Data files come from the ISO9660 root directory. The runtime (`--disc`) and the generator
  (`-DSB2020_DISC`) both read the image, so nothing needs extracting; the generator records the
  program's CRC32 and the runtime refuses any other program.
- **CD audio** (toolkit `cdda.c`): command/track pairs as the hardware takes them (low two bits:
  0 play and repeat, 1 play once, 2 pause, 3 resume; above 7 ignored; BCD track), cubic resampling
  from 44.1 kHz into the YM2610's 55.5 kHz, 2 ms fades at starts and stops, unity gain (the disc is
  mastered at about -10 dBFS peak).
- **BIOS**: SYSTEM_IO picks the pair up from Z80 RAM (`$FEF8`, or the word at `$13A` per header
  byte `$107`) and zeroes it, as the driver never does (our reading: the real ROM's handling is
  undocumented). The direct call `$C0056A` works too, and `$10F6D9` (drive ready) is set.
- Checked: the game asks for pause, track 5 once (intro), 7 repeating (menus), 3 once (play ball),
  4 repeating (the game); CHD and CUE/BIN (Redump-style and single-BIN) give byte-identical audio
  and the right data files; track starts and ends line up (pregap of track 2 skipped); no clipping
  over 93 s of play.
- Not exact, by design: interpreted and native runs can start a sound or track a frame apart,
  because interrupts reach native code at block boundaries (screens and game logic still match).

## Phase 3 - platform (SDL3) (done, 2026-12-06)
- Window: any size, aspect-correct (4:3 by default; stretch as an option), full screen, HiDPI, VRR.
- Input: SDL3 gamepads (Xbox, PlayStation, Switch Pro; hot-plug, two players), keyboard;
  remapping; on-screen prompts in the pad's own glyphs. The mouse drives menus (ours, and the
  settings overlay), not the game itself (decided 2026-12-06).
- Settings file (`settings.ini`) shared with RecompLauncher's settings; logs; saves (memory card);
  music and effects volume (`cdda_set_volume` is there for it).

Done as follows:
- **Toolkit hook**: `ng_set_window()` puts the game's own window in place of the toolkit's SDL2
  one (left out of our build, so SDL2 and SDL3 never meet); `ng_set_volume()` scales the YM2610
  (effects) and the CD audio (music). Memory card saves now go to a new file that replaces the old.
- **Window** (`src/window.c`): resizable, high pixel density, borderless full screen (F11,
  Alt+Enter, or the menu). Picture shape 4:3 (default), square pixels or stretch; filters *sharp*
  (SDL's pixel-art scaling: even pixels at any size, edges antialiased), *smooth*, *pixels*;
  optional integer scaling. Screenshots (F12) are the picture as shown, without the bars.
- **Pacing**: *Vsync* presents at the display's rate and starts each game frame when due
  (measured on a 240 Hz display: 59.19 frames/s, 240 presents/s); *Variable refresh* presents once
  per frame, timed (59.19 presents/s); *Off* is timed without vsync. *Match display* speed runs at
  refresh/k when that is within 2% of 59.19 Hz. A present that doesn't wait for the display can't
  spin.
- **Sound**: an SDL audio stream at 55.5 kHz whose rate is nudged up to ±0.5% to hold 60 ms queued;
  on a real-clocked device (a PipeWire null sink) it held 55-64 ms with the correction within
  ±0.05%. Paused with the menu.
- **Input** (`src/input.c`): up to four bindings per control and player (`p1_a = key:Z, pad:a`,
  `axis:leftx-`), defaults by button position; the first pad is player 1, the second player 2;
  connects and disconnects are shown. Button names from the pad's type: A/B/X/Y, Cross/Circle/
  Square/Triangle, Switch's B/A/Y/X, and their Start/Back/Guide/shoulder names.
- **Menu** (`src/menu.c`): Esc, Guide, Back+Start, right click or the mouse's menu button; pauses
  the game; display, sound, controls (add a binding by pressing it, clear, reset), quit. Keyboard,
  pad and mouse (hover, click the arrows, wheel, right click back, click outside to close). After it
  closes, the game sees no input until everything is let go.
- **Files** (`src/settings.c`, `src/log_file.c`): XDG / `%LOCALAPPDATA%` folders as RecompLauncher
  expects; `settings.ini` keeps lines it doesn't know and is replaced whole on save; the disc is
  asked for once (SDL's file dialog) and remembered, and forgotten again if the game won't start
  from it; errors are shown in a message box naming the log; the log rotates (3 kept) and still
  reaches the terminal.
- Checked (offscreen driver, scripted keys, mouse and a virtual pad; `tests/window_test.sh`): menu
  and rebinding with keyboard, PS5 pad and mouse; Switch and PlayStation names; unplugging and
  plugging; settings saved and other lines kept; the three filters, three shapes and integer
  scaling at 1920x1080; music and effects volume (0/0 is silent; music-only and effects-only add up
  to the full mix); `--verify` still 0 mismatches.
- Not yet exercised: full screen on a real display; Windows (built in phase 7's CI).
- Sprite colours (fixed 2026-12-06): the `.SPR` byte order above. Checked against hardware
  footage: the score boxes, the field (red foul ground, orange dirt and base paths, green grass),
  the CYBER-EGG banner, the stadium map.
- Memory card (checked 2026-12-06): *1P League* saves at every change of sides (`$3DE8` calls
  `$C1B6`; one slot for 1P, one for VS 2P): 256 bytes packed at `$104586` with the season's
  games-played and won/lost tables, both teams' money and player upgrades, and the game in
  progress. With a save, *1P League* asks *Data load OK?*, and *Yes* resumes that half-inning.
  The game itself never saves when a game ends: the result goes into the table after GAME SET
  and is first saved at the next game's first change of sides.
- Save at the end of a league game (added 2026-12-06, `src/season.c`): the game's own save runs
  at the final out, before the result is recorded, with the half inning set so that the
  restore's own check (`$3CA0`) ends the game at once. Loading it: GAME SET, the result recorded
  once, the table, the next opponent, the next game. Checked for each way a game ends (home
  ahead after the top of the 9th, visitors ahead after the bottom, a walk-off in the 9th and the
  10th), quitting during GAME SET and during the next game's first half-inning.
- Achievements' RAM flags (fixed 2026-12-06): `(-$7F5E,A5)` and its neighbours are `$1000xx`
  (A5 = `$108000`), not `$1080xx`. The demo, two-player and bunt checks now read the game's
  flags; a stolen base is one where the batter didn't run on the pitch.

## Phase 4 - renderer (done, 2026-12-06)
- A frame renderer from the sprite list (SCB1-4, fix map, palettes), GPU-drawn, pixel-identical to
  the scanline renderer at 1x (golden tests from headless runs).
- Higher internal resolution: shrunk sprites with true scaling instead of dropped lines; sharp
  bilinear, CRT and smoothing filters.

Done as follows:
- **Toolkit hook**: `ng_video_frame()` is a copy of the sprite tables, fix map and palette taken
  at line 240, once the frame's last line is drawn; `ng_video_live()` is the state at any moment;
  `ng_video_gfx()` the decoded tiles and the shrink tables; frame and line observers (headless too)
  for checks.
- **What we found**: the game writes sprite tiles and the fix layer while the screen is drawn,
  about 590 writes a frame, mostly in its top quarter (positions are written in VBlank); the timer
  IRQ is never used, so nothing is a deliberate raster effect. The hardware shows such a change
  from the line it lands on: 337 of 5600 frames in the play script are torn that way. A whole-frame
  renderer draws them from their end state, untorn. Sprites are shrunk on 3210 of the 5600 frames
  (up to 32 at once): distant fielders, the ball, transitions.
- **Renderer** (`src/render.c`), on the CPU rather than the GPU: it is simpler to check exactly,
  needs no shader toolchain on Linux or Windows, and is fast enough (8 threads: 0.04 ms a frame
  at 1x, 0.31 ms at 4x; CRT adds about 0.45 ms). The LSPC's rules as the scanline renderer has
  them: sticky chains, 96 sprites a line, wrap at 512, heights over 32, auto-animation, flips.
  *Original* shrink goes through the L0 table and the 16-pixel patterns; *true* shrink maps each
  output row and column back through the whole sprite (the same halves and mirroring as the L0
  path), so at 2x-4x a shrunk sprite keeps detail the hardware dropped.
- **Window**: Resolution *Auto* (the smallest whole step at least as tall as the picture on screen,
  up to 4x), *2x*-*4x*, or *Original* (the scanline renderer's own picture, tearing and all).
  Filters *CRT* (a beam profile per game line, wider on bright lines, and a 1-2-1 blur along the
  row) and *Smooth edges* (Scale2x twice from 1x) join sharp, smooth and pixels. Settings redraw
  the picture at once, also while paused.
- **Checks** (`tests/render_test.sh`, `--render-check`): before each visible line, the frame
  renderer draws that line from the live state, and all 5600 frames of the play script match the
  scanline renderer exactly. At 3x, the original shrink gives the 1x frame in 3x3 blocks on every
  frame, and so does the true shrink on all 2390 frames without shrunk sprites.
- Not done: a GPU path (not needed for speed, even at 240 Hz in phase 5), widescreen.

## Phase 5 - 120/144 Hz
Keep the last two game frames, draw in-betweens at the display's rate by interpolating each sprite
chain's x/y/shrink; snap on tile changes, jumps and slot reuse; per-scene rules where heuristics
fail. A setting: off (59.19/60) or on (display rate). Adds about one game frame of latency.

Done as follows:
- **What we found**: objects are sprite chains whose shape (length, height) holds from frame to
  frame, and most move a few pixels a frame. But the game swaps most of its objects between two
  sets of slots every frame (129... and 255...), animates some as they move (the HOME RUN ZONE
  sign's tiles change every few frames), and flickers some at 30 Hz (shadows and the batter's box
  outlines: shown every other frame, at the same place). So a slot alone doesn't say which object
  is which, and neither does the first tile.
- **Matching** (`src/motion.c`): between the previous frame and the newest, every pair of chains of
  the same length and height at most 64 pixels apart each way is a candidate; the nearest pairs
  are taken first, a changed first tile or another slot counting as a little further. Over the
  play script, 174,000 chains on screen were matched (45,000 of them moving) and 1,400 were not
  (their slot holds another shape or is free; 19 moved further): those stay where they were, as do
  the flickering ones, so the flicker looks as it did. The in-between is the previous frame's
  picture (tiles, palette, fix layer) with each chain moved part of the way (x, y, each strip's
  width and the height step), so the game is shown one frame late.
- **Renderer**: `render_frame_geom()` takes a fractional place and size per sprite and draws it
  row by row of the output at 2x-4x (the 96-a-line limit and the off-screen test still go by its
  nearest whole place); whole numbers that agree with VRAM draw exactly as `render_frame()`, which
  `--render-check` confirms for every frame (alpha 0 is the previous frame, at 1x and 2x).
- **Window**: with Sync *Vsync* on a display at least 1.2 times as fast as the game, each refresh
  draws an in-between for the moment it will be shown (the next vblank, less half a refresh, so
  they run evenly from 0 to 1 at any rate: 4.05 a frame at 240 Hz, 2.03 at 120). Nothing is
  redrawn while nothing moves. A *Motion* setting (Display menu) turns it off. On the 240 Hz
  display here: 59.197 frames and 239.99 presents a second, 0.25-0.7 ms a picture at 2x.
- **Checks**: the scroll in the PLAY BALL pan steps an even 1 pixel a refresh at 2x and 240 Hz
  (it stalled and jumped every few frames until the HOME RUN ZONE sign's tile changes stopped
  breaking its match). `tests/window_test.sh` runs at a simulated 240 Hz (`SB2020_TEST_REFRESH`)
  and checks that the in-betweens advance a quarter frame a refresh.
- Not done: blending the 30 Hz flicker into steady half-transparent sprites (possible: the chains
  are known), in-betweens for *Original* (the console's own picture) and *Smooth edges*, and with
  *Variable refresh* (there the display already follows the game's 59.19 Hz).

## Between 5 and 6 - English text
The Japanese disc already holds the game's English text (its overseas arcade release): the game
tests the BIOS region byte ($10FD83) wherever it draws text, and shows English on a USA or
European console. Its only other region-dependent code is arcade-only (play time and outs per
credit, gated by the MVS flag; the clock counts up on a home system and ended nothing in 11
minutes of play) or USA-only (credit handling), so English runs as Europe. A *Language* setting
(main menu; `language = english|japanese`, English by default) passes the region at start and
switches it live through `ng_set_country()` (toolkit patch); the next screen drawn uses it.

## Phase 6 - achievements (done, 2026-12-06)
- Map the game's RAM: teams, score, innings, outs, batting/pitching events, game modes, money.
- Our own achievement set (titles, descriptions, conditions), checked once per game frame.
- RecompLauncher's Recomp Achievements channel (`RL_SESSION`; spec: elripalda/RecompAchievements
  `docs/SPEC.md` v1), the same way Backbreaker's runtime does it; an in-game list and pop-up as
  options.

Done as follows (`docs/achievements.md` has the list and the addresses):
- **The set**: the 20 asked for plus 5 bonus ones (Larceny, Hit for the Cycle, Comeback Kids,
  Free Baseball, Heavy Metal); 565 points. Some bring others with them (a perfect game: No-Hit
  and Shutout; a grand slam: Touch 'Em All; the World Series: the pennant; Invincibles: both;
  a triple play: the double play). Pennant Raisers is the `progression` one and the World
  Series the `win`. Only games against the computer count.
- **Watching the game**: a toolkit patch adds code hooks (`ng_add_code_hook()`: a bitmap
  checked at each dispatch, and the interpreter stops at hooked addresses). 18 hooks where the
  game's own code records a pitch, a batter, a result, runs, money for a catch or a steal, a
  purchase, the pennant and the end of a game, plus the score once a frame. Mapped with
  `src/explore.c` (`--snap`, `--poke`, `--bot`) and, while it lasted, write watches in the toolkit.
- **Robbed** replays the ball's last free flight with the game's physics at a jumping catch, and
  asks whether it would have crossed the Home Run Zone high enough. It calls every flight in the
  attract demo right, and a bot game's robbery too.
- **Checked** in headless games: the bot's walks, hit by pitch, inside-the-park homers, an
  immaculate inning (9 pitches, the third strikeout reported after the side is retired) and a
  perfect inning; the demo's zone homers and robberies; a season pushed to its last game with
  `--poke`, then the pennant, the World Series and Invincibles; the computer's robot purchase
  counted as the player's (`--ach-human`). `tests/ach_test.c` feeds the rules made-up games.
- **Launcher**: `src/launcher.c`, our own C client (a Unix socket, or a named pipe on Windows):
  `hello` (console `ngcd`, `memory: false`), an `event` per achievement the first time it is
  earned in a session (again if the game already had it: events have no "earned before"),
  `save_loaded` when a saved game is restored, and `quiet` turns the game's pop-ups off. The
  list the launcher hosts is `achievements/sb2020.json`; `tools/launcher_stand_in.py` tests it.
- **In the game**: `achievements.txt` in the player's files; an *Achievements* page in the menu
  (scrolls: earned or not, points, the date), with *Pop-ups* on or off (`achievement_popups`).
- Not done: Neo Geo isn't one of the spec's consoles yet (`ngcd` is our guess); purchases by the
  player were only checked through the computer's (the bot never had the money).

## Phase 7 - release (done, 2026-12-06: v0.1.0)
- Installer: takes the `.chd` or `.cue`/`.bin`, checks it (data file SHA-1s; in C, so no Python
  needed), keeps it for the music, recompiles and builds on the player's machine, as Backbreaker
  does.
- `recomplauncher.json` with `inputs[].formats` for `.chd` and `.cue`; settings, saves, folders.
- Linux AppImage and Windows zip; CI for both.

Done as follows (`docs/release.md` has all of it):
- **One program** (`installer/`), as RecompLauncher's guide asks: `--prepare` builds (the
  launcher's setup step, with `progress` and `wrong-input` lines), no arguments plays (building
  first if needed). It checks the 9 files `IPL.TXT` loads, keeps the image in its data folder
  (hard link or copy; a CUE's tracks renamed and its sheet rewritten), runs neogeorecomp's
  generator on itself (`--recompile`), compiles the 9 C files in parallel with the bundled clang
  and links them with the kit. 3 seconds; a new release builds again from the kept image.
- **The kit**: the runtime as static libraries (the game's own code built with
  `SB2020_RECOMPILED`, neogeorecomp, cores, libchdr, SDL3) and its link arguments, installed by
  CMake (`--component kit`).
- **Linux**: built in an Ubuntu 22.04 container with clang 23; the AppImage carries clang, lld and
  a glibc 2.35 sysroot, so the game it builds runs on 22.04 and anything newer. 96 MB (the
  tarball 66 MB). Built and played (verified headless) in clean Ubuntu 22.04/24.04, Debian 12/13,
  Fedora 45 and Arch containers.
- **Windows**: cross-compiled with llvm-mingw; the zip carries llvm-mingw's Windows release, cut
  down. 75 MB. Built and played under Wine, achievements channel (named pipe) included.
- **The game under the launcher**: its files in `RECOMPLAUNCHER_DATA`; `RECOMPLAUNCHER_MODE=bigpicture`
  starts it full screen without saving that as the player's choice.
- **CI**: `.github/workflows/build.yml` builds and checks both on every push; a `v*` tag makes a
  draft release.
- **Licence**: GPL-3.0-or-later, as Backbreaker (`patches/` also MIT, for upstream). Each release
  carries `LICENSE.txt` and `NOTICES.txt` (every bundled part, its licence and source: Launchpad
  links for the Ubuntu packages), and `third-party-sources.tar.xz` (the AppImage runtime's libfuse)
  is attached beside it.
- Not done: a real Windows PC, a Steam Deck and RecompLauncher itself; the console id `ngcd` and
  the game id with the launcher's maintainers.

## Post-v0.1.0 milestones (done, 2026-12-20)
- **50% alpha transparency & 30 Hz VFX de-flickering** (`src/render.c`, `transparency = smooth|original`,
  `tests/deflicker_test.c`): draws shadows and 30 Hz flickering effects (such as the HR ball trail)
  every frame at 50% alpha instead of blinking every other frame.
- **Internal resolution up to 8x** (`Auto`, `Original`, `2x`, `3x`, `4x`, `6x`, `8x`).
- **True 16:9 widescreen (`426x224`) & toggleable HUD anchoring** (`mods/widescreen.c`, 4 hooks):
  populates 8 extra scroll columns from the game's real stadium maps, widens sprite culling in
  `r_00B2A2`, skips Fix Layer overscan black columns, and supports `wide_hud = centered|anchored`.
- **Gameplay & QoL fixes** (`mods/README.md`; 52 / 64 hooks used, original Neo Geo rules default):
  fixes #1 (infield coverage), #2 (manual fielder switching), #3 (throw interception filter), #8
  (stands ball ground-rule double), #9 (3-digit scoreboard up to 255), #10 (cross-league
  exhibition), #11 (live batting order & position swapping, 0 hooks), #12a (floating transparent
  back-wall Field Map anchored to the native base diamond `0x04B34A` + off-screen edge arrows,
  pitcher/stationary basemen hidden from the diamond), and #12b (camera look-ahead). Added the
  *Gameplay* submenu, master *Rules preset* (`Original` / `Improved` / `Custom`), and *Lineup &
  Positions* page.
- **Tests:** 12 standalone C unit tests (`ctest` / `scripts/build_windows_local.ps1`), updated
  `tests/window_test.sh` (for the 11-row main menu and *Gameplay* submenu), and `tests/render_test.sh`.

## Later / open
- Remaining gameplay mods (#4 infield fly, #5 runner retreat, #6 lead-offs & pickoffs, #7 CPU batter variety; see `mods/README.md`).
- Whether the CD-board support goes upstream to neogeorecomp.
