/* Pure-C tests for cross-league exhibition selection (mods/matchup_logic.c). */
#include "matchup_logic.h"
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
    matchup_pick_t out;

    /* 1. Team ID mapping across all 12 teams. */
    for (uint8_t lg = 0; lg < 2; lg++) {
        for (uint8_t sl = 0; sl < 6; sl++) {
            matchup_pick_t p = { sl, lg };
            check(matchup_team_id(p) == (int)(lg * 6 + sl), "team id matches league*6+slot");
        }
    }

    /* 2. RIGHT skips opponent only when in the same league. */
    matchup_pick_t cur = { 0, 0 }, other = { 1, 0 };
    check(matchup_step(cur, other, 0x08u, &out) == 1 && out.league == 0 && out.slot == 2,
          "RIGHT skips opponent in same league");

    other.league = 1;
    check(matchup_step(cur, other, 0x08u, &out) == 1 && out.league == 0 && out.slot == 1,
          "RIGHT allows same slot when opponent is in other league");

    /* 3. LEFT wraps 0 -> 5 and skips opponent when same league. */
    cur.slot = 0; cur.league = 0;
    other.slot = 5; other.league = 0;
    check(matchup_step(cur, other, 0x04u, &out) == 1 && out.league == 0 && out.slot == 4,
          "LEFT wraps and skips opponent in same league");

    /* 4. UP/DOWN toggles league and preserves slot when no collision. */
    cur.slot = 2; cur.league = 0;
    other.slot = 5; other.league = 1;
    check(matchup_step(cur, other, 0x01u, &out) == 1 && out.league == 1 && out.slot == 2,
          "UP toggles league 0 -> 1");
    cur.league = 1;
    check(matchup_step(cur, other, 0x02u, &out) == 1 && out.league == 0 && out.slot == 2,
          "DOWN toggles league 1 -> 0");

    /* 5. UP/DOWN colliding with opponent auto-advances slot by 1. */
    cur.slot = 5; cur.league = 0;
    other.slot = 5; other.league = 1;
    check(matchup_step(cur, other, 0x01u, &out) == 1 && out.league == 1 && out.slot == 0,
          "UP collision auto-advances slot mod 6");

    /* 6. Zero or button-only input is a no-op. */
    cur.slot = 3; cur.league = 1;
    check(matchup_step(cur, other, 0x00u, &out) == 0 && out.league == 1 && out.slot == 3,
          "zero edge is no-op");
    check(matchup_step(cur, other, 0xF0u, &out) == 0 && out.league == 1 && out.slot == 3,
          "button-only edge is no-op");

    printf("matchup_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
