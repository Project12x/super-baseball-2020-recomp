/* throws.c — hooks throw launch ($7020) and catch checks ($BE8E, $BEC4) so stray
 * fielders (especially the pitcher) do not snatch throws meant for another base. */
#include "throws.h"
#include "throws_logic.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define FIELDERS      0x10437Cu
#define BALL          0x104374u
#define BALL_KIND     0x1000BEu
#define LOOSE         0x10009Au   /* bit 7: ball down / loose */
#define PLAY          0x10009Bu   /* bit 5: throw passed target */
#define DEF_HELD      0x1043F2u   /* defensive player held input (bit 4 = A) */
#define DEF_EDGE      0x1043F3u   /* defensive player edge input (bit 4 = A) */
#define GAME_TASK     0x1043C8u
#define VISITORS      0x1043C0u
#define HOME          0x1043C4u

#define HOOK_DEAL     0x002F16u   /* not hooked here; we infer defending team from task/teams */
#define HOOK_THROW    0x007020u   /* throw launch: A4 = thrower, ($46,A4) = target base */
#define HOOK_CATCH    0x00BE8Eu   /* inside $BE78 right after jsr $BE10 */
#define HOOK_JCATCH   0x00BEC4u   /* inside $BEAE right after jsr $BE10 */
#define RET_DIST_ONLY 0x006CDAu   /* $6CD6 calls $BE78 only to read distance in D0 */

static int s_log, s_force, s_fix;
static long s_frame;
static uint32_t s_thrower;
static long s_throw_frame = -1000;
static int s_throw_target = -1;

static const char *const k_pos[9] = { "P", "C", "1B", "2B", "3B", "SS", "LF", "CF", "RF" };

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FF00u; }

static int fielder_index(uint32_t ptr) {
    for (int i = 0; i < 9; i++) {
        if (ng_r32(FIELDERS + 4u * (uint32_t)i) == ptr) return i;
    }
    return -1;
}

static int defending_is_human(void) {
    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return 0;
    /* Half inning bit 0: 0 = top (home defends), 1 = bottom (visitors defend). */
    uint32_t def = (ng_r8(task + 0x43) & 1u) ? ng_r32(VISITORS) : ng_r32(HOME);
    if (!valid_ptr(def)) return 0;
    return (ng_r8(def + 0x35) & 0x80u) == 0;
}

