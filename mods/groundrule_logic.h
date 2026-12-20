/* Pure-C ground-rule double detection and base-award logic. */
#pragma once
#include <stdint.h>

typedef struct {
    int     ball_kind;  /* 1 batted, 2 thrown, 4 pitched */
    int     fair;       /* 1 if fair play in progress */
    int     foul;       /* 1 if foul ball flag set */
    int     hr;         /* 1 if home run flag set */
    int     held;       /* 1 if a fielder holds the ball */
    int     ball_down;  /* 1 if batted ball has touched down */
    uint8_t tile_kind;  /* field map tile kind byte from $7B260 */
    int16_t ball_z;     /* ball height above ground */
    int32_t vx;         /* 16.16 ball X velocity */
    int32_t vy;         /* 16.16 ball Y velocity */
} gr_sample_t;

typedef struct {
    int stands_frames;
    int slow_stands_frames;
    int triggered;
} gr_watch_t;

typedef struct {
    int     batter_to_2b;
    int     r1_to_3b;
    int     expected_runs;
    int     runs_to_add;
    uint8_t new_bases_mask;
} gr_award_t;

void groundrule_watch_reset(gr_watch_t *w);
int  groundrule_watch_step(gr_watch_t *w, const gr_sample_t *s);
gr_award_t groundrule_award(uint8_t start_bases_mask, int runs_already_scored);
uint32_t groundrule_map_offset(int16_t bx, int16_t by);
