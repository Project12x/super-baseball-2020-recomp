/* radar_logic.h — pure-C fielding radar & off-screen fielder edge markers. */
#pragma once
#include <stdint.h>

#define RADAR_GAME_W 320
#define RADAR_GAME_H 224

/* Native floating base diamond center (0x04B34A) in 320x224 space, and anchored field map bounds. */
#define RADAR_DIAMOND_CX 264
#define RADAR_DIAMOND_CY 112
#define RADAR_X 210
#define RADAR_Y 48
#define RADAR_W 108
#define RADAR_H 82

/* Field coordinate bounds mapped into the inner radar rectangle. */
#define RADAR_FIELD_X_MIN 0x0080
#define RADAR_FIELD_X_MAX 0x0D80
#define RADAR_FIELD_Y_MIN 0x0200
#define RADAR_FIELD_Y_MAX 0x1040

typedef struct {
    int      active;
    int      view_w;            /* 0 -> 320, or 426 in widescreen */
    int      view_margin;       /* 0 -> 0, or 53 in widescreen */
    int      hud_anchored;      /* 1 when 16:9 Widescreen HUD is Anchored */
    int16_t  cam_x, cam_y;
    int16_t  ball_x, ball_y, ball_z;
    int16_t  land_x, land_y;
    int      ball_kind;         /* 0 none, 1 batted, 2 thrown, 4 pitched */
    int      ball_down;         /* 1 if batted ball has come down */
    int      ball_target_base;  /* 0..3 for throws, -1 otherwise */
    int      holder_idx;        /* 0..8 or -1 */
    int      controlled_idx;    /* 0..8 or -1 */
    uint16_t chaser_mask;       /* bitmask of fielders currently in chase routines */
    int      human_defense;     /* 1 if defending side is player-controlled */
    struct {
        int16_t x, y;
        uint8_t on_base;
        uint8_t is_chaser;
    } fielders[9];
    struct {
        int16_t x, y;
        uint8_t active;
    } runners[4];
} radar_state_t;

void radar_map_point(int16_t fx, int16_t fy, int *rx, int *ry);
void radar_project_screen(int16_t fx, int16_t fy, int16_t fz, int16_t cam_x, int16_t cam_y, int *sx, int *sy);
int  radar_edge_marker(int sx, int sy, int *ex, int *ey, float *dx, float *dy);
void radar_draw(uint32_t *pixels, int stride, int scale, const radar_state_t *st);
