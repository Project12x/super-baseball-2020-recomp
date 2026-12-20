/*
 * main.c — 2020 Super Baseball.
 *
 * Everything neogeorecomp's runtime takes on the command line works here
 * (--help lists it), plus --user-dir DIR for the player's files. With a
 * window, and no --disc or --game-path, the disc is the one in settings.ini,
 * or the one the player picks (then remembered); the memory card is
 * <user>/saves/memcard.bin; the log goes to <user>/logs/sb2020.log.
 * --headless runs touch none of the player's files.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "achievements.h"
#include "camera.h"
#include "coverage.h"
#include "disc.h"
#include "game.h"
#include "groundrule.h"
#include "lineup.h"
#include "log_file.h"
#include "matchup.h"
#include "menu.h"
#include "explore.h"
#include "render_check.h"
#include "scoreboard.h"
#include "season.h"
#include "settings.h"
#include "switcher.h"
#include "throws.h"
#include "widescreen.h"
#include "window.h"

#ifdef SB2020_RECOMPILED
extern const ng_func_entry_t ng_recomp_table[];
extern const size_t ng_recomp_count;
extern const uint32_t ng_recomp_program_crc32, ng_recomp_program_size;
#endif

static int has(int argc, char **argv, const char *opt) {
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], opt)) return 1;
    return 0;
}

static int disc_ok(const char *path) {
    ng_cd_disc_t d;
    memset(&d, 0, sizeof(d));
    if (disc_open(path, &d)) return 0;
    if (d.close) d.close(d.user);
    return 1;
}

/* SDL's file dialog answers from its own thread or the event loop: wait for it. */
static char s_picked[2048];
static SDL_AtomicInt s_pick_done;

static void SDLCALL picked(void *user, const char *const *files, int filter) {
    (void)user; (void)filter;
    if (!files) fprintf(stderr, "[main] the file dialog failed: %s\n", SDL_GetError());
    else if (files[0]) snprintf(s_picked, sizeof(s_picked), "%s", files[0]);
    SDL_SetAtomicInt(&s_pick_done, 1);
}

static const char *pick_disc(void) {
    static const SDL_DialogFileFilter filters[] = {
        { "Disc images (CHD, CUE, ISO)", "chd;cue;iso" },
        { "All files", "*" },
    };
    if (!SDL_Init(SDL_INIT_VIDEO)) return NULL;
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "2020 Super Baseball",
        "Choose your 2020 Super Baseball (Neo Geo CD) disc image: a CHD, or a CUE with its track files.", NULL);
    s_picked[0] = 0;
    SDL_SetAtomicInt(&s_pick_done, 0);
    SDL_ShowOpenFileDialog(picked, NULL, NULL, filters, 2, NULL, false);
    while (!SDL_GetAtomicInt(&s_pick_done)) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {}
        SDL_Delay(10);
    }
    return s_picked[0] ? s_picked : NULL;
}

static int run(int argc, char **argv) {
    ng_cd_game_t game = k_sb2020;
    game.open_disc = disc_open;
#ifdef SB2020_RECOMPILED
    game.program_crc32 = ng_recomp_program_crc32;
    game.program_size = ng_recomp_program_size;
    return ng_main_cd(argc, argv, &game, ng_recomp_table, ng_recomp_count);
#else
    return ng_main_cd(argc, argv, &game, NULL, 0);
#endif
}

/* Everything that looks at each finished frame */
static void frame_observer(long frame, const uint32_t *fb, void *user) {
    (void)user;
    render_check_frame(frame, fb);
    explore_observe(frame);
    achievements_frame(frame);
    coverage_frame(frame);
    throws_frame(frame);
    switcher_frame(frame);
    camera_frame(frame);
    groundrule_frame(frame);
    lineup_frame(frame);
}

/* An unlock's pop-up, unless the player turned them off */
static void achievement_toast(const char *msg) {
    if (settings_get_int("achievement_popups", 1, 0, 1)) menu_toast(msg);
}

