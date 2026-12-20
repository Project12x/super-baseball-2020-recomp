/* switcher.c — lets the defending human player manually cycle control to the next-nearest
 * fielder using ACT_SWITCH (Tab / L1 / R1) or Neo Geo C button (unused on defense). */
#include "switcher.h"
#include "switcher_logic.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define FIELDERS      0x10437Cu
#define BALL          0x104374u
#define BALL_KIND     0x1000BEu
#define LAND_X        0x100066u
#define LAND_Y        0x10006Au
#define LOOSE         0x10009Au   /* bit 7: batted ball down */
#define BASES_HELD    0x1000A1u
#define VIEW_FLAGS    0x1000A2u   /* bit 6: overhead fielding view */
#define CAM_X         0x104252u
#define CAM_Y         0x104256u
#define HOLDER        0x1043E8u
#define DEF_EDGE      0x1043F3u   /* bit 6 = C button edge (unused on defense) */
#define GAME_TASK     0x1043C8u
#define VISITORS      0x1043C0u
#define HOME          0x1043C4u

#define HOOK_DEAL     0x002F16u   /* start of batted ball play (A4 = defending team) */
#define HOOK_END      0x003034u   /* end of play (fielders return to places) */

static int s_log, s_force, s_fix;
static long s_frame, s_last_switch = -100;
static int s_selected = -1;
static uint16_t s_visited_mask;
static uint32_t s_def_team;
static int s_pending[2];
static uint8_t s_saved_valid[SWITCH_NUM_FIELDERS];
static int16_t s_saved_base[SWITCH_NUM_FIELDERS];

static const char *const k_pos[9] = { "P", "C", "1B", "2B", "3B", "SS", "LF", "CF", "RF" };

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FF00u; }

static void reset_play(void) {
    s_selected = -1;
    s_visited_mask = 0;
    memset(s_saved_valid, 0, sizeof(s_saved_valid));
    memset(s_saved_base, 0, sizeof(s_saved_base));
    s_pending[0] = s_pending[1] = 0;
}

static void hook(uint32_t addr, void *user) {
    (void)user;
    if (addr == HOOK_DEAL) {
        reset_play();
        s_def_team = CPU.a[4];
    } else if (addr == HOOK_END) {
        reset_play();
    }
}

static uint32_t current_def_team(void) {
    if (valid_ptr(s_def_team)) return s_def_team;
    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return 0;
    return (ng_r8(task + 0x43) & 1u) ? ng_r32(VISITORS) : ng_r32(HOME);
}

static int def_player_index(uint32_t def_team) {
    if (!valid_ptr(def_team)) return -1;
    if (ng_r8(def_team + 0x35) & 0x80u) return -1;
    return (def_team == ng_r32(HOME)) ? 1 : 0;
}

static int64_t dist2(int16_t x0, int16_t y0, int16_t x1, int16_t y1) {
    int64_t dx = (int64_t)x0 - (int64_t)x1;
    int64_t dy = (int64_t)y0 - (int64_t)y1;
    return dx * dx + dy * dy;
}

