/* matchup.c — lets P1 and P2 pick any two of the 12 teams across both leagues
 * during 1P vs 2P exhibition games (UP/DOWN toggles league; LEFT/RIGHT cycles
 * teams within the active league). 1P League season remains untouched. */
#include "matchup.h"
#include "matchup_logic.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define TS_INIT       0x014A70u
#define TS_STEP       0x015340u
#define TS_CARD       0x0153DCu
#define LOAD_VIS      0x0140B6u
#define LOAD_VIS_RET  0x0140CAu
#define LOAD_VIS_FN   0x0027E2u
#define LOAD_HOME     0x0140CAu
#define LOAD_HOME_RET 0x0140DEu
#define LOAD_HOME_FN  0x002854u

#define RET_P1_STEP   0x014AF4u
#define RET_P2_STEP   0x014B4Cu

#define MODE_2P_FLAG  0x105BD8u   /* -$2428, A5: non-zero = 1P vs 2P */
#define LEAGUE_FLAG   0x105BD9u   /* -$2427, A5: base league (0/1; 2 = WS) */
#define P1_SLOT_ADDR  0x105BDBu   /* -$2425, A5 */
#define P2_SLOT_ADDR  0x105BDCu   /* -$2424, A5 */
#define MODE_A2       0x1000A2u   /* bit 0: demo */
#define SFX_MUTE      0x105B87u   /* -$2479, A5 */
#define SFX_FLAGS     0x104A1Cu   /* -$35E4, A5 bit 6: queue full */
#define SFX_QUEUE     0x104996u   /* -$366A, A5 */
#define SFX_COUNT     0x1049D6u   /* -$362A, A5 */

#define VRAM_ADDR     0x3C0000u
#define VRAM_DATA     0x3C0002u
#define VRAM_MOD      0x3C0004u

static int s_fix, s_log, s_force;
static int s_active;
static uint8_t s_orig_league;
static uint8_t s_league[2];

/* Matches r_00DED6 + r_007E4E without touching CPU registers or stack. */
static void enqueue_sfx(uint16_t cmd) {
    if ((ng_r8(MODE_A2) & 0x01u) && cmd != 0x7Fu && ng_r8(SFX_MUTE) != 0) return;
    if (ng_r8(SFX_FLAGS) & 0x40u) return;
    uint16_t cnt = ng_r16(SFX_COUNT);
    for (uint16_t i = 0; i < cnt; i += 2u) {
        if (ng_r16(SFX_QUEUE + i) == cmd) return;
    }
    ng_w16(SFX_QUEUE + cnt, cmd);
    cnt += 2u;
    ng_w16(SFX_COUNT, cnt);
    if (cnt >= 0x20u) ng_w8(SFX_FLAGS, (uint8_t)(ng_r8(SFX_FLAGS) | 0x40u));
}

/* Draws a 2-char league badge ("L1" or "L2") above P1 or P2 team card. */
static void draw_league_badge(int who, uint8_t league) {
    uint16_t base = (who == 0) ? 0x7086u : 0x7306u; /* row 6, cols 4-5 (P1) or 24-25 (P2) */
    uint16_t t_l = 0x044Cu;                         /* 'L' in 0x0441='A' bank */
    uint16_t t_n = (uint16_t)(0x0432u + (league & 1u)); /* '1' or '2' */
    ng_w16(VRAM_MOD, 0x0020u);
    ng_w16(VRAM_ADDR, base);
    ng_w16(VRAM_DATA, t_l);
    ng_w16(VRAM_DATA, t_n);
}

static void hook_ts_init(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix || ng_r8(MODE_2P_FLAG) == 0) {
        s_active = 0;
        return;
    }
    uint8_t base = ng_r8(LEAGUE_FLAG) & 1u;
    s_orig_league = ng_r8(LEAGUE_FLAG);
    s_league[0] = base;
    s_league[1] = base;
    s_active = 1;
    draw_league_badge(0, s_league[0]);
    draw_league_badge(1, s_league[1]);
    if (s_log) fprintf(stderr, "[matchup] init 2P cross-league base=%u\n", base);
}

