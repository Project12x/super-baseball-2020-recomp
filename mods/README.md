# Mods

Changes to how 2020 Super Baseball plays, built on the recompilation: fixes for the original's
limits, and later a new look (name, teams, graphics, menus). This folder is the plan and, as each
part is built, its code.

Status (2026-12-20): **fixes #1, #2, #3, #8, #9, #10, #11, and #12 (a + b + 16:9 widescreen) are built**
alongside the **Gameplay** submenu, master **Rules preset** (`Original` / `Improved` / `Custom`), and
**Lineup & Positions** page (`52 / 64` hooks used; original Neo Geo rules remain the default).
Fixes #4, #5, #6, and #7 remain outline.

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

- **RecompLauncher**: a *Gameplay* group in `recomplauncher.json`'s `settings`, with a master
  *Rules Preset* (`Original` / `Improved`), one choice per fix (`fix_infield_coverage`,
  `fix_throws`, `fix_fielder_switch`, `fix_camera_lookahead`, `fix_ground_rule_double`,
  `fix_scoreboard_3digit`, `fix_cross_league`), and `fielding_radar` (independent).
- **The game's menu** (`src/menu.c`): the *Gameplay* submenu mirrors those settings with a
  *Rules preset* (`Original` / `Improved` / `Custom`), and the *Lineup & Positions* page lets
  either team swap batting order and defensive positions during a game (pitcher slot locked).
  Display options also include `16:9 Widescreen`, `Widescreen HUD` (`Centered` / `Anchored`),
  `Transparency` (`Smooth (50%)` / `Original`), and internal resolution up to `8x`.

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

| # | Limit | What we know | The fix | Status / Size |
|---|---|---|---|---|
| 1 | Fielders are sent by the ball's direction alone; basemen wait on their bags as a ball rolls by; the pitcher chases balls into the outfield | Read: ten fixed plays picked by direction (`infield-coverage.md`) | Assign fielders by where the ball lands, who is on base and who gets there first | **Built** (`mods/coverage.c`, `fix_infield_coverage`) — Large |
| 2 | The player can't choose which fielder to run | Nearest fielder picked at contact (`$3096`) | Switch button (`Tab` / `L1` / `R1` / `C` on defense) cycles to the next-nearest fielder; previous fielder returns to assignment | **Built** (`mods/switcher.c`, `fix_fielder_switch`) — Medium |
| 3 | A thrown ball is caught by any fielder in its path (the pitcher, most of all) | Throw target base at `+$62`, catch gate `$BE78`, ball kind `$1000BE` | Only the target base fielder (or an active human cutoff) catches throws in flight; loose/overthrown balls remain recoverable by anyone | **Built** (`mods/throws.c`, `fix_throws`) — Medium |
| 4 | No infield fly rule | To map | Runners on first and second (or loaded), under two out, a fair fly an infielder can take: the batter is out, the runners need not go | Open — Medium |
| 5 | A runner who has touched the next base can't go back | To map: the runners' states (`$1000B2` has who is on and who is going) | Let him turn back, tagging the bases in reverse | Open — Large |
| 6 | No lead-offs; a steal starts only as the pitcher delivers | In play: a steal goes "as the pitcher gets set". Lead-offs: to check | Lead-offs with a button, and pickoffs that can catch them | Open — Large |
| 7 | The computer's batters always swing for a straight, hard hit | To map | Aim by the batter's power and the runners: bunts, pulled and opposite-field hits | Open — Medium |
| 8 | A ball deep in the stands can stick there, for an inside-the-park home run | Fair ball trapped in the stands stays live | Dead ball, ground-rule double (batter to 2B, runners advance two bases) | **Built** (`mods/groundrule.c`, `fix_ground_rule_double`) — Small |
| 9 | Runs above 99 wrap to 0 | Internal scores (game task `+$44`/`+$45`) hold 0..255; only HUD/end-check clamped at 99 | Allows scores up to 255 and displays all 3 digits on the HUD and score box | **Built** (`mods/scoreboard.c`, `fix_scoreboard_3digit`) — Small |
| 10 | Teams of different leagues only meet in the World Series | Team select restricted to same league outside World Series | In 1P vs 2P exhibition games, UP/DOWN toggles League 1 / League 2 for any of the 12 teams (1P League unchanged) | **Built** (`mods/matchup.c`, `fix_cross_league`) — Small |
| 11 | Fielding positions and the batting order can't be changed, only players replaced | Live lineup tables in RAM (`$2EC4`) | *Lineup & Positions* pause menu page: swap batting order and defensive positions for either team (pitcher position locked) | **Built** (`mods/lineup.c`, 0 hooks) — Medium |
| 12 | With the ball in play it is hard to see your fielders, most of all in the outfield: the view is a small piece of the field around the ball | RAM holds all 9 fielders, ball, landing spot (`$100066`/`$10006A`), and camera (`$104252`/`$104256`) | (a) Floating transparent back-wall Field Map anchored to the native base diamond (`0x04B34A`) with outfielders, active chasers, ball, landing `X`, dashed camera box and edge arrows; (b) smooth landing-spot camera look-ahead; (c) true 16:9 widescreen (`426×224`) with toggleable HUD anchoring | **Built** (`src/radar.c` + `fielding_radar`; `mods/camera.c` + `fix_camera_lookahead`; `mods/widescreen.c` + `aspect=wide` / `wide_hud`) |

Order for remaining fixes: 4 (infield fly), 7 (CPU batter variety), and the runners (5, 6) last as the largest unknowns.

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
- `coverage.c`, `coverage_logic.c` - fix 1: infield coverage (`--cover-fix`, `--cover-log`)
- `throws.c`, `throws_logic.c` - fix 3: throw interception filter (`--throw-fix`, `--throw-log`)
- `switcher.c`, `switcher_logic.c` - fix 2: manual fielder switching (`--switch-fix`, `--switch-log`)
- `camera.c`, `camera_logic.c` - fix 12b: fielding camera look-ahead (`--camera-fix`, `--camera-log`)
- `groundrule.c`, `groundrule_logic.c` - fix 8: stands ball ground-rule double (`--groundrule-fix`, `--groundrule-log`)
- `scoreboard.c`, `scoreboard_logic.c` - fix 9: 3-digit scoreboard up to 255 (`--score3-fix`, `--score3-log`)
- `matchup.c`, `matchup_logic.c` - fix 10: cross-league exhibition (`--crossleague-fix`, `--crossleague-log`)
- `lineup.c`, `lineup_logic.c` - fix 11: live batting order & position swapping (0 hooks, `--lineup-log`)
- `widescreen.c`, `widescreen_logic.c` - fix 12c: true 16:9 widescreen (`426x224`) & HUD anchoring (`--widescreen`, `--wide-hud`, `--widescreen-log`)
