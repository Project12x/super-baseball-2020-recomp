/* switcher_logic.c — pure-C rules for manual fielder switching. */
#include "switcher_logic.h"

int switcher_is_player_chaser(uint32_t routine) {
    return routine >= SWITCH_PLAYER_MIN && routine < SWITCH_PLAYER_MAX;
}

int switcher_is_busy_anim(uint32_t routine) {
    return routine >= SWITCH_BUSY_MIN && routine < SWITCH_BUSY_MAX;
}

static uint64_t dist2_to(int16_t x, int16_t y, int16_t tx, int16_t ty) {
    int64_t dx = (int64_t)x - (int64_t)tx;
    int64_t dy = (int64_t)y - (int64_t)ty;
    return (uint64_t)(dx * dx + dy * dy);
}

int switcher_pick_next(const switch_play_t *p, uint16_t *next_visited_mask) {
    if (!p) return -1;

    int order[SWITCH_NUM_FIELDERS];
    uint64_t d2[SWITCH_NUM_FIELDERS];
    int n = 0;

    for (int i = 0; i < SWITCH_NUM_FIELDERS; i++) {
        if (switcher_is_busy_anim(p->f[i].routine)) continue;
        order[n] = i;
        d2[n] = dist2_to(p->f[i].x, p->f[i].y, p->target_x, p->target_y);
        n++;
    }

    if (n == 0) {
        if (next_visited_mask) *next_visited_mask = p->visited_mask;
        return -1;
    }

    /* Simple insertion sort by ascending distance, tie-broken by fielder index. */
    for (int i = 1; i < n; i++) {
        int oi = order[i];
        uint64_t di = d2[i];
        int j = i - 1;
        while (j >= 0 && (d2[j] > di || (d2[j] == di && order[j] > oi))) {
            order[j + 1] = order[j];
            d2[j + 1] = d2[j];
            j--;
        }
        order[j + 1] = oi;
        d2[j + 1] = di;
    }

    /* Build candidate pool: top 4 nearest eligible fielders, plus a 5th if within 0x400. */
    uint64_t max_d2 = (uint64_t)SWITCH_POOL_MAX_DIST * (uint64_t)SWITCH_POOL_MAX_DIST;
    int pool[SWITCH_NUM_FIELDERS];
    int npool = 0;
    int has_current = 0;

    for (int i = 0; i < n; i++) {
        int include = (npool < SWITCH_POOL_MIN_COUNT) ||
                      (npool < SWITCH_POOL_MAX_COUNT && d2[i] <= max_d2);
        if (order[i] == p->current && !has_current) {
            include = 1;
            has_current = 1;
        }
        if (include && npool < SWITCH_NUM_FIELDERS) {
            pool[npool++] = order[i];
        }
    }

    uint16_t mask = p->visited_mask;
    if (p->current >= 0 && p->current < SWITCH_NUM_FIELDERS) {
        mask |= (uint16_t)(1u << p->current);
    }

    /* First pass: nearest candidate in pool != current and not yet visited. */
    int chosen = -1;
    for (int i = 0; i < npool; i++) {
        int idx = pool[i];
        if (idx == p->current) continue;
        if (!(mask & (uint16_t)(1u << idx))) {
            chosen = idx;
            break;
        }
    }

    /* Second pass: everyone in pool visited — reset mask (keep current) and pick nearest != current. */
    if (chosen < 0) {
        mask = (p->current >= 0 && p->current < SWITCH_NUM_FIELDERS)
                   ? (uint16_t)(1u << p->current)
                   : 0u;
        for (int i = 0; i < npool; i++) {
            int idx = pool[i];
            if (idx == p->current) continue;
            chosen = idx;
            break;
        }
    }

    if (chosen < 0) {
        if (next_visited_mask) *next_visited_mask = mask;
        return -1;
    }

    mask |= (uint16_t)(1u << chosen);
    if (next_visited_mask) *next_visited_mask = mask;
    return chosen;
}

uint32_t switcher_target_routine(int16_t fx, int16_t fy, int16_t cam_x, int16_t cam_y, int ball_down) {
    int sx = (int)fx - (int)cam_x;
    int sy = ((int)fy >> 1) - (int)cam_y;
    if (sx >= 8 && sx <= 312 && sy >= 8 && sy <= 216) {
        return SWITCH_RTN_ONSCREEN;
    }
    return ball_down ? SWITCH_RTN_CHASE_LOOSE : SWITCH_RTN_CHASE_AIR;
}