int main(int argc, char **argv) {
    /* --user-dir is ours; the rest goes to the runtime */
    const char *user_dir = NULL;
    char **args = (char **)calloc((size_t)argc + 12, sizeof(char *));
    int n = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--user-dir") && i + 1 < argc) { user_dir = argv[++i]; continue; }
        args[n++] = argv[i];
    }
    if (has(n, args, "--help") || has(n, args, "-h")) {
        printf("2020 Super Baseball (recompiled)\n"
               "  --user-dir DIR        settings.ini, saves/, screenshots/ and logs/ in DIR\n"
               "  --render-check        compare the frame renderer with the scanline one, every frame\n"
               "  --render-check-dump DIR  ... and write the first mismatches there\n"
               "  --render-bench SCALE  time the frame renderer at SCALE (1-8)\n"
               "  --scale-shot FRAME:SCALE:FILE  save FRAME at SCALE (1-8) with true shrink + deflicker\n"
               "  --motion-shot FRAME:FILE  in-between frames before FRAME at 4x, as FILE-0..3.png\n"
               "  --deflicker-shot FRAME:PREFIX  before/after 2x PNGs at FRAME and FRAME+1\n"
               "  --deflicker-raw FROM-TO:MODE:FILE  raw 2x BGRA frames (before|after|split)\n"
               "  --sprint-shot FRAME:PREFIX  2x PNGs at FRAME (adds radar when --radar is set)\n"
               "  --sprint-raw FROM-TO:MODE:FILE  raw 2x BGRA frames (before|after|split)\n"
               "  --radar               (headless) draw fielding radar & edge markers in sprint captures\n"
               "  --achievements-json   print the achievements list RecompLauncher hosts, and quit\n"
               "  --ach-log             (headless) each game event the achievements see\n"
               "  --ach-human SIDE      (headless) count side 0 (visitors) or 1 (home) as the player's\n"
               "  --ach-store FILE      (headless) keep the unlocks in FILE\n"
               "  --cover-fix           (headless) infield coverage by our rules (mods/infield-coverage.md)\n"
               "  --cover-log           (headless) each batted ball: the fielders' jobs and what they do\n"
               "  --throw-fix           (headless) block unintended throw interceptions\n"
               "  --throw-log           (headless) log throw launches and catch checks\n"
               "  --switch-fix          (headless) manual fielder switching (defense C / ACT_SWITCH)\n"
               "  --switch-log          (headless) log manual fielder switches\n"
               "  --camera-fix          (headless) fielding camera look-ahead toward landing spot\n"
               "  --camera-log          (headless) log fielding camera look-ahead steps\n"
               "  --groundrule-fix      (headless) award ground-rule double for ball stuck in stands\n"
               "  --groundrule-log      (headless) log ground-rule double triggers\n"
               "  --score3-fix          (headless) 3-digit scoreboard and remove 99-run clamp\n"
               "  --score3-log          (headless) log scoring and HUD draws above 99\n"
               "  --crossleague-fix     (headless) allow cross-league 1P vs 2P exhibition matchups\n"
               "  --crossleague-log     (headless) log cross-league team selection\n"
               "  --lineup-bat FRAME:SIDE:A:B  (headless) swap batting slots A and B\n"
               "  --lineup-pos FRAME:SIDE:A:B  (headless) swap field positions A and B (P locked)\n"
               "  --lineup-log          (headless) log lineup dumps and swaps\n"
               "  --widescreen          (headless) enable true 16:9 widescreen (426x224)\n"
               "  --wide-hud            (headless) anchor gameplay HUD panels to 16:9 corners\n"
               "  --widescreen-log      (headless) log widescreen hook activity\n\n");
        fflush(stdout);
        return run(n, args);
    }
    if (has(n, args, "--achievements-json")) { achievements_print_list(); free(args); return 0; }
    int checking = render_check_args(&n, args);
    explore_args(&n, args);
    achievements_args(&n, args);
    coverage_args(&n, args);
    throws_args(&n, args);
    switcher_args(&n, args);
    camera_args(&n, args);
    groundrule_args(&n, args);
    scoreboard_args(&n, args);
    matchup_args(&n, args);
    lineup_args(&n, args);
    widescreen_args(&n, args);
    ng_set_frame_observer(frame_observer, NULL);
    if (has(n, args, "--headless")) {
        achievements_init(NULL, NULL);
        season_init();
        coverage_init(0, 0);
        throws_init(0, 0);
        switcher_init(0, 0);
        camera_init();
        groundrule_init();
        scoreboard_init();
        matchup_init();
        widescreen_init();
        int rc = run(n, args);
        achievements_end();
        explore_end();
        if (checking && render_check_report()) rc = rc ? rc : 3;
        return rc;
    }

    paths_init(user_dir);
    const char *log = log_file_start(paths_logs());
    settings_load();
    fprintf(stderr, "[main] settings %s, player files %s\n", paths_settings(), paths_user());

    int from_settings = 0;
    if (!has(n, args, "--disc") && !has(n, args, "--game-path")) {
        static char disc[2048];
        const char *saved = settings_get("disc", NULL);
        if (saved && disc_ok(saved)) {
            snprintf(disc, sizeof(disc), "%s", saved);
        } else {
            if (saved) fprintf(stderr, "[main] the disc in settings.ini (%s) cannot be read\n", saved);
            const char *p = NULL;
            while ((p = pick_disc()) && !disc_ok(p))
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "2020 Super Baseball",
                                         "That file can't be read as a disc image. Choose another.", NULL);
            if (!p) { fprintf(stderr, "[main] no disc chosen\n"); log_file_stop(); return 2; }
            snprintf(disc, sizeof(disc), "%s", p);
            settings_set("disc", disc);
            settings_save();
        }
        args[n++] = (char *)"--disc";
        args[n++] = disc;
        from_settings = 1;
    }
    if (!has(n, args, "--country")) {          /* the language setting (the menu changes it live) */
        static char country[4];
        int lang = settings_get("language", NULL) && !strcmp(settings_get("language", NULL), "japanese");
        snprintf(country, sizeof(country), "%d", lang ? 0 : 2);
        fprintf(stderr, "[main] %s text: console region %s (country %s)\n", lang ? "Japanese" : "English",
                lang ? "Japan" : "Europe", country);
        args[n++] = (char *)"--country";
        args[n++] = country;
    }
    if (!has(n, args, "--memcard")) {
        static char card[1200];
        snprintf(card, sizeof(card), "%s/memcard.bin", paths_saves());
        args[n++] = (char *)"--memcard";
        args[n++] = card;
    }

    static char store[1200];
    snprintf(store, sizeof(store), "%s/achievements.txt", paths_user());
    achievements_init(store, achievement_toast);
    season_init();
    coverage_init(settings_get_int("fix_infield_coverage", 0, 0, 1), 1);
    throws_init(settings_get_int("fix_throws", 0, 0, 1), 1);
    switcher_init(settings_get_int("fix_fielder_switch", 0, 0, 1), 1);
    camera_init();
    camera_set(settings_get_int("fix_camera_lookahead", 0, 0, 1));
    groundrule_init();
    groundrule_set(settings_get_int("fix_ground_rule_double", 0, 0, 1));
    scoreboard_init();
    scoreboard_set(settings_get_int("fix_scoreboard_3digit", 0, 0, 1));
    matchup_init();
    matchup_set(settings_get_int("fix_cross_league", 0, 0, 1));
    widescreen_init();
    ng_set_window(window_get());
    int rc = run(n, args);
    achievements_end();
    if (rc) {
        if (from_settings) {           /* the wrong game, perhaps: ask again next time */
            settings_set("disc", "");
            settings_save();
        }
        char msg[1600];
        snprintf(msg, sizeof(msg), "2020 Super Baseball could not start.%s%s", log ? "\n\nThe log has the details:\n" : "",
                 log ? log : "");
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "2020 Super Baseball", msg, NULL);
    }
    log_file_stop();
    free(args);
    return rc;
}