static void perform_switch(void) {
    uint32_t ball = ng_r32(BALL);
    if (!valid_ptr(ball)) return;

    int ball_down = (ng_r8(LOOSE) & 0x80u) != 0;
    int16_t tx = ball_down ? (int16_t)ng_r16(ball + 0x10) : (int16_t)ng_r16(LAND_X);
    int16_t ty = ball_down ? (int16_t)ng_r16(ball + 0x14) : (int16_t)ng_r16(LAND_Y);
    int16_t cam_x = (int16_t)ng_r16(CAM_X);
    int16_t cam_y = (int16_t)ng_r16(CAM_Y);

    switch_play_t play;
    memset(&play, 0, sizeof(play));
    play.target_x = tx;
    play.target_y = ty;
    play.visited_mask = s_visited_mask;

    uint32_t fptrs[9];
    for (int i = 0; i < 9; i++) {
        uint32_t fp = ng_r32(FIELDERS + 4u * (uint32_t)i);
        if (!valid_ptr(fp)) return;
        fptrs[i] = fp;
        play.f[i].x = (int16_t)ng_r16(fp + 0x10);
        play.f[i].y = (int16_t)ng_r16(fp + 0x14);
        play.f[i].routine = ng_r32(fp);
        play.f[i].base_idx = (int16_t)ng_r16(fp + 0x6C);
        play.f[i].on_base = (ng_r8(fp + 0x35) & 1u) != 0;
        play.f[i].base_bit = (uint8_t)(ng_r16(fp + 0x6A) & 7u);
    }

    int cur = -1;
    if (s_selected >= 0 && s_selected < 9 && switcher_is_player_chaser(play.f[s_selected].routine)) {
        cur = s_selected;
    } else {
        int64_t best = -1;
        for (int i = 0; i < 9; i++) {
            if (!switcher_is_player_chaser(play.f[i].routine)) continue;
            int64_t d = dist2(play.f[i].x, play.f[i].y, tx, ty);
            if (best < 0 || d < best) { best = d; cur = i; }
        }
    }
    play.current = cur;

    uint16_t next_mask = s_visited_mask;
    int next = switcher_pick_next(&play, &next_mask);
    if (next < 0 || next == cur) return;

    s_visited_mask = next_mask;

    /* Save target fielder's original base assignment before taking control. */
    if (!s_saved_valid[next]) {
        s_saved_valid[next] = 1;
        s_saved_base[next] = play.f[next].base_idx;
    }

    /* Hand all other non-busy player chasers back to their base / position assignment. */
    for (int i = 0; i < 9; i++) {
        if (i == next) continue;
        if (!switcher_is_player_chaser(play.f[i].routine)) continue;
        if (switcher_is_busy_anim(play.f[i].routine)) continue;
        if (s_saved_valid[i] && s_saved_base[i] >= 0) {
            ng_w16(fptrs[i] + 0x6C, (uint16_t)s_saved_base[i]);
        }
        ng_w32(fptrs[i], SWITCH_RTN_RETURN);
    }

    /* Activate newly selected fielder. */
    uint32_t fn = fptrs[next];
    if (ng_r8(fn + 0x35) & 1u) {
        ng_w8(fn + 0x35, (uint8_t)(ng_r8(fn + 0x35) & ~1u));
        uint8_t bit = (uint8_t)(ng_r16(fn + 0x6A) & 7u);
        ng_w8(BASES_HELD, (uint8_t)(ng_r8(BASES_HELD) & ~(1u << bit)));
    }
    ng_w16(fn + 0x32, 0);
    ng_w32(fn + 0x24, 0);
    ng_w32(fn + 0x28, 0);
    uint32_t target_st = switcher_target_routine(play.f[next].x, play.f[next].y, cam_x, cam_y, ball_down);
    ng_w32(fn, target_st);
    s_selected = next;
    s_last_switch = s_frame;

    if (s_log) {
        fprintf(stderr, "[switch] f%ld %s -> %s (st=%X mask=%03X)\n",
                s_frame, cur >= 0 ? k_pos[cur] : "?", k_pos[next],
                (unsigned)target_st, (unsigned)s_visited_mask);
    }
}

void switcher_trigger(int player) {
    if (player >= 0 && player < 2) s_pending[player] = 1;
}

int switcher_selected(void) { return s_selected; }

void switcher_frame(long frame) {
    s_frame = frame;
    if (!s_fix) {
        s_pending[0] = s_pending[1] = 0;
        return;
    }

    /* Validate live fielding conditions before accepting a switch. */
    uint32_t def_team = current_def_team();
    int active = (ng_r8(VIEW_FLAGS) & 0x40u) != 0 &&
                 ng_r16(BALL_KIND) == 1u &&
                 ng_r32(HOLDER) == 0 &&
                 valid_ptr(def_team) &&
                 !(ng_r8(def_team + 0x35) & 0x80u);

    int trig = 0;
    if (active) {
        int p = def_player_index(def_team);
        if (p >= 0 && s_pending[p]) trig = 1;
        /* Also honor Neo Geo C button rising edge on defense (unused by the 68000). */
        if (ng_r8(DEF_EDGE) & 0x40u) trig = 1;
        /* In 1P vs CPU headless scripts, accept P1 switch trigger too. */
        if (s_pending[0] && (ng_r8(VIEW_FLAGS) & 0x80u) == 0) trig = 1;
    }
    s_pending[0] = s_pending[1] = 0;

    if (!active) {
        if (ng_r16(BALL_KIND) != 1u || ng_r32(HOLDER) != 0) s_selected = -1;
        return;
    }
    if (s_selected >= 0 && s_selected < 9) {
        uint32_t fp = ng_r32(FIELDERS + 4u * (uint32_t)s_selected);
        if (!valid_ptr(fp) || !switcher_is_player_chaser(ng_r32(fp))) {
            s_selected = -1;
        }
    }
    if (trig && frame - s_last_switch >= 6) {
        perform_switch();
    }
}

int switcher_args(int *argc, char **argv) {
    int n = 1;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--switch-log")) { s_log = 1; continue; }
        if (!strcmp(argv[i], "--switch-fix")) { s_force = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return s_log || s_force;
}

void switcher_set(int fix) {
    if (s_fix != !!fix) fprintf(stderr, "[switch] fielder switching: %s\n", fix ? "on" : "original");
    s_fix = !!fix;
    if (!s_fix) reset_play();
}

int switcher_on(void) { return s_fix; }

void switcher_init(int fix, int switchable) {
    s_fix = fix || s_force;
    reset_play();
    if (!s_log && !s_fix && !switchable) return;
    static const uint32_t addrs[] = { HOOK_DEAL, HOOK_END };
    if (s_fix) fprintf(stderr, "[switch] fielder switching: on\n");
    for (size_t i = 0; i < sizeof(addrs) / sizeof(addrs[0]); i++) {
        if (!ng_add_code_hook(addrs[i], hook, NULL)) {
            fprintf(stderr, "[switch] cannot hook $%X\n", (unsigned)addrs[i]);
        }
    }
}
