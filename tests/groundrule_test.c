/* Pure-C tests for ground-rule double detection & award (mods/groundrule_logic.c). */
#include "groundrule_logic.h"
#include <stdio.h>

static int s_fail;
static int s_pass;

static void check(int cond, const char *msg) {
    if (cond) {
        s_pass++;
    } else {
        fprintf(stderr, "FAIL: %s\n", msg);
        s_fail++;
    }
}

int main(void) {
    gr_watch_t w;
    groundrule_watch_reset(&w);

    /* 1. Batted ball slow on stands tile triggers at 12 frames. */
    gr_sample_t s = {
        .ball_kind = 1, .fair = 1, .foul = 0, .hr = 0, .held = 0, .ball_down = 0,
        .tile_kind = 0x14, .ball_z = 0x40, .vx = 0x1000, .vy = 0x1000
    };
    int fired = 0;
    for (int i = 0; i < 11; i++) fired += groundrule_watch_step(&w, &s);
    check(fired == 0, "slow stands ball does not trigger before 12 frames");
    check(groundrule_watch_step(&w, &s) == 1, "slow stands ball triggers on frame 12");
    check(groundrule_watch_step(&w, &s) == 0, "triggers only once per play");

    /* 2. Fast bouncing ball on stands triggers at 30 frames. */
    groundrule_watch_reset(&w);
    s.vx = 0x20000;
    s.vy = 0x20000;
    s.ball_down = 1;
    fired = 0;
    for (int i = 0; i < 29; i++) fired += groundrule_watch_step(&w, &s);
    check(fired == 0, "moving stands ball does not trigger before 30 frames");
    check(groundrule_watch_step(&w, &s) == 1, "moving stands ball triggers on frame 30");

    /* 3. Ball returning to playable grass resets counters. */
    groundrule_watch_reset(&w);
    s.vx = 0; s.vy = 0; s.ball_down = 0;
    for (int i = 0; i < 10; i++) groundrule_watch_step(&w, &s);
    s.tile_kind = 0x01;
    check(groundrule_watch_step(&w, &s) == 0, "grass tile returns 0");
    check(w.stands_frames == 0 && w.slow_stands_frames == 0, "grass tile resets counters");

    /* 4. Foul / HR / held balls never trigger. */
    groundrule_watch_reset(&w);
    s.tile_kind = 0x16; s.vx = 0; s.vy = 0; s.foul = 1;
    for (int i = 0; i < 40; i++) check(groundrule_watch_step(&w, &s) == 0, "foul never triggers");
    s.foul = 0; s.hr = 1;
    for (int i = 0; i < 40; i++) check(groundrule_watch_step(&w, &s) == 0, "hr never triggers");
    s.hr = 0; s.held = 1;
    for (int i = 0; i < 40; i++) check(groundrule_watch_step(&w, &s) == 0, "held never triggers");

    /* 5. Base awards across runner combinations. */
    gr_award_t a = groundrule_award(0x00, 0);
    check(a.batter_to_2b == 1 && a.r1_to_3b == 0 && a.runs_to_add == 0 && a.new_bases_mask == 0x10,
          "bases empty -> batter on 2B, 0 runs");

    a = groundrule_award(0x01, 0);
    check(a.r1_to_3b == 1 && a.runs_to_add == 0 && a.new_bases_mask == 0x50,
          "runner on 1B -> 2B and 3B, 0 runs");

    a = groundrule_award(0x02, 0);
    check(a.r1_to_3b == 0 && a.runs_to_add == 1 && a.new_bases_mask == 0x10,
          "runner on 2B -> batter on 2B, 1 run");

    a = groundrule_award(0x04, 0);
    check(a.runs_to_add == 1 && a.new_bases_mask == 0x10, "runner on 3B -> 1 run");

    a = groundrule_award(0x03, 0);
    check(a.r1_to_3b == 1 && a.runs_to_add == 1 && a.new_bases_mask == 0x50,
          "1B+2B -> 2B+3B, 1 run");

    a = groundrule_award(0x07, 0);
    check(a.r1_to_3b == 1 && a.runs_to_add == 2 && a.new_bases_mask == 0x50,
          "bases loaded -> 2B+3B, 2 runs");

    /* 6. Deduplicate runs already scored during the play. */
    a = groundrule_award(0x07, 1);
    check(a.runs_to_add == 1, "loaded with 1 already scored adds 1 more");
    a = groundrule_award(0x07, 3);
    check(a.runs_to_add == 0, "over-scored never subtracts runs");

    /* 7. Map offset matches r_00BEFC arithmetic. */
    check(groundrule_map_offset(0x0700, 0x0160) == ((0x0700u >> 3) * 0x90u + ((0x0160u >> 1) & 0xFFF0u) / 8u),
          "map offset matches r_00BEFC");

    printf("groundrule_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
