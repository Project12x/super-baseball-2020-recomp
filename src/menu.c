/* menu.c — the menu, messages and the mouse's menu button (see menu.h). */
#include "menu.h"
#include "camera.h"
#include "coverage.h"
#include "groundrule.h"
#include "achievements.h"
#include "input.h"
#include "launcher.h"
#include "lineup.h"
#include "matchup.h"
#include "scoreboard.h"
#include "settings.h"
#include "switcher.h"
#include "throws.h"
#include "widescreen_logic.h"
#include "window.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { P_MAIN, P_GAMEPLAY, P_DISPLAY, P_SOUND, P_CONTROLS1, P_CONTROLS2, P_ACHIEVEMENTS, P_HOWTO, P_LINEUP };
enum { K_ACTION, K_PAGE, K_CHOICE, K_SLIDER, K_BIND, K_ACH, K_INFO };
#define MAX_ITEMS 40
#define MAX_ROWS 13                             /* shown at once; longer pages scroll */
#define HELP_LINES 4                            /* the selected row's help, wrapped */
#define COLS 52                                 /* the panel's width in characters */

typedef struct {
    int kind, id;
    const char *label, *help;
    char value[160];
    char help_text[300];                        /* when help is built (achievements, How to Play) */
    int on;                                     /* K_ACH: earned */
} item_t;

static int s_open, s_page, s_sel, s_top, s_capture, s_axis_x, s_axis_y, s_built_pad;
static int s_lineup_side, s_lineup_mode, s_lineup_pick = -1;
static char s_lu_labels[LINEUP_SLOTS][40];
static item_t s_items[MAX_ITEMS];
static int s_nitems;
static struct { char text[160]; uint64_t until; } s_toast[3];
static SDL_FRect s_button, s_rows[MAX_ITEMS], s_panel;
static float s_left_arrow[MAX_ITEMS], s_arrow_w;   /* where each row's "<" is */

/* ---- items ---- */

enum {
    I_RESUME = 1, I_DISPLAY, I_SOUND, I_CTRL1, I_CTRL2, I_QUIT, I_BACK,
    I_WINDOW, I_SHAPE, I_FILTER, I_INTEGER, I_PACING, I_VSYNC, I_MUSIC, I_EFFECTS, I_DEFAULTS,
    I_RESOLUTION, I_SHRINK, I_TRANSPARENCY, I_MOTION, I_WIDE_HUD, I_LANGUAGE, I_ACHIEVEMENTS, I_POPUPS, I_HOWTO,
    I_GAMEPLAY, I_FIELDING, I_THROWS, I_SWITCH, I_RADAR,
    I_CAMERA, I_GROUNDRULE, I_SCORE3, I_MATCHUP, I_RULES_PRESET,
    I_LINEUP, I_LU_TEAM, I_LU_MODE,
    I_BIND0 = 100, I_ACH0 = 200, I_INFO0 = 300, I_LU_ROW0 = 400
};

static int gameplay_preset_state(void) {
    int sum = coverage_on() + throws_on() + switcher_on() + camera_on() +
              groundrule_on() + scoreboard_on() + matchup_on();
    if (sum == 0) return 0;
    if (sum == 7) return 1;
    return 2;
}

static item_t *add(int kind, int id, const char *label, const char *help) {
    item_t *it = &s_items[s_nitems++];
    it->kind = kind; it->id = id; it->label = label; it->help = help; it->value[0] = 0; it->on = 0;
    return it;
}

static void build_achievements(void) {
    snprintf(add(K_CHOICE, I_POPUPS, "Pop-ups", launcher_quiet() ?
                 "A message when you earn one. RecompLauncher started the game, so it shows its own instead." :
                 "A message at the bottom of the screen when you earn one.")->value,
             160, "%s", settings_get_int("achievement_popups", 1, 0, 1) ? "On" : "Off");
    for (int id = 1; id < ACH_END; id++) {
        const ach_def_t *d = &ach_defs[id];
        long long when = 0;
        item_t *it = add(K_ACH, I_ACH0 + id, d->title, NULL);
        it->on = achievements_unlocked(id, &when);
        snprintf(it->value, sizeof(it->value), it->on ? "Earned %2d" : "%2d", d->points);
        char date[40] = "";
        if (it->on && when > 0) {
            time_t t = (time_t)when;
            struct tm *tm = localtime(&t);
            if (tm) strftime(date, sizeof(date), " Earned %Y-%m-%d.", tm);
        }
        snprintf(it->help_text, sizeof(it->help_text), "%s%s%s", d->description, d->bonus ? " (Bonus)" : "", date);
        it->help = it->help_text;
    }
    add(K_ACTION, I_BACK, "Back", "");
}

/* How to Play: the game's controls, from its own controls screen (shown in the attract demo:
 * offense A swing / back to base, B steal / advance, C bunt, D time; defense A pitch, throw /
 * jump, B touch base / pickoff, D time) and tried in the game, naming player 1's own keys or pad
 * buttons (whichever was used last). {A} {B} {C} {D} {START}: the first key or button bound to
 * that control; {STICK}: the arrow keys or the stick; {MENU}: what opens this menu. */
static const struct { const char *label, *value, *help; } k_howto[] = {
    { "The game", "",
      "1P League: a season against the computer; top your league, then win the World Series. It saves "
      "at every change of sides and after each game, so you can stop between games. 1P vs 2P: two "
      "players." },
    { "Batting", "{A} swing, {C} bunt",
      "The {STICK} move your batter in the box. Press {A} to swing as the ball arrives. Hold {C} to "
      "square around and bunt. Each strike costs you $10; good hits earn money." },
    { "Running", "{B} go, {A} back",
      "{B} with the way to the next base (as the diamond in the corner shows it: up for second) "
      "sends a runner: steal as the pitcher gets set, or take a base on a hit. {A} sends him back." },
    { "Pitching", "{A} pitch, {B} pickoff",
      "Press {A} to pitch; while the ball flies, hold the {STICK} to bend it. Wait too long and "
      "your pitcher throws anyway. {B} with a direction throws to that base to pick off a runner." },
    { "Fielding", "{STICK}, {A} jump",
      "You play the fielder nearest the ball; the game picks him. Run him to it with the {STICK}; "
      "{A} jumps for a high one. With Fielder switching on, {SWITCH} (or {C}) cycles control. "
      "Catches earn $800, jumping $1000, diving $1500." },
    { "Throwing", "{A} throw, {B} touch",
      "With the ball, hold a direction and press {A} to throw to that base: up second, right first, "
      "left third, down home. {B} and a direction runs to that base to touch it." },
    { "Time out", "{D}",
      "Press {D} between pitches to send in a pinch hitter or pinch runner, or for Team Power-Up: "
      "spend your money on armour for your players, or rebuild one as a robot." },
    { "This menu", "{MENU}",
      "{MENU} opens this menu and pauses the game; {START} is the game's Start. F11: full screen. "
      "F12: a screenshot. Change any key or button under Controls." },
};

