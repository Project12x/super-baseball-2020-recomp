/* radar.c — snapshots live game state for the fielding radar and edge markers. */
#include "radar.h"
#include "switcher.h"
#include "switcher_logic.h"
#include "widescreen.h"
#include "widescreen_logic.h"
#include <neogeorecomp/bus.h>
#include <string.h>

#define FIELDERS   0x10437Cu
#define RUNNERS    0x1043A0u   /* batter, 1B, 2B, 3B runner object pointers */
#define BALL       0x104374u
#define LAND_X     0x100066u
#define LAND_Y     0x10006Au
#define LOOSE      0x10009Au   /* bit 7: batted ball down */
#define VIEW_FLAGS 0x1000A2u   /* bit 6: overhead fielding view */
#define BALL_KIND  0x1000BEu   /* 1 batted, 2 thrown, 4 pitched */
#define CAM_X      0x104252u
#define CAM_Y      0x104256u
#define DRAW_FLAGS 0x10429Cu   /* bit 5: sprite drawing active */
#define HOLDER     0x1043E8u
#define GAME_TASK  0x1043C8u
#define VISITORS   0x1043C0u
#define HOME       0x1043C4u

static int s_radar_enabled;

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FE00u; }

void radar_set_enabled(int on) { s_radar_enabled = on ? 1 : 0; }
int  radar_enabled(void) { return s_radar_enabled; }

int radar_is_active_now(void) {
    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return 0;
    if (!(ng_r8(VIEW_FLAGS) & 0x40u)) return 0;
    if (!(ng_r8(DRAW_FLAGS) & 0x20u)) return 0;
    uint32_t ball = ng_r32(BALL);
    if (!valid_ptr(ball)) return 0;
    uint16_t kind = ng_r16(BALL_KIND);
    uint32_t holder = ng_r32(HOLDER);
    if (kind != 1u && kind != 2u && holder == 0) return 0;
    for (int i = 0; i < 9; i++) {
        if (!valid_ptr(ng_r32(FIELDERS + 4u * (uint32_t)i))) return 0;
    }
    return 1;
}

static int64_t dist2(int16_t x0, int16_t y0, int16_t x1, int16_t y1) {
    int64_t dx = (int64_t)x0 - (int64_t)x1;
    int64_t dy = (int64_t)y0 - (int64_t)y1;
    return dx * dx + dy * dy;
}

void radar_snapshot(radar_state_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->holder_idx = -1;
    out->controlled_idx = -1;
    out->ball_target_base = -1;

    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return;
    if (!(ng_r8(VIEW_FLAGS) & 0x40u)) return;
    if (!(ng_r8(DRAW_FLAGS) & 0x20u)) return;

    uint32_t ball = ng_r32(BALL);
    if (!valid_ptr(ball)) return;

    uint16_t kind = ng_r16(BALL_KIND);
    uint32_t holder = ng_r32(HOLDER);
    if (kind != 1u && kind != 2u && holder == 0) return;

    /* Validate all nine fielder pointers before declaring the radar active. */
    uint32_t fptrs[9];
    for (int i = 0; i < 9; i++) {
        uint32_t fp = ng_r32(FIELDERS + 4u * (uint32_t)i);
        if (!valid_ptr(fp)) return;
        fptrs[i] = fp;
    }

    out->active = 1;
    if (widescreen_scene_wide()) {
        out->view_w = WIDE_W;
        out->view_margin = WIDE_MARGIN;
        out->hud_anchored = widescreen_hud_on() ? 1 : 0;
    } else {
        out->view_w = RADAR_GAME_W;
        out->view_margin = 0;
        out->hud_anchored = 0;
    }
    out->cam_x = (int16_t)ng_r16(CAM_X);
    out->cam_y = (int16_t)ng_r16(CAM_Y);
    out->ball_x = (int16_t)ng_r16(ball + 0x10);
    out->ball_y = (int16_t)ng_r16(ball + 0x14);
    out->ball_z = (int16_t)ng_r16(ball + 0x18);
    out->land_x = (int16_t)ng_r16(LAND_X);
    out->land_y = (int16_t)ng_r16(LAND_Y);
    out->ball_kind = (int)kind;
    out->ball_down = (ng_r8(LOOSE) & 0x80u) != 0;
    if (kind == 2u) {
        out->ball_target_base = (int)(ng_r16(ball + 0x62) & 3u);
    }

    uint32_t def = (ng_r8(task + 0x43) & 1u) ? ng_r32(VISITORS) : ng_r32(HOME);
    out->human_defense = valid_ptr(def) && ((ng_r8(def + 0x35) & 0x80u) == 0);

    int16_t tx = (kind == 1u && !out->ball_down) ? out->land_x : out->ball_x;
    int16_t ty = (kind == 1u && !out->ball_down) ? out->land_y : out->ball_y;

    for (int i = 0; i < 9; i++) {
        uint32_t fp = fptrs[i];
        uint32_t st = ng_r32(fp);
        out->fielders[i].x = (int16_t)ng_r16(fp + 0x10);
        out->fielders[i].y = (int16_t)ng_r16(fp + 0x14);
        out->fielders[i].on_base = (ng_r8(fp + 0x35) & 1u) != 0;
        int is_chaser = switcher_is_player_chaser(st);
        out->fielders[i].is_chaser = (uint8_t)is_chaser;
        if (is_chaser) out->chaser_mask |= (uint16_t)(1u << i);
        if (holder && fp == holder) out->holder_idx = i;
    }

    /* Controlled fielder: holder if held; else switcher selection if valid; else nearest chaser. */
    if (out->holder_idx >= 0) {
        out->controlled_idx = out->holder_idx;
    } else {
        int sel = switcher_selected();
        if (sel >= 0 && sel < 9 && (out->chaser_mask & (1u << sel))) {
            out->controlled_idx = sel;
        } else {
            int64_t best = -1;
            for (int i = 0; i < 9; i++) {
                if (!(out->chaser_mask & (1u << i))) continue;
                int64_t d = dist2(out->fielders[i].x, out->fielders[i].y, tx, ty);
                if (best < 0 || d < best) { best = d; out->controlled_idx = i; }
            }
        }
    }

    /* Active baserunners ($1043A0..$1043AC). */
    for (int i = 0; i < 4; i++) {
        uint32_t rp = ng_r32(RUNNERS + 4u * (uint32_t)i);
        if (!valid_ptr(rp)) continue;
        if (ng_r32(rp) == 0) continue;
        int16_t rx = (int16_t)ng_r16(rp + 0x10);
        int16_t ry = (int16_t)ng_r16(rp + 0x14);
        if (rx < -0x200 || rx > 0x1000 || ry < 0x000 || ry > 0x1200) continue;
        out->runners[i].active = 1;
        out->runners[i].x = rx;
        out->runners[i].y = ry;
    }
}
