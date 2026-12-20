# Mods

Changes to how 2020 Super Baseball plays, built on the recompilation: fixes for the original's
limits, and later a new look (name, teams, graphics, menus). This folder is the plan and, as each
part is built, its code.

Status (2026-12-20): **fix 1 (stages 1 and 2) and fix 3 are built** (infield coverage in
`infield-coverage.md`, and throw interception filtering in `throws.c`): off by default,
*Fielding: Improved* and *Throw interceptions: Fixed* in the menu turn them on. Everything else is
outline.

## Rules
- **The original stays the default.** Every change is a setting, off unless the player turns it
  on. With all of them off the game plays exactly as it does today: the same frames from the same
  input (a test will check that).
- **Nothing of the game goes in here.** As everywhere in this repository: no disc files, no
  recompiled code, no listings of the program, no art or text taken from it. A mod is our own code
  and data: addresses, offsets and what we do there.
- **The field and the rules are the game's own.** The mod still runs the player's disc; it changes
  decisions (who covers a base, when a runner may go), not the field or the scoring.

## How a mod works
The game is the recompiled 68000 program, and the runtime can step in at any address in it:

- `ng_add_code_hook(addr, fn, user)` (toolkit patch, `patches/`) runs our C function when control
  arrives at `addr`: a routine's start, or the instruction after a call. The function reads and
  writes the registers (`CPU`) and RAM (`ng_r8`/`ng_w8`...).
- A hook may also **redirect**: set `CPU.pc` to skip a routine, or push a return address and call
  one of the game's own routines. `src/season.c` (the save at a game's end) does both, and is the
  model for a behaviour change.
- The limit of 64 hooks (about 20 are used, by achievements and the season save) will need raising: a toolkit
  patch, one constant.

Each mod is one C file here (`mods/<name>.c`) with an `init` that reads its setting and adds its
hooks, built into the runtime by `CMakeLists.txt`, plus rules in pure C where they can be tested
without the game, as `src/ach_logic.c` is. `coverage.c` and `coverage_logic.c` are the first.

Finding the code: `tools/find_code.py` (capstone) for the program, and headless runs with
`--snap`, `--poke`, `--bot` and `--ram-trace` (`src/explore.c`) to see what RAM does.
`docs/achievements.md` has the RAM and hook map so far; `infield-coverage.md` adds the fielders.

## How players get it
Built into the release, switched in two places that share `settings.ini`:

- **RecompLauncher**: a *Gameplay* group in `recomplauncher.json`'s `settings`, one choice per
  fix (`fix_infield_coverage = 0|1`, there now), and later one *Rules: Original / Improved* choice
  that sets them all.
- **The game's menu** (`src/menu.c`): the same choices, with a line on what each changes
  (*Fielding* is on the main page until there are enough for a page of their own).

The launcher's `mods` entry (Thunderstore, GameBanana, loaders) and a `mods` folder with an *Open
Mods Folder* action are for files players add themselves. That fits the later data mods (teams,
graphics), not these fixes.

Decided (2026-12-07): **achievements count with fixes on.** Both sides play by the same rules,
and `src/achievements.c` doesn't look at the settings.

Open questions:
- A save made with fixes on, loaded with them off: the save holds no fielding state, so it should
  just work. To check.
- Two players: both sides get the same rules, from player 1's settings.

## The fixes
The list is the well-known one for this game, plus what play has shown (12). It was written about several versions (it cites the
SNES one), so each item is first checked on the Neo Geo CD game. "Read" means read from the
program, not yet confirmed in play.

