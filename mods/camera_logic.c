/* camera_logic.c — smooth fielding camera look-ahead toward predicted ball landing spot. */
#include "camera_logic.h"

#define CAM_MIN_LAND_X   0x100
#define CAM_MAX_LAND_X   0xD00
#define CAM_MIN_LAND_Y   0x040
#define CAM_MAX_LAND_Y   0x1040

#define CAM_OFF_X        0xA0        /* 160 px: horizontal screen center */
#define CAM_BALL_MIN_SX  44          /* keep ball >= 44 px from left edge */
#define CAM_BALL_MAX_SX  276         /* keep ball <= 276 px from left edge */
#define CAM_BALL_MIN_SY  32          /* keep ball shadow >= 32 px from top */
#define CAM_BALL_MAX_SY  196         /* keep ball shadow <= 196 px from top */

#define CAM_BLEND_PCT    55          /* 55% bias toward predicted landing spot */
#define CAM_DEADZONE_FX  0x00040000  /* 4 px deadzone during active look-ahead */
#define CAM_STOCK_DZ_FX  0x00100000  /* 16 px deadzone matching stock r_006658 */
#define CAM_MIN_STEP_FX  0x00008000  /* 0.5 px/frame */
#define CAM_MAX_STEP_FX  0x00038000  /* 3.5 px/frame during flight */
#define CAM_DECAY_STEP   0x00028000  /* 2.5 px/frame returning to stock */
#define CAM_DECAY_FRAMES 45

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int32_t slew_step(int32_t err, int32_t max_step) {
    int32_t aerr = err < 0 ? -err : err;
    if (aerr <= CAM_DEADZONE_FX) return 0;
    int32_t mag = aerr / 8;
    if (mag < CAM_MIN_STEP_FX) mag = CAM_MIN_STEP_FX;
    if (mag > max_step) mag = max_step;
    if (mag > aerr) mag = aerr;
    return err < 0 ? -mag : mag;
}

static int32_t fly_off_y(int16_t ball_z) {
    if (ball_z <= 0) return 0xA0;
    return clamp_i32(0x40 + (ball_z >> 1), 0x50, 0xA8);
}

void camera_reset(cam_state_t *st) {
    if (!st) return;
    st->active = 0;
    st->decay_frames = 0;
}

cam_out_t camera_step(cam_state_t *st, const cam_in_t *in) {
    cam_out_t out = { in->stock_dx, in->stock_dy, 0 };
    if (!st || !in) return out;

    int in_flight = (in->ball_kind == 1 && !in->ball_down && !in->held && in->ball_z > 0);
    if (in_flight) {
        int32_t lx = clamp_i32(in->land_x, CAM_MIN_LAND_X, CAM_MAX_LAND_X);
        int32_t ly = clamp_i32(in->land_y, CAM_MIN_LAND_Y, CAM_MAX_LAND_Y);
        int32_t bx = in->ball_x;
        int32_t by = in->ball_y;

        int32_t tx = bx + ((lx - bx) * CAM_BLEND_PCT) / 100;
        int32_t ty = by + ((ly - by) * CAM_BLEND_PCT) / 100;

        int32_t off_y = fly_off_y(in->ball_z);
        int32_t des_cx = tx - CAM_OFF_X;
        int32_t des_cy = (ty >> 1) - off_y;

        /* Keep the ball and its shadow comfortably inside the 320x224 viewport. */
        int32_t bsy = by >> 1;
        des_cx = clamp_i32(des_cx, bx - CAM_BALL_MAX_SX, bx - CAM_BALL_MIN_SX);
        des_cy = clamp_i32(des_cy, bsy - off_y - 44, bsy - off_y + 44);
        des_cy = clamp_i32(des_cy, bsy - CAM_BALL_MAX_SY, bsy - CAM_BALL_MIN_SY);

        int32_t ex = (des_cx << 16) - in->cam_x_fx;
        int32_t ey = (des_cy << 16) - in->cam_y_fx;

        out.dx = slew_step(ex, CAM_MAX_STEP_FX);
        out.dy = slew_step(ey, CAM_MAX_STEP_FX);
        out.engaged = 1;
        st->active = 1;
        st->decay_frames = CAM_DECAY_FRAMES;
        return out;
    }

    if (st->decay_frames > 0) {
        int32_t off_y = (in->ball_kind == 1) ? fly_off_y(in->ball_z) : 0x70;
        int32_t des_cx = (int32_t)in->ball_x - CAM_OFF_X;
        int32_t des_cy = ((int32_t)in->ball_y >> 1) - off_y;
        int32_t ex = (des_cx << 16) - in->cam_x_fx;
        int32_t ey = (des_cy << 16) - in->cam_y_fx;
        int32_t ax = ex < 0 ? -ex : ex;
        int32_t ay = ey < 0 ? -ey : ey;

        if (ax <= CAM_STOCK_DZ_FX && ay <= CAM_STOCK_DZ_FX) {
            st->active = 0;
            st->decay_frames = 0;
            return out;
        }
        st->decay_frames--;
        if (st->decay_frames == 0) st->active = 0;
        out.dx = slew_step(ex, CAM_DECAY_STEP);
        out.dy = slew_step(ey, CAM_DECAY_STEP);
        out.engaged = 1;
    }

    return out;
}
