/* Pure-C cross-league exhibition matchup selection logic. */
#pragma once
#include <stdint.h>

typedef struct {
    uint8_t slot;   /* 0..5 within league */
    uint8_t league; /* 0 = League 1, 1 = League 2 */
} matchup_pick_t;

int matchup_team_id(matchup_pick_t p);
int matchup_step(matchup_pick_t cur, matchup_pick_t other, uint8_t input_edge, matchup_pick_t *out);
