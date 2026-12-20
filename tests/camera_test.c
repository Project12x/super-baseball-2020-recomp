/* Pure-C tests for fielding camera look-ahead (mods/camera_logic.c). */
#include "camera_logic.h"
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
    cam_state_t st;
    camera_reset(&st);

    /* 1. Fly ball toward LF biases camera left and up compared to ball-locked camera. */
    cam_in_t in = {
        .cam_x_fx = (0x700 - 0xA0) << 16,
        .cam_y_fx = ((0xD00 >> 1) - 0x80) << 16,
        .ball_x = 0x700, .ball_y = 0xD00, .ball_z = 0x80,
        .land_x = 0x480, .land_y = 0x700,
        .ball_kind = 1, .ball_down = 0, .held = 0,
        .stock_dx = 0, .stock_dy = 0
    };
    cam_out_t out = camera_step(&st, &in);
    check(out.engaged == 1, "fly ball engages look-ahead");
    check(out.dx < 0, "LF fly ball moves camera left");
    check(out.dy < 0, "deep fly ball moves camera up");
    check(out.dx >= -0x00038000 && out.dy >= -0x00038000, "step magnitude clamped to 3.5 px/frame");

    /* 2. Fly ball toward RF moves camera right. */
    camera_reset(&st);
    in.land_x = 0x980;
    in.land_y = 0x700;
    out = camera_step(&st, &in);
    check(out.engaged == 1 && out.dx > 0, "RF fly ball moves camera right");

    /* 3. Extreme landing spot still keeps ball comfortably inside [44..276] x [32..196]. */
    camera_reset(&st);
    in.ball_x = 0x700;
    in.ball_y = 0x900;
    in.ball_z = 0xA0;
    in.land_x = 0xD00;
    in.land_y = 0x040;
    in.cam_x_fx = (0x700 - 0xA0) << 16;
    in.cam_y_fx = ((0x900 >> 1) - 0x90) << 16;
    for (int f = 0; f < 160; f++) {
        out = camera_step(&st, &in);
        in.cam_x_fx += out.dx;
        in.cam_y_fx += out.dy;
    }
    int ball_sx = in.ball_x - (in.cam_x_fx >> 16);
    int ball_sy = (in.ball_y >> 1) - (in.cam_y_fx >> 16);
    check(ball_sx >= 40 && ball_sx <= 280, "ball stays within horizontal viewport margin");
    check(ball_sy >= 28 && ball_sy <= 200, "ball shadow stays within vertical viewport margin");

    /* 4. Out-of-bounds HR landing coords clamp safely without overflow. */
    camera_reset(&st);
    in.land_x = -0x200;
    in.land_y = -0x100;
    in.cam_x_fx = (0x700 - 0xA0) << 16;
    in.cam_y_fx = ((0x900 >> 1) - 0x90) << 16;
    out = camera_step(&st, &in);
    check(out.engaged == 1 && out.dx < 0 && out.dy < 0, "out-of-bounds landing clamps cleanly");

    /* 5. After ball lands, decay smoothly moves back toward ball then releases. */
    in.ball_down = 1;
    in.ball_z = 0;
    in.stock_dx = 0x10000;
    in.stock_dy = -0x10000;
    in.cam_x_fx = (0x500) << 16; /* well left of ball_x - 0xA0 = 0x660 */
    in.cam_y_fx = ((0x900 >> 1) - 0xA0) << 16;
    out = camera_step(&st, &in);
    check(out.engaged == 1 && out.dx > 0, "decay smoothly returns camera toward landed ball");
    check(out.dx <= 0x00028000, "decay step capped at 2.5 px/frame");
    /* Put camera inside stock deadzone -> releases immediately to stock delta. */
    in.cam_x_fx = (0x700 - 0xA0) << 16;
    in.cam_y_fx = ((0x900 >> 1) - 0xA0) << 16;
    out = camera_step(&st, &in);
    check(out.engaged == 0 && out.dx == in.stock_dx && out.dy == in.stock_dy,
          "decay releases to stock once inside deadzone");

    /* 6. Throws and pitches pass stock delta untouched when idle. */
    camera_reset(&st);
    in.ball_kind = 2;
    in.ball_down = 0;
    in.ball_z = 0x40;
    in.stock_dx = 0x20000;
    in.stock_dy = -0x20000;
    out = camera_step(&st, &in);
    check(out.engaged == 0 && out.dx == 0x20000 && out.dy == -0x20000, "thrown ball uses stock camera");
    in.ball_kind = 4;
    out = camera_step(&st, &in);
    check(out.engaged == 0 && out.dx == 0x20000 && out.dy == -0x20000, "pitched ball uses stock camera");

    /* 7. Small error inside 4 px deadzone returns zero step. */
    camera_reset(&st);
    in.ball_kind = 1;
    in.ball_down = 0;
    in.held = 0;
    in.ball_x = 0x700;
    in.ball_y = 0x900;
    in.ball_z = 0x80;
    in.land_x = 0x700;
    in.land_y = 0x900;
    in.cam_x_fx = (0x700 - 0xA0 + 2) << 16;
    in.cam_y_fx = ((0x900 >> 1) - 0x80) << 16;
    out = camera_step(&st, &in);
    check(out.engaged == 1 && out.dx == 0 && out.dy == 0, "deadzone suppresses micro-jitter");

    printf("camera_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