static void hook(uint32_t addr, void *user) {
    (void)user;
    if (addr == HOOK_THROW) {
        s_thrower = CPU.a[4];
        s_throw_frame = s_frame;
        s_throw_target = (int)(ng_r16(CPU.a[4] + 0x46) & 3u);
        if (s_log) {
            int idx = fielder_index(s_thrower);
            fprintf(stderr, "[throws] f%ld THROW %s -> base %d\n",
                    s_frame, idx >= 0 ? k_pos[idx] : "?", s_throw_target);
        }
        return;
    }

    if (!s_fix && !s_log) return;

    /* At $BE8E/$BEC4: A4 = candidate fielder, A0 = ball, D0 = xy distance from $BE10. */
    uint32_t ret = ng_r32(CPU.a[7]);
    if (addr == HOOK_CATCH && ret == RET_DIST_ONLY) return;

    uint16_t kind = ng_r16(BALL_KIND);
    if (kind != THROW_KIND_THROWN) return;

    uint32_t ball = CPU.a[0];
    uint32_t f = CPU.a[4];
    if (!valid_ptr(ball) || !valid_ptr(f)) return;

    uint16_t dist = (uint16_t)CPU.d[0];
    int16_t bz = (int16_t)ng_r16(ball + 0x18);
    int16_t fz = (int16_t)ng_r16(f + 0x18);
    uint16_t z_diff = (uint16_t)(bz - fz);

    int is_jump = (addr == HOOK_JCATCH);
    if (!is_jump) {
        /* $BE78 requires dist <= 0x18 and unsigned (bz - fz) < 0x60. */
        if (dist > 0x18u || z_diff >= 0x60u) return;
    } else {
        /* $BEAE checks two height bands: bz < 0x100 (dist <= 0x28, z < 0xC0) or bz >= 0x100 (dist <= 0x40, z < 0x180). */
        if ((uint16_t)bz < 0x100u) {
            if (dist > 0x28u || z_diff >= 0xC0u) return;
        } else {
            if (dist > 0x40u || z_diff >= 0x180u) return;
        }
    }

    throw_catch_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ball_kind = kind;
    ctx.ball_passed = (ng_r8(PLAY) & 0x20u) != 0;
    /* $5D9C does not clear $10009A bit 7 (left over from grounders), so only treat
     * a throw as loose when it has actually come down near the ground. */
    ctx.ball_loose = ((uint16_t)ng_r16(ball + 0x18) <= 8u) && ((ng_r8(LOOSE) & 0x80u) != 0);
    ctx.target_base = (int)(ng_r16(ball + 0x62) & 3u);
    ctx.target_x = (int16_t)ng_r16(ball + 0x48);
    ctx.target_y = (int16_t)ng_r16(ball + 0x4A);
    ctx.fx = (int16_t)ng_r16(f + 0x10);
    ctx.fy = (int16_t)ng_r16(f + 0x14);
    ctx.fielder_ptr = f;
    ctx.thrower_ptr = s_thrower;
    ctx.throw_age = s_frame - s_throw_frame;
    ctx.fielder_routine = ng_r32(f);
    ctx.fielder_on_base = (ng_r8(f + 0x35) & 1u) != 0;
    ctx.fielder_base_bit = (int)(ng_r16(f + 0x6A) & 7u);
    ctx.fielder_base_idx = (int16_t)ng_r16(f + 0x6C);
    ctx.human_defense = (uint8_t)defending_is_human();
    ctx.is_jump_catch = (uint8_t)is_jump;
    ctx.cutoff_pressed = ((ng_r8(DEF_HELD) | ng_r8(DEF_EDGE)) & 0x10u) != 0;

    int allow = throws_allow_catch(&ctx);
    int idx = fielder_index(f);
    if (!allow) {
        if (s_log) {
            fprintf(stderr, "[throws] f%ld BLOCKED %s intercept of throw to base %d (ret=%X d=%X on=%d/%d st=%X)\n",
                    s_frame, idx >= 0 ? k_pos[idx] : "?", ctx.target_base, (unsigned)ret,
                    (unsigned)dist, ctx.fielder_on_base, ctx.fielder_base_bit, (unsigned)ctx.fielder_routine);
        }
        if (s_fix) {
            /* Return 0 in D7 without touching D0. */
            CPU.d[7] = 0;
            CPU.n = 0;
            CPU.z = 1;
            CPU.v = 0;
            CPU.c = 0;
            CPU.pc = ng_pop32();
        }
    } else if (s_log) {
        fprintf(stderr, "[throws] f%ld allowed %s catch of throw to base %d (ret=%X d=%X on=%d/%d st=%X pass=%d loose=%d)\n",
                s_frame, idx >= 0 ? k_pos[idx] : "?", ctx.target_base, (unsigned)ret,
                (unsigned)dist, ctx.fielder_on_base, ctx.fielder_base_bit, (unsigned)ctx.fielder_routine,
                ctx.ball_passed, ctx.ball_loose);
    }
}

int throws_args(int *argc, char **argv) {
    int n = 1;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--throw-log")) { s_log = 1; continue; }
        if (!strcmp(argv[i], "--throw-fix")) { s_force = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return s_log || s_force;
}

void throws_set(int fix) {
    if (s_fix != !!fix) fprintf(stderr, "[throws] throw interceptions: %s\n", fix ? "fixed" : "original");
    s_fix = !!fix;
}

int throws_on(void) { return s_fix; }

void throws_frame(long frame) { s_frame = frame; }

void throws_init(int fix, int switchable) {
    s_fix = fix || s_force;
    if (!s_log && !s_fix && !switchable) return;
    static const uint32_t addrs[] = { HOOK_THROW, HOOK_CATCH, HOOK_JCATCH };
    if (s_fix) fprintf(stderr, "[throws] throw interceptions: fixed\n");
    for (size_t i = 0; i < sizeof(addrs) / sizeof(addrs[0]); i++) {
        if (!ng_add_code_hook(addrs[i], hook, NULL)) {
            fprintf(stderr, "[throws] cannot hook $%X\n", (unsigned)addrs[i]);
        }
    }
}