static void howto_fill(char *out, size_t n, const char *t, int pad) {
    size_t k = 0;
    while (*t && k + 1 < n) {
        char word[48] = "";
        const char *end = *t == '{' ? strchr(t, '}') : NULL;
        if (end) {
            static const struct { const char *name; int act; } acts[] = {
                { "A", ACT_A }, { "B", ACT_B }, { "C", ACT_C }, { "D", ACT_D }, { "START", ACT_START },
                { "SWITCH", ACT_SWITCH } };
            size_t len = (size_t)(end - t - 1);
            for (size_t i = 0; i < sizeof(acts) / sizeof(acts[0]); i++)
                if (strlen(acts[i].name) == len && !strncmp(t + 1, acts[i].name, len))
                    input_button_text(0, acts[i].act, pad, word, sizeof(word));
            if (len == 5 && !strncmp(t + 1, "STICK", 5)) snprintf(word, sizeof(word), "%s", pad ? "stick" : "arrow keys");
            if (len == 4 && !strncmp(t + 1, "MENU", 4))
                snprintf(word, sizeof(word), "%s", pad ? input_button_label(SDL_GAMEPAD_BUTTON_GUIDE) : "Esc");
            for (const char *w = word; *w && k + 1 < n; w++) out[k++] = *w;
            t = end + 1;
        } else {
            out[k++] = *t++;
        }
    }
    out[k] = 0;
}

static void build_howto(void) {
    int pad = input_last_was_pad();
    s_built_pad = pad;
    for (int i = 0; i < (int)(sizeof(k_howto) / sizeof(k_howto[0])); i++) {
        item_t *it = add(K_INFO, I_INFO0 + i, k_howto[i].label, NULL);
        howto_fill(it->value, sizeof(it->value), k_howto[i].value, pad);
        howto_fill(it->help_text, sizeof(it->help_text), k_howto[i].help, pad);
        it->help = it->help_text;
    }
    add(K_ACTION, I_BACK, "Back", "");
}

