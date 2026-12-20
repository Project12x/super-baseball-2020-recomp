/* groundrule.c — detects a fair batted ball stuck in the stands and awards a
 * clean dead-ball ground-rule double (batter to 2B, runners +2 bases) instead
 * of allowing a glitchy inside-the-park home run. */
#include "groundrule.h"
#include "groundrule_logic.h"
#include "menu.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define HIT_START    0x004584u
#define PLAY_ACTIVE  0x004778u
#define PLAY_END_47EE 0x0047EEu
#define SND_523E     0x00523Eu
#define SCORE_RUNS   0x00EFA8u
#define FLAG_A9      0x1000A9u   /* -$7f57, A5 bit 7 */
#define FLAG_AC      0x1000ACu   /* -$7f54, A5 */
#define DRAW_FLAGS   0x10429Cu   /* -$3d64, A5 bit 2 */

#define RUNNER_IDLE  0x00007132u
#define RUNNER_DONE  0x00003258u

#define FIELD_MAP    0x068C40u
#define TILE_KINDS   0x07B260u

#define BALL         0x104374u
#define HOLDER       0x1043E8u
#define GAME_TASK    0x1043C8u
#define RUNNERS      0x1043A0u
#define FALLBACK_TK  0x104410u

#define LOOSE        0x10009Au   /* bit 7: ball down */
#define VIEW_FLAGS   0x1000A2u   /* bit 6: overhead fielding view */
#define FLAGS_A5     0x1000A5u   /* bit 5: fair/in-play */
#define FLAGS_A6     0x1000A6u   /* bit 6: HR/dead-ball state */
#define FLAGS_A8     0x1000A8u   /* bit 3: HR */
#define FLAGS_AB     0x1000ABu   /* bit 1/2/5: end flags */
#define BASES        0x1000B2u
#define BASES_HI     0x1000B3u
#define BALL_KIND    0x1000BEu

#define BASE_2B_X    0x0700u
#define BASE_2B_Y    0x0B00u
#define BASE_3B_X    0x0500u
#define BASE_3B_Y    0x0D00u

static int s_fix, s_log, s_force;
static int s_play_active;
static uint32_t s_start_r[4];
static uint8_t s_start_bases;
static uint8_t s_start_runs;
static gr_watch_t s_watch;
static long s_frame;

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FE00u; }

static uint8_t read_tile_kind(int16_t bx, int16_t by) {
    if (bx >= 0 && bx <= 0x0E00 && by >= 0 && by <= 0x1200) {
        uint32_t off = groundrule_map_offset(bx, by);
        if (off < 0x12600u) {
            uint16_t word = ng_r16(FIELD_MAP + off) & 0x3FFFu;
            return ng_r8(TILE_KINDS + word);
        }
    }
    return (uint8_t)(ng_r16(FALLBACK_TK) & 0xFFu);
}

static void snapshot_play(void) {
    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return;
    for (int i = 0; i < 4; i++) {
        uint32_t rp = ng_r32(RUNNERS + 4u * (uint32_t)i);
        s_start_r[i] = valid_ptr(rp) ? rp : 0;
    }
    s_start_bases = (uint8_t)(((s_start_r[1] != 0) ? 1u : 0u) |
                              ((s_start_r[2] != 0) ? 2u : 0u) |
                              ((s_start_r[3] != 0) ? 4u : 0u));
    uint8_t half = ng_r8(task + 0x43);
    s_start_runs = ng_r8(task + ((half & 1u) ? 0x45u : 0x44u));
    groundrule_watch_reset(&s_watch);
    s_play_active = 1;
}

static void hook_hit_start(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_play_active) snapshot_play();
}