static void hook_ts_step(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix || ng_r8(MODE_2P_FLAG) == 0 || !s_active) return;

    ng_w8(LEAGUE_FLAG, s_orig_league);
    uint32_t ret = ng_r32(CPU.a[7]);
    int who = (ret == RET_P1_STEP) ? 0 : (ret == RET_P2_STEP) ? 1 : -1;
    if (who < 0) return;

    matchup_pick_t cur   = { (uint8_t)(CPU.d[0] & 0xFFu), s_league[who] };
    matchup_pick_t other = { (uint8_t)(CPU.d[4] & 0xFFu), s_league[who ^ 1] };
    uint8_t edge = (uint8_t)(CPU.d[3] & 0xFFu);
    matchup_pick_t next;

    int changed = matchup_step(cur, other, edge, &next);
    s_league[who] = next.league;
    CPU.d[0] = (CPU.d[0] & 0xFFFFFF00u) | next.slot;
    if (changed) {
        enqueue_sfx(0x0060u);
        draw_league_badge(who, next.league);
        if (s_log) {
            fprintf(stderr, "[matchup] P%d edge=%02X -> L%u slot %u (team %d)\n",
                    who + 1, edge, next.league + 1u, next.slot, matchup_team_id(next));
        }
    }
    CPU.pc = ng_pop32();
}

static void hook_ts_card(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix || ng_r8(MODE_2P_FLAG) == 0 || !s_active) return;

    int who = (int)(CPU.d[0] & 1u);
    ng_w8(LEAGUE_FLAG, s_league[who]);
    draw_league_badge(who, s_league[who]);
    if (s_log) {
        fprintf(stderr, "[matchup] card P%d slot=%u league=L%u (team %u)\n",
                who + 1, (unsigned)(CPU.d[1] & 0xFFu), s_league[who] + 1u,
                (unsigned)((CPU.d[1] & 0xFFu) + 6u * s_league[who]));
    }
}

static void hook_load_vis(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix || ng_r8(MODE_2P_FLAG) == 0 || !s_active) return;

    ng_w8(LEAGUE_FLAG, s_orig_league);
    uint16_t id = (uint16_t)((ng_r8(P1_SLOT_ADDR) % 6u) + 6u * s_league[0]);
    CPU.d[0] = (CPU.d[0] & 0xFFFF0000u) | id;
    if (s_log) fprintf(stderr, "[matchup] load VIS team %u (L%u)\n", id, s_league[0] + 1u);
    ng_push32(LOAD_VIS_RET);
    CPU.pc = LOAD_VIS_FN;
}

static void hook_load_home(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!s_fix || ng_r8(MODE_2P_FLAG) == 0 || !s_active) return;

    uint16_t id = (uint16_t)((ng_r8(P2_SLOT_ADDR) % 6u) + 6u * s_league[1]);
    CPU.d[0] = (CPU.d[0] & 0xFFFF0000u) | id;
    if (s_log) fprintf(stderr, "[matchup] load HOME team %u (L%u)\n", id, s_league[1] + 1u);
    s_active = 0;
    ng_w8(LEAGUE_FLAG, s_orig_league);
    ng_push32(LOAD_HOME_RET);
    CPU.pc = LOAD_HOME_FN;
}

int matchup_args(int *argc, char **argv) {
    int n = 1, on = 0;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--crossleague-fix")) { s_fix = s_force = on = 1; continue; }
        if (!strcmp(argv[i], "--crossleague-log")) { s_log = on = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return on;
}

void matchup_set(int on) {
    if (!s_force) s_fix = on ? 1 : 0;
    if (!s_fix) s_active = 0;
}

int matchup_on(void) { return s_fix; }

void matchup_init(void) {
    s_active = 0;
    s_league[0] = 0;
    s_league[1] = 0;
    if (!ng_add_code_hook(TS_INIT, hook_ts_init, NULL))
        fprintf(stderr, "[matchup] cannot hook $%X\n", (unsigned)TS_INIT);
    if (!ng_add_code_hook(TS_STEP, hook_ts_step, NULL))
        fprintf(stderr, "[matchup] cannot hook $%X\n", (unsigned)TS_STEP);
    if (!ng_add_code_hook(TS_CARD, hook_ts_card, NULL))
        fprintf(stderr, "[matchup] cannot hook $%X\n", (unsigned)TS_CARD);
    if (!ng_add_code_hook(LOAD_VIS, hook_load_vis, NULL))
        fprintf(stderr, "[matchup] cannot hook $%X\n", (unsigned)LOAD_VIS);
    if (!ng_add_code_hook(LOAD_HOME, hook_load_home, NULL))
        fprintf(stderr, "[matchup] cannot hook $%X\n", (unsigned)LOAD_HOME);
}