static void build(void) {
    video_config_t *c = window_config();
    static const char *const shape[] = { "4:3, like a TV", "Square pixels", "Stretch", "16:9 Widescreen" };
    static const char *const filter[] = { "Sharp", "Smooth", "Pixels", "CRT", "Smooth edges" };
    static const char *const resolution[] = { "Auto", "Original", "2x", "3x", "4x", "6x", "8x" };
    static const int res_scale[] = { 0, 1, 2, 3, 4, 6, 8 };
    s_nitems = 0;
    switch (s_page) {
    case P_MAIN:
        add(K_ACTION, I_RESUME, "Resume", "Back to the game.");
        add(K_PAGE, I_HOWTO, "How to Play", "Batting, running, pitching and fielding with your own buttons, "
                                             "and what money and time outs are for.");
        add(K_PAGE, I_DISPLAY, "Display", "Window or full screen, picture shape, resolution, filter, smooth "
                                          "motion, speed and sync, each explained.");
        add(K_PAGE, I_SOUND, "Sound", "Music and effects volume.");
        add(K_PAGE, I_CTRL1, "Controls: Player 1", "Change player 1's keys and pad buttons: up to four for each "
                                                    "control.");
        add(K_PAGE, I_CTRL2, "Controls: Player 2", "Change player 2's pad buttons. The second pad connected is "
                                                    "player 2's.");
        {
            static char help[160];
            int total, got = achievements_points(&total);
            snprintf(help, sizeof(help), "Earned: %d of %d, %d of %d points. Only games against the computer count.",
                     achievements_count(), ACH_END - 1, got, total);
            add(K_PAGE, I_ACHIEVEMENTS, "Achievements", help);
        }
        snprintf(add(K_CHOICE, I_LANGUAGE, "Language",
                     "The game's own text: English, as on overseas consoles, or the original Japanese. From the next screen.")->value,
                 160, "%s", c->language == LANG_JAPANESE ? "Japanese" : "English");
        add(K_PAGE, I_GAMEPLAY, "Gameplay", "Rules preset, fielding, camera, ground-rule double, 3-digit "
                                            "scoreboard and cross-league exhibition.");
        add(K_PAGE, I_LINEUP, "Lineup & Positions", "Swap batting order and defensive positions for either team "
                                                  "during a game (pitcher slot stays locked).");
        add(K_ACTION, I_QUIT, "Quit Game", "Saves the settings and the memory card, and quits.");
        break;
    case P_GAMEPLAY: {
        int preset = gameplay_preset_state();
        static const char *const preset_names[] = { "Original", "Improved", "Custom" };
        snprintf(add(K_CHOICE, I_RULES_PRESET, "Rules preset",
                     preset == 1 ? "All 7 gameplay fixes enabled (fielding, throws, switching, camera, ground-rule "
                                   "double, 3-digit scoreboard, cross-league). Radar stays independent." :
                     preset == 0 ? "Original Neo Geo gameplay rules for all 7 settings below. Select to switch all "
                                   "7 to Improved at once; Fielding radar stays independent." :
                                   "Mixed settings. Select to switch all 7 gameplay rules to Improved at once; "
                                   "Fielding radar stays independent.")->value,
                 160, "%s", preset_names[preset]);
        snprintf(add(K_CHOICE, I_FIELDING, "Infield coverage", coverage_on() ?
                     "Fielders go by where the ball lands: the pitcher stays in the infield, the nearest "
                     "infielder takes the ball and first base is always covered. From the next batted ball." :
                     "The game's own fielding: one of ten set plays, picked by the ball's direction alone.")->value,
                 160, "%s", coverage_on() ? "Improved" : "Original");
        snprintf(add(K_CHOICE, I_THROWS, "Throw interceptions", throws_on() ?
                     "Only the intended base fielder (or an active human cutoff) catches a thrown ball in "
                     "flight. Overthrown or loose balls can still be recovered by anyone." :
                     "Original: any fielder passing near a thrown ball (especially the pitcher) can snatch it.")->value,
                 160, "%s", throws_on() ? "Fixed" : "Original");
        snprintf(add(K_CHOICE, I_SWITCH, "Fielder switching", switcher_on() ?
                     "Press Switch Fielder (Tab / L1 / R1) or C on defense to cycle control to the "
                     "next-nearest fielder; the previous fielder returns to his assignment." :
                     "Original: control stays locked to the fielder the game picked at contact.")->value,
                 160, "%s", switcher_on() ? "On" : "Original");
        snprintf(add(K_CHOICE, I_RADAR, "Fielding radar", c->radar ?
                     "Replaces the floating base diamond during fielding with a Neo Geo field map of all "
                     "fielders, runners, ball and landing spot, plus edge arrows toward off-screen fielders." :
                     "Hidden. Shows the original floating base diamond during fielding.")->value,
                 160, "%s", c->radar ? "On" : "Off");
        snprintf(add(K_CHOICE, I_CAMERA, "Fielding camera", camera_on() ?
                     "Smoothly looks ahead toward the predicted landing spot while a batted ball is in flight, "
                     "bringing outfielders onto the screen sooner while keeping the ball visible." :
                     "Original: locks directly onto the ball's position.")->value,
                 160, "%s", camera_on() ? "Look-ahead" : "Original");
        snprintf(add(K_CHOICE, I_GROUNDRULE, "Stands ball rule", groundrule_on() ?
                     "Awards a clean dead-ball ground-rule double when a fair ball gets stuck in the stands "
                     "(batter to 2B, runners advance two bases)." :
                     "Original: a ball stuck in the stands stays live.")->value,
                 160, "%s", groundrule_on() ? "Ground-rule double" : "Original");
        snprintf(add(K_CHOICE, I_SCORE3, "3-digit scoreboard", scoreboard_on() ?
                     "Allows scores up to 255 without clamping at 99 or ending the game early, and displays "
                     "all 3 digits on the HUD and score box." :
                     "Original: clamps at 99 and wraps/stops early above 99.")->value,
                 160, "%s", scoreboard_on() ? "Up to 255" : "Original");
        snprintf(add(K_CHOICE, I_MATCHUP, "Cross-league", matchup_on() ?
                     "In 1P vs 2P exhibition games, press UP/DOWN on team select to toggle between League 1 "
                     "and League 2 for any of the 12 teams. 1P League stays unchanged." :
                     "Original: teams from different leagues only meet in the World Series.")->value,
                 160, "%s", matchup_on() ? "Any two teams" : "Original");
        add(K_ACTION, I_BACK, "Back", "");
        break;
    }
    case P_LINEUP: {
        lineup_view_t lv;
        int ok = lineup_read(s_lineup_side, &lv);
        char tval[64];
        snprintf(tval, sizeof(tval), "%s%s", s_lineup_side == 0 ? "Visitors" : "Home",
                 (ok && lv.is_cpu) ? " (CPU)" : "");
        snprintf(add(K_CHOICE, I_LU_TEAM, "Team",
                     "Choose which team's lineup to edit. Changes take effect immediately between pitches.")->value,
                 160, "%s", tval);
        snprintf(add(K_CHOICE, I_LU_MODE, "Edit mode",
                     s_lineup_mode == 0 ? "Swap two players in the batting order (#1 through #9)." :
                                          "Swap two defensive field positions (C through RF). Pitcher (P) is locked.")->value,
                 160, "%s", s_lineup_mode == 0 ? "Batting order" : "Field positions");
        if (ok) {
            for (int i = 0; i < LINEUP_SLOTS; i++) {
                const lineup_entry_t *e = NULL;
                if (s_lineup_mode == 0) {
                    e = &lv.entries[i];
                    snprintf(s_lu_labels[i], sizeof(s_lu_labels[i]), "#%d  %-2s %-8s%s",
                             i + 1, lineup_pos_name(e->field_pos), e->name, e->is_robot ? " [R]" : "");
                } else {
                    for (int k = 0; k < LINEUP_SLOTS; k++) {
                        if (lv.entries[k].field_pos == i) { e = &lv.entries[k]; break; }
                    }
                    snprintf(s_lu_labels[i], sizeof(s_lu_labels[i]), "%-2s  %-8s%s",
                             lineup_pos_name(i), e ? e->name : "?", (e && e->is_robot) ? " [R]" : "");
                }
                item_t *it = add(K_INFO, I_LU_ROW0 + i, s_lu_labels[i],
                                 s_lineup_mode == 0 ?
                                     (s_lineup_pick == i ? "Selected. Pick another slot to swap with it (or select again to cancel)." :
                                      s_lineup_pick >= 0 ? "Select to swap this batter with the picked slot." :
                                      "Select a batter to pick it, then select another slot to swap batting order.") :
                                     (i == 0 ? "Pitcher (P) is locked because only roster slots 0-3 hold pitcher tables." :
                                      s_lineup_pick == i ? "Selected. Pick another position (C-RF) to swap with it." :
                                      s_lineup_pick >= 0 ? "Select to swap this position with the picked position." :
                                      "Select a defensive position (C-RF) to swap with another position."));
                if (s_lineup_mode == 1 && i == 0) {
                    snprintf(it->value, sizeof(it->value), "[LOCKED]");
                } else if (s_lineup_pick == i) {
                    snprintf(it->value, sizeof(it->value), "[PICKED]");
                } else if (s_lineup_mode == 0 && i == lv.next_slot) {
                    snprintf(it->value, sizeof(it->value), "[NEXT] .%03d", e ? e->avg : 0);
                } else if (e) {
                    snprintf(it->value, sizeof(it->value), ".%03d %2dHR", e->avg, e->hr);
                }
            }
        }
        add(K_ACTION, I_BACK, "Back", "");
        break;
    }
    case P_DISPLAY: {
        /* Each choice explains itself: what it does, what it costs, which to pick */
        static const char *const shape_help[] = {
            "Recommended. The shape the game was made for: TVs then were 4:3, so the console's pixels "
            "were a little narrower than tall. Round things look round.",
            "Every pixel square: the picture is 10:7, a little wider than on a TV, so round things "
            "look slightly wide. For pixel-art purists.",
            "Fills the whole window or screen, widescreen too. Everything looks wider than it should.",
            "True 16:9 widescreen (426x224) during batting and fielding: expands both side edges with real "
            "stadium tiles and widens sprite culling. Menus pillarbox cleanly.",
        };
        static const char *const filter_help[] = {
            "Recommended. Every pixel stays crisp and the same size at any window size; only the edges "
            "between pixels are softened, so nothing shimmers as things move.",
            "Blends neighbouring pixels together: soft and a little blurry, with no hard edges.",
            "Hard pixel edges, no blending. At sizes that aren't whole multiples some pixels come out "
            "wider than others: turn on Integer scaling for even ones.",
            "Looks like a tube TV: dark gaps between the lines, and bright lines glow wider. Best full "
            "screen on a big display.",
            "Rounds off stair-stepped diagonals (Scale2x, twice). It works from the console's 320x224 "
            "picture, so Resolution and Motion don't apply.",
        };
        static char res_help[300];
        int gw = c->aspect == ASPECT_WIDE ? WIDE_W : 320;
        if (c->resolution == RES_AUTO)
            snprintf(res_help, sizeof(res_help), "Recommended. Draws the game at 2x to 8x, the step your screen "
                     "needs, so shrunk sprites (far fielders, the ball in flight) keep their detail, then fits it.");
        else if (c->resolution == RES_ORIGINAL)
            snprintf(res_help, sizeof(res_help), "The console's own 320x224 picture, drawn as the hardware did, then "
                     "scaled to fit: shrunk sprites lose lines as on the console. Motion is off.");
        else
            snprintf(res_help, sizeof(res_help), "Always drawn at %s (%dx%d). Auto picks the size for your screen; fix "
                     "one here if you like. Higher is finer on big screens, lower is less work.",
                     resolution[c->resolution], gw * res_scale[c->resolution], 224 * res_scale[c->resolution]);
        snprintf(add(K_CHOICE, I_WINDOW, "Window", c->fullscreen ?
                     "Fills the whole screen. F11 or Alt+Enter goes back to a window at any time, here or in the game." :
                     "A window you can resize or maximise; the picture scales to fit it. F11 or Alt+Enter: full screen.")->value,
                 160, "%s", c->fullscreen ? "Full screen" : "Windowed");
        snprintf(add(K_CHOICE, I_SHAPE, "Picture shape", shape_help[c->aspect])->value, 160, "%s", shape[c->aspect]);
        if (c->aspect == ASPECT_WIDE) {
            snprintf(add(K_CHOICE, I_WIDE_HUD, "Widescreen HUD",
                         c->wide_hud == WIDE_HUD_ANCHORED ?
                             "Moves the score box, batter/pitcher cards, count box and base diamond out to the "
                             "16:9 screen corners during batting and fielding." :
                             "Keeps the HUD panels in their original 4:3 positions inside the 16:9 frame.")->value,
                     160, "%s", c->wide_hud == WIDE_HUD_ANCHORED ? "Anchored" : "Centered");
        }
        snprintf(add(K_CHOICE, I_RESOLUTION, "Resolution", res_help)->value, 160, "%s", resolution[c->resolution]);
        if (c->resolution != RES_ORIGINAL) {
            snprintf(add(K_CHOICE, I_SHRINK, "Shrunk sprites", c->shrink == SHRINK_SMOOTH ?
                         "Recommended. The game shrinks sprites for distance: far fielders, the ball, zooms. Smooth "
                         "scales each one whole, so it keeps its detail." :
                         "Shrinks sprites as the hardware did, by dropping whole lines and pixels: blockier and "
                         "grainier, exactly as on the console.")->value,
                     160, "%s", c->shrink == SHRINK_SMOOTH ? "Smooth" : "Original");
            snprintf(add(K_CHOICE, I_TRANSPARENCY, "Transparency", c->transparency == TRANSPARENCY_SMOOTH ?
                         "Recommended. Draws player and ball shadows and 30 Hz flickering effects (such as the "
                         "home-run ball trail) at 50% transparency instead of solid black or blinking." :
                         "Draws shadows solid black and blinking effects every other frame, as on the console.")->value,
                     160, "%s", c->transparency == TRANSPARENCY_SMOOTH ? "Smooth (50%)" : "Original");
        }
        snprintf(add(K_CHOICE, I_FILTER, "Filter", filter_help[c->filter])->value, 160, "%s", filter[c->filter]);
        snprintf(add(K_CHOICE, I_INTEGER, "Integer scaling", c->integer ?
                     "Only whole-number sizes (2x, 3x...): every pixel exactly the same size. The picture may not "
                     "fill the screen, leaving wider borders." :
                     "The picture fills as much of the screen as it can, at any size. With the Sharp filter, "
                     "pixels still look even.")->value,
                 160, "%s", c->integer ? "On" : "Off");
        snprintf(add(K_CHOICE, I_MOTION, "Motion", window_motion_active() ?
                     "Recommended on 120 Hz and faster displays: draws in-between pictures, so movement and "
                     "scrolling glide instead of stepping. Adds one frame (17 ms) of delay." :
                     c->motion == MOTION_SMOOTH ?
                     "Not working right now: it needs a display faster than 72 Hz, Sync on Vsync, and neither "
                     "Resolution Original nor the Smooth edges filter." :
                     "Shows only the game's own 59 frames a second: on a fast display each is held for a few "
                     "refreshes. No added delay.")->value,
                 160, "%s", c->motion == MOTION_SMOOTH ? "Smooth" : "Off");
        snprintf(add(K_CHOICE, I_PACING, "Speed", c->pacing ?
                     "Runs the game at your screen's rate where that's close (60, 120, 240 Hz), so motion is "
                     "perfectly even. The game and its music are 1.4% faster." :
                     "The Neo Geo's own speed, 59.19 frames a second. On a 60 Hz screen one frame is shown twice "
                     "every 1.2 seconds: a small hitch while scrolling.")->value,
                 160, "%s", c->pacing ? "Match display" : "Original (59.19 Hz)");
        snprintf(add(K_CHOICE, I_VSYNC, "Sync", c->sync == SYNC_VRR ?
                     "For FreeSync, G-Sync and VRR displays, with it turned on: the screen refreshes when the "
                     "game has a picture. Even motion, no tearing, less delay." :
                     c->sync == SYNC_OFF ?
                     "Pictures go out as soon as they're ready: the least delay, but you may see a tear line "
                     "across the picture." :
                     "Recommended. Each picture waits for the screen's next refresh: no tearing, for a little "
                     "delay.")->value,
                 160, "%s", c->sync == SYNC_VRR ? "Variable refresh" : c->sync == SYNC_OFF ? "Off" : "Vsync");
        add(K_ACTION, I_BACK, "Back", "");
        break;
    }
    case P_SOUND:
        snprintf(add(K_SLIDER, I_MUSIC, "Music", "The CD soundtrack.")->value, 160, "%d%%", c->music);
        snprintf(add(K_SLIDER, I_EFFECTS, "Effects", "Sound effects and voices.")->value, 160, "%d%%", c->effects);
        add(K_ACTION, I_BACK, "Back", "");
        break;
    case P_ACHIEVEMENTS:
        build_achievements();
        break;
    case P_HOWTO:
        build_howto();
        break;
    default: {
        int p = s_page - P_CONTROLS1;
        for (int a = 0; a < ACT_COUNT; a++) {
            item_t *it = add(K_BIND, I_BIND0 + a, input_action_name(a), "Add a key or button for this (up to four), "
                             "or clear them. How to Play says what each one does in the game.");
            input_binding_text(p, a, it->value, sizeof(it->value));
        }
        add(K_ACTION, I_DEFAULTS, "Reset to defaults", "The original keys and buttons for this player.");
        add(K_ACTION, I_BACK, "Back", "");
        break;
    }
    }
    if (s_sel >= s_nitems) s_sel = s_nitems - 1;
    if (s_sel < 0) s_sel = 0;
}

