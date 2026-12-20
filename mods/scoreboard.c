/* scoreboard.c — allows scores past 99 (up to 255) without clamping/ending the
 * game early, and renders 3-digit totals on the top-left HUD and score box. */
#include "scoreboard.h"
#include "scoreboard_logic.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define SCORE_ADD      0x00EFA8u
#define SCORE_SYNC     0x00F076u
#define HUD_DRAW_END   0x009456u
#define BOX_DRAW_END   0x0095ECu

#define GAME_TASK      0x1043C8u
#define INNING_TBL     0x104510u   /* -$3AF0, A5 */
#define VIS_TILE       0x104552u   /* -$3AAE, A5 */
#define HOME_TILE      0x104554u   /* -$3AAC, A5 */
#define MAIN_STATE     0x10001Au   /* -$7FE6, A5 */

#define VRAM_ADDR      0x3C0000u
#define VRAM_DATA      0x3C0002u
#define VRAM_MOD       0x3C0004u

/* Verified 8x16 digit tiles in the fix bank (Probe A1 & A3). */
#define TILE_TOP_0     0x0460u
#define TILE_BOT_0     0x046Au
#define TILE_SPACE     0x00FFu

static int s_fix, s_log, s_force;

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FE00u; }

static void write_fix_8x16(uint16_t addr, uint16_t top, uint16_t bot) {
    ng_w16(VRAM_MOD, 0x0001u);
    ng_w16(VRAM_ADDR, addr);
    ng_w16(VRAM_DATA, top);
    ng_w16(VRAM_DATA, bot);
    ng_w16(VRAM_MOD, 0x0020u);
}

static void draw_3digits(uint16_t c0, uint16_t c1, uint16_t c2, uint8_t runs, uint16_t clear_addr) {
    if (runs >= 100u) {
        int d[3];
        scoreboard_digits(runs, d);
        write_fix_8x16(c0, (uint16_t)(TILE_TOP_0 + d[0]), (uint16_t)(TILE_BOT_0 + d[0]));
        write_fix_8x16(c1, (uint16_t)(TILE_TOP_0 + d[1]), (uint16_t)(TILE_BOT_0 + d[1]));
        write_fix_8x16(c2, (uint16_t)(TILE_TOP_0 + d[2]), (uint16_t)(TILE_BOT_0 + d[2]));
    } else {
        write_fix_8x16(clear_addr, TILE_SPACE, TILE_SPACE);
    }
}

static void hook_score_add(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix) return;

    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return;

    uint8_t add = (uint8_t)(CPU.d[0] & 0xFFu);
    uint8_t half = ng_r8(task + 0x43u);
    int is_bot = (half & 1u) != 0;
    uint32_t score_addr = task + (is_bot ? 0x45u : 0x44u);
    uint8_t cur = ng_r8(score_addr);

    if ((unsigned)cur + (unsigned)add <= 99u) return;

    uint8_t next = scoreboard_add_runs(cur, add);
    ng_w8(score_addr, next);

    uint16_t off = scoreboard_inning_offset(half);
    uint16_t prev_tile = ng_r16(INNING_TBL + off);
    unsigned inn_runs = (prev_tile >= 0x18BEu) ? (unsigned)(prev_tile - 0x18BEu) : 0u;
    uint8_t new_inn = scoreboard_add_runs((uint8_t)(inn_runs > 255u ? 255u : inn_runs), add);
    ng_w16(INNING_TBL + off, scoreboard_sprite_tile(new_inn));

    ng_w16(is_bot ? HOME_TILE : VIS_TILE, scoreboard_sprite_tile(next));

    uint8_t vis = ng_r8(task + 0x44u);
    uint8_t home = ng_r8(task + 0x45u);
    if (scoreboard_is_walkoff(half, vis, home)) {
        ng_w32(task, 0x00003D54u);
        ng_w32(MAIN_STATE, 0x0000106Au);
    }

    if (s_log) {
        fprintf(stderr, "[score3] half=%02X %s %u+%u=%u (vis=%u home=%u)\n",
                half, is_bot ? "HOME" : "VIS", cur, add, next, vis, home);
    }

    CPU.pc = ng_pop32();
}

static void hook_score_sync(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix) return;

    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return;

    uint8_t vis = ng_r8(task + 0x44u);
    uint8_t home = ng_r8(task + 0x45u);
    if (vis <= 99u && home <= 99u) return;

    ng_w16(VIS_TILE, scoreboard_sprite_tile(vis));
    ng_w16(HOME_TILE, scoreboard_sprite_tile(home));
    CPU.pc = ng_pop32();
}

static void hook_hud_end(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix) return;

    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return;

    uint8_t vis = ng_r8(task + 0x44u);
    uint8_t home = ng_r8(task + 0x45u);
    draw_3digits(0x7048u, 0x7068u, 0x7088u, vis, 0x7048u);
    draw_3digits(0x70C8u, 0x70E8u, 0x7108u, home, 0x7108u);
    if (s_log && (vis >= 100u || home >= 100u))
        fprintf(stderr, "[score3] HUD draw vis=%u home=%u\n", vis, home);
}

static void hook_box_end(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix) return;

    uint32_t task = ng_r32(GAME_TASK);
    if (!valid_ptr(task)) return;

    uint8_t vis = ng_r8(task + 0x44u);
    uint8_t home = ng_r8(task + 0x45u);
    draw_3digits(0x720Bu, 0x722Bu, 0x724Bu, vis, 0x720Bu);
    draw_3digits(0x72ABu, 0x72CBu, 0x72EBu, home, 0x72EBu);
    if (s_log && (vis >= 100u || home >= 100u))
        fprintf(stderr, "[score3] BOX draw vis=%u home=%u\n", vis, home);
}

int scoreboard_args(int *argc, char **argv) {
    int n = 1, on = 0;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--score3-fix")) { s_fix = s_force = on = 1; continue; }
        if (!strcmp(argv[i], "--score3-log")) { s_log = on = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return on;
}

void scoreboard_set(int on) {
    if (!s_force) s_fix = on ? 1 : 0;
}

int scoreboard_on(void) { return s_fix; }

void scoreboard_init(void) {
    if (!ng_add_code_hook(SCORE_ADD, hook_score_add, NULL))
        fprintf(stderr, "[score3] cannot hook $%X\n", (unsigned)SCORE_ADD);
    if (!ng_add_code_hook(SCORE_SYNC, hook_score_sync, NULL))
        fprintf(stderr, "[score3] cannot hook $%X\n", (unsigned)SCORE_SYNC);
    if (!ng_add_code_hook(HUD_DRAW_END, hook_hud_end, NULL))
        fprintf(stderr, "[score3] cannot hook $%X\n", (unsigned)HUD_DRAW_END);
    if (!ng_add_code_hook(BOX_DRAW_END, hook_box_end, NULL))
        fprintf(stderr, "[score3] cannot hook $%X\n", (unsigned)BOX_DRAW_END);
}
