/* Pure-C fielding camera look-ahead math, independent of the Neo Geo runtime. */
#pragma once
#include <stdint.h>

typedef struct {
    int32_t cam_x_fx;   /* 16.16 fixed-point camera top-left X ($104252) */
    int32_t cam_y_fx;   /* 16.16 fixed-point camera top-left Y ($104256) */
    int16_t ball_x;     /* Ball world X */
    int16_t ball_y;     /* Ball world Y */
    int16_t ball_z;     /* Ball height above ground */
    int16_t land_x;     /* Predicted landing world X ($100066) */
    int16_t land_y;     /* Predicted landing world Y ($10006A) */
    int     ball_kind;  /* 1 batted, 2 thrown, 4 pitched */
    int     ball_down;  /* $10009A bit 7: batted ball has landed */
    int     held;       /* Non-zero if a fielder holds the ball */
    int32_t stock_dx;   /* Stock D0 step passed to $00B106 */
    int32_t stock_dy;   /* Stock D1 step passed to $00B106 */
} cam_in_t;

typedef struct {
    int active;
    int decay_frames;
} cam_state_t;

typedef struct {
    int32_t dx;
    int32_t dy;
    int     engaged;
} cam_out_t;

void camera_reset(cam_state_t *st);
cam_out_t camera_step(cam_state_t *st, const cam_in_t *in);