/* ---- state ---- */

static const char k_menu_hint[] = "Esc, or Guide on a pad: the menu, with How to Play";

void menu_init(void) {
    s_open = 0;
    /* Until the menu has been opened once, say where it is */
    if (!settings_get_int("menu_seen", 0, 0, 1)) {
        menu_toast(k_menu_hint);
        s_toast[0].until += 5000000000ull;
    }
}
int menu_is_open(void) { return s_open; }

void menu_open(void) {
    s_open = 1; s_page = P_MAIN; s_sel = 0; s_top = 0; s_capture = 0;
    if (!settings_get_int("menu_seen", 0, 0, 1)) settings_set_int("menu_seen", 1);
    for (int i = 0; i < 3; i++)                     /* the hint has done its job */
        if (!strncmp(s_toast[i].text, k_menu_hint, strlen(k_menu_hint))) s_toast[i].until = 0;
    build();
}

static void close_menu(void) {
    s_open = 0; s_capture = 0;
    settings_save();
}

void menu_toast(const char *msg) {
    int i = 0;
    while (i < 3 && s_toast[i].until > SDL_GetTicksNS()) i++;
    if (i == 3) { memmove(&s_toast[0], &s_toast[1], 2 * sizeof(s_toast[0])); i = 2; }
    snprintf(s_toast[i].text, sizeof(s_toast[i].text), "%s", msg);
    s_toast[i].until = SDL_GetTicksNS() + 3000000000ull;
}