static void hook_play_active(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix) return;
    if (!s_play_active) snapshot_play();

    uint32_t task = ng_r32(GAME_TASK);
    uint32_t ball = ng_r32(BALL);
    if (!valid_ptr(task) || !valid_ptr(ball)) return;

    int16_t bx = (int16_t)ng_r16(ball + 0x10);
    int16_t by = (int16_t)ng_r16(ball + 0x14);
    int16_t bz = (int16_t)ng_r16(ball + 0x18);

    gr_sample_t s;
    s.ball_kind = (int)ng_r16(BALL_KIND);
    s.fair = 1;
    s.foul = (ng_r8(FLAGS_A5) & 0x20u) != 0 && (ng_r8(FLAGS_A8) & 0x40u) != 0;
    s.hr = (ng_r8(FLAGS_A8) & 0x08u) != 0;
    s.held = ng_r32(HOLDER) != 0;
    s.ball_down = (ng_r8(LOOSE) & 0x80u) != 0;
    s.tile_kind = read_tile_kind(bx, by);
    s.ball_z = bz;
    s.vx = (int32_t)ng_r32(ball + 0x24);
    s.vy = (int32_t)ng_r32(ball + 0x28);

    if (!groundrule_watch_step(&s_watch, &s)) return;

    uint8_t half = ng_r8(task + 0x43);
    int is_bot = (half & 1u) != 0;
    uint8_t vis = ng_r8(task + 0x44);
    uint8_t home = ng_r8(task + 0x45);
    uint8_t cur_runs = is_bot ? home : vis;
    int already = (int)cur_runs - (int)s_start_runs;
    if (already < 0) already = 0;

    gr_award_t aw = groundrule_award(s_start_bases, already);

    /* Retire runners that started on 2B/3B if still active. */
    for (int i = 2; i <= 3; i++) {
        uint32_t rp = s_start_r[i];
        if (!rp) continue;
        uint32_t st = ng_r32(rp);
        if (st != 0 && st != RUNNER_DONE) ng_w32(rp, RUNNER_DONE);
    }

    /* Place batter on 2B and former 1B runner on 3B. */
    if (s_start_r[0]) {
        uint32_t r0 = s_start_r[0];
        ng_w16(r0 + 0x54, 4u);
        ng_w16(r0 + 0x10, BASE_2B_X);
        ng_w16(r0 + 0x14, BASE_2B_Y);
        ng_w16(r0 + 0x18, 0u);
        ng_w32(r0, RUNNER_IDLE);
    }
    if (s_start_r[1]) {
        uint32_t r1 = s_start_r[1];
        ng_w16(r1 + 0x54, 6u);
        ng_w16(r1 + 0x10, BASE_3B_X);
        ng_w16(r1 + 0x14, BASE_3B_Y);
        ng_w16(r1 + 0x18, 0u);
        ng_w32(r1, RUNNER_IDLE);
    }

    ng_w32(RUNNERS + 0u, 0u);
    ng_w32(RUNNERS + 4u, 0u);
    ng_w32(RUNNERS + 8u, s_start_r[0]);
    ng_w32(RUNNERS + 12u, s_start_r[1]);
    ng_w8(BASES, aw.new_bases_mask);
    ng_w8(BASES_HI, 0u);

    /* Dead ball: stop velocity and clear play-live flags so 0047E0 transitions cleanly. */
    ng_w32(ball + 0x24, 0u);
    ng_w32(ball + 0x28, 0u);
    ng_w32(ball + 0x2C, 0u);
    ng_w8(FLAGS_A6, (uint8_t)(ng_r8(FLAGS_A6) & ~0x40u));
    ng_w8(FLAGS_AB, (uint8_t)(ng_r8(FLAGS_AB) & ~0x26u));

    if (s_log) {
        fprintf(stderr,
                "[groundrule] f%ld DOUBLE ball=(%X,%X,%X) tile=%02X start_bases=%X already=%d add=%d new_bases=%02X\n",
                s_frame, (uint16_t)bx, (uint16_t)by, (uint16_t)bz, s.tile_kind,
                s_start_bases, already, aw.runs_to_add, aw.new_bases_mask);
    }
    menu_toast("Ground-rule double");

    ng_w8(FLAG_A9, (uint8_t)(ng_r8(FLAG_A9) & ~0x80u));
    if (aw.runs_to_add > 0) {
        int walkoff = is_bot && ((half >> 1) >= 8) && ((int)home + aw.runs_to_add > (int)vis);
        if (walkoff) {
            ng_w8(DRAW_FLAGS, (uint8_t)(ng_r8(DRAW_FLAGS) | 0x04u));
            ng_w8(FLAG_AC, 0u);
        }
        CPU.d[0] = (CPU.d[0] & 0xFFFF0000u) | (uint16_t)aw.runs_to_add;
        ng_push32(PLAY_END_47EE);
        CPU.pc = SCORE_RUNS;
    } else {
        CPU.d[0] = (CPU.d[0] & 0xFFFF0000u) | 5u;
        ng_push32(PLAY_END_47EE);
        CPU.pc = SND_523E;
    }
}

int groundrule_args(int *argc, char **argv) {
    int n = 1, on = 0;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--groundrule-fix")) { s_fix = s_force = on = 1; continue; }
        if (!strcmp(argv[i], "--groundrule-log")) { s_log = on = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return on;
}

void groundrule_set(int on) {
    if (!s_force) s_fix = on ? 1 : 0;
    if (!s_fix) groundrule_watch_reset(&s_watch);
}

int groundrule_on(void) { return s_fix; }

void groundrule_frame(long frame) {
    s_frame = frame;
    if (!(ng_r8(VIEW_FLAGS) & 0x40u)) {
        s_play_active = 0;
        groundrule_watch_reset(&s_watch);
    }
}

void groundrule_init(void) {
    groundrule_watch_reset(&s_watch);
    if (!ng_add_code_hook(HIT_START, hook_hit_start, NULL))
        fprintf(stderr, "[groundrule] cannot hook $%X\n", (unsigned)HIT_START);
    if (!ng_add_code_hook(PLAY_ACTIVE, hook_play_active, NULL))
        fprintf(stderr, "[groundrule] cannot hook $%X\n", (unsigned)PLAY_ACTIVE);
}
