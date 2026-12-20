/* camera.c — hooks $00B106 (called from r_006658 at return PC $0066E2) to bias
 * the overhead fielding camera smoothly toward the predicted landing spot while
 * a batted ball is in flight. */
#include "camera.h"
#include "camera_logic.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define CAM_MOVE       0x00B106u
#define CAM_RET_FOLLOW 0x0066E2u
#define CAM_X          0x104252u
#define CAM_Y          0x104256u
#define BALL           0x104374u
#define HOLDER         0x1043E8u
#define LAND_X         0x100066u
#define LAND_Y         0x10006Au
#define LOOSE          0x10009Au   /* bit 7: batted ball down */
#define VIEW_FLAGS     0x1000A2u   /* bit 6: overhead fielding view */
#define BALL_KIND      0x1000BEu   /* 1 batted, 2 thrown, 4 pitched */

static int s_fix, s_log, s_force;
static cam_state_t s_state;
static long s_frame;

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FE00u; }

static void hook_cam(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix) return;
    if (ng_r32(CPU.a[7]) != CAM_RET_FOLLOW) return;
    if (!(ng_r8(VIEW_FLAGS) & 0x40u)) return;

    uint32_t ball = ng_r32(BALL);
    if (!valid_ptr(ball)) return;

    cam_in_t in;
    in.cam_x_fx = (int32_t)ng_r32(CAM_X);
    in.cam_y_fx = (int32_t)ng_r32(CAM_Y);
    in.ball_x = (int16_t)ng_r16(ball + 0x10);
    in.ball_y = (int16_t)ng_r16(ball + 0x14);
    in.ball_z = (int16_t)ng_r16(ball + 0x18);
    in.land_x = (int16_t)ng_r16(LAND_X);
    in.land_y = (int16_t)ng_r16(LAND_Y);
    in.ball_kind = (int)ng_r16(BALL_KIND);
    in.ball_down = (ng_r8(LOOSE) & 0x80u) != 0;
    in.held = ng_r32(HOLDER) != 0;
    in.stock_dx = (int32_t)CPU.d[0];
    in.stock_dy = (int32_t)CPU.d[1];

    cam_out_t out = camera_step(&s_state, &in);
    if (out.engaged) {
        CPU.d[0] = (uint32_t)out.dx;
        CPU.d[1] = (uint32_t)out.dy;
        if (s_log && (s_frame % 10 == 0 || in.ball_z > 0)) {
            if (s_frame % 6 == 0) {
                fprintf(stderr, "[camera] f%ld cam=(%X,%X) ball=(%X,%X,%X) land=(%X,%X) d=(%d,%d) decay=%d\n",
                        s_frame, (unsigned)(in.cam_x_fx >> 16), (unsigned)(in.cam_y_fx >> 16),
                        (uint16_t)in.ball_x, (uint16_t)in.ball_y, (uint16_t)in.ball_z,
                        (uint16_t)in.land_x, (uint16_t)in.land_y,
                        (int)(out.dx >> 8), (int)(out.dy >> 8), s_state.decay_frames);
            }
        }
    }
}

int camera_args(int *argc, char **argv) {
    int n = 1, on = 0;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--camera-fix")) { s_fix = s_force = on = 1; continue; }
        if (!strcmp(argv[i], "--camera-log")) { s_log = on = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return on;
}

void camera_set(int on) {
    if (!s_force) s_fix = on ? 1 : 0;
    if (!s_fix) camera_reset(&s_state);
}

int camera_on(void) { return s_fix; }

void camera_frame(long frame) {
    s_frame = frame;
    if (!(ng_r8(VIEW_FLAGS) & 0x40u)) camera_reset(&s_state);
}

void camera_init(void) {
    camera_reset(&s_state);
    if (!ng_add_code_hook(CAM_MOVE, hook_cam, NULL))
        fprintf(stderr, "[camera] cannot hook $%X\n", (unsigned)CAM_MOVE);
}