int menu_button_hit(float x, float y) {
    return s_button.w > 0 && x >= s_button.x && x < s_button.x + s_button.w && y >= s_button.y && y < s_button.y + s_button.h;
}

static void go(int page) { s_page = page; s_sel = 0; s_top = 0; build(); }

static void back(void) {
    if (s_page == P_MAIN) close_menu();
    else {
        int from = s_page;
        go(P_MAIN);
        s_sel = from == P_HOWTO ? 1 : from == P_DISPLAY ? 2 : from == P_SOUND ? 3 : from == P_CONTROLS1 ? 4 :
                from == P_CONTROLS2 ? 5 : from == P_ACHIEVEMENTS ? 6 : from == P_LINEUP ? 9 : 8;
    }
}

/* dir: +1 next, -1 previous, 0 activate */
static void change(int dir) {
    if (s_sel < 0 || s_sel >= s_nitems) return;
    item_t *it = &s_items[s_sel];
    video_config_t *c = window_config();
    int step = dir ? dir : 1;
    switch (it->id) {
    case I_RESUME: if (!dir) close_menu(); return;
    case I_QUIT: if (!dir) { close_menu(); window_quit(); } return;
    case I_BACK: if (!dir) back(); return;
    case I_DISPLAY: if (!dir) go(P_DISPLAY); return;
    case I_GAMEPLAY: if (!dir) go(P_GAMEPLAY); return;
    case I_LINEUP:
        if (!dir) {
            if (!lineup_available()) { menu_toast("Start a game first"); return; }
            lineup_view_t v0;
            if (lineup_read(0, &v0) && !v0.is_cpu) s_lineup_side = 0;
            else s_lineup_side = 1;
            s_lineup_pick = -1;
            go(P_LINEUP);
        }
        return;
    case I_LU_TEAM:
        s_lineup_side = !s_lineup_side;
        s_lineup_pick = -1;
        build();
        return;
    case I_LU_MODE:
        s_lineup_mode = !s_lineup_mode;
        s_lineup_pick = -1;
        build();
        return;
    case I_RULES_PRESET: {
        int on = gameplay_preset_state() == 1 ? 0 : 1;
        coverage_set(on);   settings_set_int("fix_infield_coverage", on);
        throws_set(on);     settings_set_int("fix_throws", on);
        switcher_set(on);   settings_set_int("fix_fielder_switch", on);
        camera_set(on);     settings_set_int("fix_camera_lookahead", on);
        groundrule_set(on); settings_set_int("fix_ground_rule_double", on);
        scoreboard_set(on); settings_set_int("fix_scoreboard_3digit", on);
        matchup_set(on);    settings_set_int("fix_cross_league", on);
        settings_save();
        build();
        return;
    }
    case I_HOWTO: if (!dir) go(P_HOWTO); return;
    case I_SOUND: if (!dir) go(P_SOUND); return;
    case I_CTRL1: if (!dir) go(P_CONTROLS1); return;
    case I_CTRL2: if (!dir) go(P_CONTROLS2); return;
    case I_ACHIEVEMENTS: if (!dir) go(P_ACHIEVEMENTS); return;
    case I_POPUPS:
        settings_set_int("achievement_popups", !settings_get_int("achievement_popups", 1, 0, 1));
        settings_save();
        build();
        return;
    case I_FIELDING:
        coverage_set(!coverage_on());
        settings_set_int("fix_infield_coverage", coverage_on());
        settings_save();
        build();
        return;
    case I_THROWS:
        throws_set(!throws_on());
        settings_set_int("fix_throws", throws_on());
        settings_save();
        build();
        return;
    case I_SWITCH:
        switcher_set(!switcher_on());
        settings_set_int("fix_fielder_switch", switcher_on());
        settings_save();
        build();
        return;
    case I_RADAR:
        c->radar = !c->radar;
        break;
    case I_CAMERA:
        camera_set(!camera_on());
        settings_set_int("fix_camera_lookahead", camera_on());
        settings_save();
        build();
        return;
    case I_GROUNDRULE:
        groundrule_set(!groundrule_on());
        settings_set_int("fix_ground_rule_double", groundrule_on());
        settings_save();
        build();
        return;
    case I_SCORE3:
        scoreboard_set(!scoreboard_on());
        settings_set_int("fix_scoreboard_3digit", scoreboard_on());
        settings_save();
        build();
        return;
    case I_MATCHUP:
        matchup_set(!matchup_on());
        settings_set_int("fix_cross_league", matchup_on());
        settings_save();
        build();
        return;
    case I_DEFAULTS:
        if (!dir) { input_defaults(s_page - P_CONTROLS1); settings_save(); menu_toast("Controls reset"); build(); }
        return;
    case I_WINDOW: c->fullscreen = !c->fullscreen; break;
    case I_SHAPE: c->aspect = (c->aspect + step + ASPECT_COUNT) % ASPECT_COUNT; break;
    case I_WIDE_HUD: c->wide_hud = (c->wide_hud + step + WIDE_HUD_MODE_COUNT) % WIDE_HUD_MODE_COUNT; break;
    case I_FILTER: c->filter = (c->filter + step + FILTER_COUNT) % FILTER_COUNT; break;
    case I_RESOLUTION: c->resolution = (c->resolution + step + RES_COUNT) % RES_COUNT; break;
    case I_SHRINK: c->shrink = (c->shrink + step + SHRINK_COUNT) % SHRINK_COUNT; break;
    case I_TRANSPARENCY: c->transparency = (c->transparency + step + TRANSPARENCY_COUNT) % TRANSPARENCY_COUNT; break;
    case I_MOTION: c->motion = (c->motion + step + MOTION_COUNT) % MOTION_COUNT; break;
    case I_LANGUAGE:
        c->language = (c->language + step + LANG_COUNT) % LANG_COUNT;
        ng_set_country(window_language_country(c->language));   /* the game reads it as it draws text */
        break;
    case I_INTEGER: c->integer = !c->integer; break;
    case I_PACING: c->pacing = (c->pacing + step + PACE_COUNT) % PACE_COUNT; break;
    case I_VSYNC: c->sync = (c->sync + step + SYNC_COUNT) % SYNC_COUNT; break;
    case I_MUSIC: case I_EFFECTS: {
        int *v = it->id == I_MUSIC ? &c->music : &c->effects;
        if (!dir) step = *v >= 100 ? -100 : 10;
        *v += step * (dir ? 10 : 1);
        if (*v < 0) *v = 0;
        if (*v > 100) *v = 100;
        break;
    }
    default:
        if (it->kind == K_BIND && !dir) s_capture = 1;
        else if (it->id >= I_LU_ROW0 && it->id < I_LU_ROW0 + LINEUP_SLOTS && !dir) {
            int idx = it->id - I_LU_ROW0;
            if (s_lineup_mode == 1 && idx == 0) {
                menu_toast("Pitcher position is locked");
            } else if (s_lineup_pick < 0) {
                s_lineup_pick = idx;
                build();
            } else if (s_lineup_pick == idx) {
                s_lineup_pick = -1;
                build();
            } else {
                int ok = s_lineup_mode == 0
                    ? lineup_swap_batting_live(s_lineup_side, s_lineup_pick, idx)
                    : lineup_swap_pos_live(s_lineup_side, s_lineup_pick, idx);
                if (ok) menu_toast(s_lineup_mode == 0 ? "Batting order updated" : "Positions swapped");
                else if (s_lineup_mode == 1 && lineup_ball_live()) menu_toast("Wait for dead ball");
                else menu_toast("Cannot swap here");
                s_lineup_pick = -1;
                build();
            }
        }
        return;
    }
    window_apply();
    build();
}

