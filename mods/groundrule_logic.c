/* groundrule_logic.c — detects a fair batted ball stuck in the stands and
 * computes the exact ground-rule double base award. */
#include "groundrule_logic.h"

#define GR_STANDS_FRAMES 30
#define GR_SLOW_FRAMES   12
#define GR_SLOW_SPEED    0x4000  /* 0.25 unit/frame in 16.16 */

void groundrule_watch_reset(gr_watch_t *w) {
    if (!w) return;
    w->stands_frames = 0;
    w->slow_stands_frames = 0;
    w->triggered = 0;
}

int groundrule_watch_step(gr_watch_t *w, const gr_sample_t *s) {
    if (!w || !s || w->triggered) return 0;

    if (s->ball_kind != 1 || !s->fair || s->foul || s->hr || s->held) {
        w->stands_frames = 0;
        w->slow_stands_frames = 0;
        return 0;
    }

    if ((s->tile_kind & 0x10u) == 0) {
        w->stands_frames = 0;
        w->slow_stands_frames = 0;
        return 0;
    }

    if (s->ball_down || s->ball_z < 0x100) {
        w->stands_frames++;
    } else {
        w->stands_frames = 0;
    }

    int32_t avx = s->vx < 0 ? -s->vx : s->vx;
    int32_t avy = s->vy < 0 ? -s->vy : s->vy;
    if (avx < GR_SLOW_SPEED && avy < GR_SLOW_SPEED) {
        w->slow_stands_frames++;
    } else {
        w->slow_stands_frames = 0;
    }

    if (w->stands_frames >= GR_STANDS_FRAMES || w->slow_stands_frames >= GR_SLOW_FRAMES) {
        w->triggered = 1;
        return 1;
    }
    return 0;
}

gr_award_t groundrule_award(uint8_t start_bases_mask, int runs_already_scored) {
    gr_award_t a;
    a.batter_to_2b = 1;
    a.r1_to_3b = (start_bases_mask & 0x01u) ? 1 : 0;
    a.expected_runs = ((start_bases_mask & 0x02u) ? 1 : 0) + ((start_bases_mask & 0x04u) ? 1 : 0);
    int delta = a.expected_runs - runs_already_scored;
    a.runs_to_add = delta > 0 ? delta : 0;
    a.new_bases_mask = (uint8_t)(0x10u | (a.r1_to_3b ? 0x40u : 0x00u));
    return a;
}

/* Exact replica of r_00BEFC field map indexing into $68C40. */
uint32_t groundrule_map_offset(int16_t bx, int16_t by) {
    uint16_t d0 = (uint16_t)bx;
    uint16_t d1 = (uint16_t)by;
    d1 >>= 1;
    d0 = (uint16_t)((d0 & 0xFFF0u) >> 3);
    d1 = (uint16_t)((d1 & 0xFFF0u) >> 3);
    return (uint32_t)d0 * 0x90u + (uint32_t)d1;
}