| # | Limit | What we know | The fix | Size |
|---|---|---|---|---|
| 1 | Fielders are sent by the ball's direction alone; basemen wait on their bags as a ball rolls by; the pitcher chases balls into the outfield | Read: ten fixed plays picked by direction (`infield-coverage.md`) | Assign fielders by where the ball lands, who is on base and who gets there first | Large; **stages 1 and 2 built** |
| 2 | The player can't choose which fielder to run | Read: the nearest of the nine to the landing point at the hit (`$3096`), never changed | A switch button: the next nearest; the one left takes back his assignment | Medium |
| 3 | A thrown ball is caught by any fielder in its path (the pitcher, most of all) | Throw kind `$1000BE`, target base `+$62`, catch checks `$BE78` / `$BEAE` (`$BE8E` / `$BEC4`) | Only the fielder thrown to (or an active human cutoff) catches a throw in flight; loose or overthrown balls remain recoverable by anyone | Medium; **built** (`mods/throws.c`, `fix_throws`) |
| 4 | No infield fly rule | To map | Runners on first and second (or loaded), under two out, a fair fly an infielder can take: the batter is out, the runners need not go | Medium |
| 5 | A runner who has touched the next base can't go back | To map: the runners' states (`$1000B2` has who is on and who is going) | Let him turn back, tagging the bases in reverse | Large |
| 6 | No lead-offs; a steal starts only as the pitcher delivers | In play: a steal goes "as the pitcher gets set". Lead-offs: to check | Lead-offs with a button, and pickoffs that can catch them | Large |
| 7 | The computer's batters always swing for a straight, hard hit | To map | Aim by the batter's power and the runners: bunts, pulled and opposite-field hits | Medium |
| 8 | A ball deep in the stands can stick there, for an inside-the-park home run | To reproduce (`--bot`, then `--poke` the ball) | Dead ball, ground-rule double | Small |
| 9 | Runs above 99 wrap to 0 | In play (2026-12-07, the visitors' runs poked to 101 in the bottom of the 9th): the panel shows 1, but the game went on after the home side reached 3, so the result reads the real count (one byte a side, game task `+$44`/`+$45`). Only the panel is wrong | Three digits on the panel | Small |
| 10 | Teams of different leagues only meet in the World Series | To map: team select | Any two teams in a single game | Small |
| 11 | Fielding positions and the batting order can't be changed, only players replaced | To map: the lineup (`$2EC4` fills the nine fielders from a nine-byte list) | A lineup page in the time-out menu: swap positions, reorder | Medium |
| 12 | With the ball in play it is hard to see your fielders, most of all in the outfield: the view is a small piece of the field around the ball | From the maintainer's play (2026-12-07); not in the well-known list. Known: where all nine fielders, the runners and the ball are (`infield-coverage.md`). To map: the camera (what it follows, where its place is kept) and how the game builds the field's sprites | Cheapest first: (a) a radar, a small map of the whole field with fielders, runners and ball, drawn by the runtime, and markers at the screen's edge toward your fielders; (b) the camera looking ahead of the ball, toward where it comes down, so the fielder there is on screen sooner; (c) a real zoom out: the game builds sprites for one screen only, so a wider view means the runtime drawing the field from the game's own map and placing the players itself | (a) Medium, (b) Medium, (c) Large |

Order: 1 first (stages 1 and 2 done), then 3 (throws) and 12 (seeing the fielders), which are what
a player meets on every ball in play; 2 with them, as it sits on the same code. Then 9, 8 and 10 as
small wins, then 4, 7, 11, and the runners (5, 6) last, as the largest unknown.

## Later: a new look
Graphics has its outline (`graphics.md`); the others are not looked into yet.

- **Teams and names**: the game's text tables replaced when the program is loaded, from a text
  file the player or a mod supplies.
- **Graphics**: better art for the field and the players, given to the renderer tile by tile:
  `graphics.md`.
- **Menus**: a front end of our own before the game's (mode, teams, rules), drawn by `src/menu.c`,
  that starts the game where the player chose.

## Layout
- `README.md` - this outline
- `infield-coverage.md` - fix 1: how the game sends its fielders now, and how it should
- `graphics.md` - a better-looking field and players: the ways to get there, and what to build
- `coverage.c`, `coverage_logic.c` - fix 1: the game's side (hooks, `--cover-log`), and the rules
- `throws.c`, `throws_logic.c` - fix 3: throw interception filter (`--throw-fix`, `--throw-log`), and the rules
- `<name>.c` - each mod, as it is built