static void clear_binding(void) {
    if (s_page < P_CONTROLS1 || s_items[s_sel].kind != K_BIND) return;
    input_clear(s_page - P_CONTROLS1, s_items[s_sel].id - I_BIND0);
    settings_save();
    build();
}

static void move(int d) {
    if (s_nitems) s_sel = (s_sel + d + s_nitems) % s_nitems;
}

static int row_at(float x, float y) {
    for (int i = 0; i < s_nitems; i++)
        if (x >= s_rows[i].x && x < s_rows[i].x + s_rows[i].w && y >= s_rows[i].y && y < s_rows[i].y + s_rows[i].h) return i;
    return -1;
}

void menu_event(const SDL_Event *e) {
    if (s_capture) {
        char tok[64];
        int p = s_page - P_CONTROLS1;
        if ((e->type == SDL_EVENT_KEY_DOWN && e->key.scancode == SDL_SCANCODE_ESCAPE) ||
            e->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
            (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e->gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE)) {
            s_capture = 0;
            return;
        }
        if (input_capture(e, tok, sizeof(tok))) {
            input_bind(p, s_items[s_sel].id - I_BIND0, tok);
            settings_save();
            s_capture = 0;
            build();
        }
        return;
    }
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        switch (e->key.scancode) {
        case SDL_SCANCODE_UP: move(-1); break;
        case SDL_SCANCODE_DOWN: move(1); break;
        case SDL_SCANCODE_LEFT: change(-1); break;
        case SDL_SCANCODE_RIGHT: change(1); break;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: change(0); break;
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: if (!e->key.repeat) back(); break;
        case SDL_SCANCODE_DELETE: clear_binding(); break;
        default: break;
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        switch (e->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: move(-1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: move(1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: change(-1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: change(1); break;
        case SDL_GAMEPAD_BUTTON_SOUTH: change(0); break;
        case SDL_GAMEPAD_BUTTON_EAST: back(); break;
        case SDL_GAMEPAD_BUTTON_WEST: clear_binding(); break;
        case SDL_GAMEPAD_BUTTON_START: case SDL_GAMEPAD_BUTTON_GUIDE: close_menu(); break;
        default: break;
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int v = e->gaxis.value, d = v > 20000 ? 1 : v < -20000 ? -1 : 0;
        if (e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) { if (d && d != s_axis_y) move(d); s_axis_y = d; }
        if (e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) { if (d && d != s_axis_x) change(d); s_axis_x = d; }
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        int r = row_at(e->motion.x, e->motion.y);
        if (r >= 0) s_sel = r;
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        if (e->button.button == SDL_BUTTON_RIGHT) { back(); break; }
        if (e->button.button != SDL_BUTTON_LEFT) break;
        float x = e->button.x, y = e->button.y;
        int r = row_at(x, y);
        if (r < 0) {
            if (x < s_panel.x || x >= s_panel.x + s_panel.w || y < s_panel.y || y >= s_panel.y + s_panel.h) close_menu();
            break;
        }
        s_sel = r;
        item_t *it = &s_items[r];
        if (it->kind == K_CHOICE || it->kind == K_SLIDER) {
            /* "<" and the value's first half go back; the rest forward */
            float right = s_rows[r].x + s_rows[r].w;
            change(x >= s_left_arrow[r] - s_arrow_w && x < (s_left_arrow[r] + right) / 2 ? -1 : 1);
        } else {
            change(0);
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (s_items[s_sel].kind == K_CHOICE || s_items[s_sel].kind == K_SLIDER) change(e->wheel.y > 0 ? 1 : -1);
        else move(e->wheel.y > 0 ? -1 : 1);
        break;
    default:
        break;
    }
}

/* ---- drawing (SDL's 8x8 debug font, scaled by whole steps) ---- */

static void fill(SDL_Renderer *r, SDL_FRect f, int cr, int cg, int cb, int ca) {
    SDL_SetRenderDrawColor(r, (Uint8)cr, (Uint8)cg, (Uint8)cb, (Uint8)ca);
    SDL_RenderFillRect(r, &f);
}

static void text(SDL_Renderer *r, float x, float y, float s, const char *t, int cr, int cg, int cb) {
    SDL_SetRenderScale(r, s, s);
    SDL_SetRenderDrawColor(r, (Uint8)cr, (Uint8)cg, (Uint8)cb, 255);
    SDL_RenderDebugText(r, x / s, y / s, t);
    SDL_SetRenderScale(r, 1, 1);
}

static void clip(char *t, int max) { if ((int)strlen(t) > max) { t[max - 3] = 0; strcat(t, "..."); } }

/* `t` in lines of at most `cols` characters, broken at spaces; at most `max` lines (the last one
 * clipped). Returns the lines drawn. */
static int wrap_text(SDL_Renderer *r, float x, float y, float s, float line, const char *t, int cols, int max,
                     int cr, int cg, int cb) {
    int n = 0;
    while (*t && n < max) {
        while (*t == ' ') t++;
        size_t len = strlen(t);
        char buf[256];
        if ((int)len > cols && n < max - 1) {
            int cut = cols;
            while (cut > 0 && t[cut] != ' ') cut--;
            if (cut == 0) cut = cols;
            snprintf(buf, sizeof(buf), "%.*s", cut, t);
            t += cut;
        } else {
            snprintf(buf, sizeof(buf), "%s", t);
            clip(buf, cols);
            t += len;
        }
        text(r, x, y + n * line, s, buf, cr, cg, cb);
        n++;
    }
    return n;
}

void menu_draw(SDL_Renderer *r, int w, int h, int show_button) {
    float s = (float)(h / 300 < (w - 20) / 440 ? h / 300 : (w - 20) / 440);
    int pad_line = s_page == P_CONTROLS1 || s_page == P_CONTROLS2;
    int shown = s_nitems < MAX_ROWS ? s_nitems : MAX_ROWS;
    if (s_open) {
        /* the panel, in 1x pixels: title 2 lines, the pad, the rows, a gap, the help, a gap, the hints */
        int ph1 = (int)((2 + pad_line + shown + 0.5f + HELP_LINES + 0.5f + 1) * 14 + 4) + 8;
        s = (float)(h / ph1 < (w - 20) / 440 ? h / ph1 : (w - 20) / 440);
        /* How to Play names the keys or the pad's buttons, whichever was used last */
        if (s_page == P_HOWTO && input_last_was_pad() != s_built_pad) build();
    }
    if (s < 1) s = 1;
    float ch = 8 * s, line = 14 * s;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    s_button.w = 0;

    if (!s_open) {
        if (show_button) {
            s_button = (SDL_FRect){ ch, ch, ch * 8, line * 1.4f };
            fill(r, s_button, 20, 24, 60, 220);
            text(r, s_button.x + ch, s_button.y + (s_button.h - ch) / 2, s, "= Menu", 255, 255, 255);
        }
    } else {
        fill(r, (SDL_FRect){ 0, 0, (float)w, (float)h }, 0, 0, 0, 150);
        int cols = COLS;
        /* the rows shown: all, or a window that follows the selection */
        if (s_sel < s_top) s_top = s_sel;
        if (s_sel >= s_top + shown) s_top = s_sel - shown + 1;
        if (s_top > s_nitems - shown) s_top = s_nitems - shown;
        if (s_top < 0) s_top = 0;
        /* title 2 lines, the pad, the items, a gap, help 2 lines, a gap, the hints */
        float pw = cols * ch + 2 * ch, ph = (2 + pad_line + shown + 0.5f + HELP_LINES + 0.5f + 1) * line + ch * 0.5f;
        s_panel = (SDL_FRect){ (w - pw) / 2, (h - ph) / 2, pw, ph };
        fill(r, s_panel, 18, 22, 52, 240);
        fill(r, (SDL_FRect){ s_panel.x, s_panel.y, pw, line * 1.5f }, 40, 60, 140, 255);
        static const char *const titles[] = { "2020 Super Baseball", "Gameplay", "Display", "Sound",
                                              "Controls: Player 1", "Controls: Player 2", "Achievements", "How to Play",
                                              "Lineup & Positions" };
        char title[96];
        if (s_page == P_ACHIEVEMENTS) {
            int total, got = achievements_points(&total);
            snprintf(title, sizeof(title), "Achievements: %d of %d, %d of %d points", achievements_count(), ACH_END - 1, got, total);
        } else {
            snprintf(title, sizeof(title), "%s", titles[s_page]);
        }
        text(r, s_panel.x + ch, s_panel.y + (line * 1.5f - ch) / 2, s, title, 255, 255, 255);
        float y = s_panel.y + line * 2;
        if (pad_line) {
            const char *pad = input_pad_name(s_page - P_CONTROLS1);
            char t[96];
            snprintf(t, sizeof(t), "Pad: %s", pad ? pad : "none connected");
            clip(t, cols);
            text(r, s_panel.x + ch, y, s, t, 160, 170, 200);
            y += line;
        }
        s_arrow_w = ch;
        for (int i = 0; i < s_nitems; i++) {
            s_rows[i] = (SDL_FRect){ 0, 0, 0, 0 };
            if (i < s_top || i >= s_top + shown) continue;
            item_t *it = &s_items[i];
            s_rows[i] = (SDL_FRect){ s_panel.x + ch / 2, y - (line - ch) / 2, pw - ch, line };
            if (i == s_sel) fill(r, s_rows[i], 60, 90, 180, 255);
            int dim = it->kind == K_ACH && !it->on && i != s_sel;
            text(r, s_panel.x + ch, y, s, it->label, dim ? 150 : 255, dim ? 160 : 255, dim ? 190 : 255);
            if ((i == s_top && s_top > 0) || (i == s_top + shown - 1 && i < s_nitems - 1))   /* more above, below */
                text(r, s_panel.x + pw - ch * 1.5f, y, s, i == s_top ? "^" : "v", 170, 180, 210);
            char v[200];
            if (it->kind == K_INFO) {                     /* the buttons for it: information, not a choice */
                snprintf(v, sizeof(v), "%s", it->value);
                clip(v, cols - 16);
                text(r, s_panel.x + pw - ch - (float)strlen(v) * ch, y, s, v, 150, 220, 255);
                s_left_arrow[i] = s_panel.x + pw;
                y += line;
                continue;
            }
            if (it->kind == K_ACH) {
                snprintf(v, sizeof(v), "%s", it->value);
                float vx = s_panel.x + pw - ch * 3 - (float)strlen(v) * ch;
                text(r, vx, y, s, v, dim ? 150 : 255, dim ? 160 : 220, dim ? 190 : 120);
                s_left_arrow[i] = s_panel.x + pw;
                y += line;
                continue;
            }
            if (it->kind == K_CHOICE || it->kind == K_SLIDER) {
                snprintf(v, sizeof(v), "< %-8.150s >", it->value);
                if (strlen(it->value) > 8) snprintf(v, sizeof(v), "< %.150s >", it->value);
            } else if (it->kind == K_BIND) {
                snprintf(v, sizeof(v), "%s", s_capture && i == s_sel ? "press a key or button..." : it->value);
                clip(v, cols - 10);
            } else {
                v[0] = 0;
            }
            s_left_arrow[i] = s_panel.x + pw;
            if (v[0]) {
                float vx = s_panel.x + pw - ch - (float)strlen(v) * ch;
                text(r, vx, y, s, v, 255, 220, 120);
                s_left_arrow[i] = vx;
            }
            y += line;
        }
        /* help for the selected item, then the controls */
        y += line * 0.5f;
        if (s_nitems && s_items[s_sel].help)
            wrap_text(r, s_panel.x + ch, y, s, line, s_items[s_sel].help, cols, HELP_LINES, 170, 180, 210);
        char hint[160];
        int binds = s_nitems && s_items[s_sel].kind == K_BIND, pad = input_last_was_pad();
        if (s_capture)
            snprintf(hint, sizeof(hint), pad ? "%s: cancel" : "Esc: cancel", input_button_label(SDL_GAMEPAD_BUTTON_GUIDE));
        else if (pad && binds)
            snprintf(hint, sizeof(hint), "%s: add   %s: clear   %s: back", input_button_label(SDL_GAMEPAD_BUTTON_SOUTH),
                     input_button_label(SDL_GAMEPAD_BUTTON_WEST), input_button_label(SDL_GAMEPAD_BUTTON_EAST));
        else if (pad)
            snprintf(hint, sizeof(hint), "%s: select   %s: back", input_button_label(SDL_GAMEPAD_BUTTON_SOUTH),
                     input_button_label(SDL_GAMEPAD_BUTTON_EAST));
        else if (binds)
            snprintf(hint, sizeof(hint), "Enter: add   Delete: clear   Esc: back");
        else
            snprintf(hint, sizeof(hint), "Enter: select   Esc: back   Mouse: click");
        text(r, s_panel.x + ch, s_panel.y + ph - line, s, hint, 140, 150, 180);
    }

    /* messages, bottom left */
    float ty = h - ch * 2;
    uint64_t now = SDL_GetTicksNS();
    for (int i = 2; i >= 0; i--) {
        if (s_toast[i].until <= now) continue;
        float tw = (float)strlen(s_toast[i].text) * ch + 2 * ch;
        fill(r, (SDL_FRect){ ch, ty - ch * 0.5f, tw, ch * 2 }, 20, 24, 60, 220);
        text(r, ch * 2, ty, s, s_toast[i].text, 255, 255, 255);
        ty -= ch * 2.5f;
    }
}
