/* widescreen.c — populates 8 extra scroll columns (4 left, 4 right) and widens
 * r_00B2A2 entity culling during batting & fielding scenes for 16:9 (426x224).
 * Uses 4 verified dispatch hooks: $00B046, $00B04E, $00B2A2, $000AAC. */
#include "widescreen.h"
#include "widescreen_logic.h"
#include "radar.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define HOOK_MAP_A      0x00B046u
#define HOOK_MAP_B      0x00B04Eu
#define HOOK_CULL       0x00B2A2u
#define HOOK_POST_SCROL 0x000AACu   /* right after jsr $8A46 in VBlank */

#define DRAW_FLAGS      0x10429Cu   /* bit 7: plane A, bit 6: plane B, bit 5: sprites */
#define BUF_TOGGLE      0x1058FDu   /* -$2703, A5: bit 0 picks delayed camera slot */
#define CAM_BUF_0       0x10423Au   /* -$3DC6, A5 */
#define CAM_BUF_1       0x104242u   /* -$3DC6+8, A5 */
#define PAL_TABLE       0x062C40u
#define QUEUE_BASE      0x104CA2u   /* -$335E, A5: sprite queue */

#define VRAM_ADDR       0x3C0000u
#define VRAM_DATA       0x3C0002u
#define VRAM_MOD        0x3C0004u

typedef struct {
    uint32_t ptr;
    uint16_t w, h;
    uint8_t  b0, b1;
    uint16_t toff;
    int      wide;
} plane_info_t;

static int s_on, s_force, s_log;
static int s_hud_on, s_hud_force, s_hud_mask;
static int s_logged_wide;
static plane_info_t s_plane[2];

static void record_plane(int idx) {
    uint32_t hdr = CPU.a[0];
    plane_info_t *p = &s_plane[idx];
    p->ptr  = ng_r32(hdr);
    p->w    = ng_r16(hdr + 4u);
    p->h    = ng_r16(hdr + 6u);
    p->b0   = ng_r8(hdr + 8u);
    p->b1   = ng_r8(hdr + 9u);
    p->toff = ng_r16(hdr + 10u);
    p->wide = wide_is_gameplay_map(p->ptr, p->w, p->h);
    if (s_log) {
        fprintf(stderr, "[wide] plane %c load ptr=%06X %ux%u b=(%u,%u) toff=%04X wide=%d\n",
                idx ? 'B' : 'A', p->ptr, p->w, p->h, p->b0, p->b1, p->toff, p->wide);
    }
}

static void hook_map_a(uint32_t addr, void *user) {
    (void)addr; (void)user;
    record_plane(0);
}

static void hook_map_b(uint32_t addr, void *user) {
    (void)addr; (void)user;
    record_plane(1);
}

int widescreen_scene_wide(void) {
    if (!s_on) return 0;
    uint8_t df = ng_r8(DRAW_FLAGS);
    if (!(df & 0x20u)) return 0;
    if ((df & 0x80u) && s_plane[0].wide) return 1;
    if ((df & 0x40u) && s_plane[1].wide) return 1;
    return 0;
}

static void hook_cull(uint32_t addr, void *user) {
    (void)addr; (void)user;
    if (!widescreen_scene_wide()) return;

    int16_t sx    = (int16_t)ng_r16(CPU.a[4] + 0x3Au);
    int16_t sy    = (int16_t)ng_r16(CPU.a[4] + 0x3Cu);
    int16_t pad_r = (int16_t)ng_r16(CPU.a[0] + 0u);
    int16_t pad_l = (int16_t)ng_r16(CPU.a[0] + 2u);
    int16_t pad_t = (int16_t)ng_r16(CPU.a[0] + 4u);
    int16_t pad_b = (int16_t)ng_r16(CPU.a[0] + 6u);

    CPU.d[0] = (CPU.d[0] & 0xFFFF0000u) | (uint16_t)sx;
    CPU.d[1] = (CPU.d[1] & 0xFFFF0000u) | (uint16_t)sy;

    if (wide_cull_visible(sx, sy, pad_r, pad_l, pad_t, pad_b, WIDE_MARGIN)) {
        CPU.d[7] = 0u;
        CPU.n = 0; CPU.z = 1; CPU.v = 0; CPU.c = 0;
    } else {
        CPU.d[7] = 0xFFFFFFFFu;
        CPU.n = 1; CPU.z = 0; CPU.v = 0; CPU.c = 0;
    }
    CPU.pc = ng_pop32();
}

static void fill_plane_wings(const plane_info_t *p, uint16_t cam_x, uint16_t cam_y,
                             uint16_t scb1, uint16_t scb2, uint16_t scb3, uint16_t scb4) {
    static const int k_wing_offs[8] = { -4, -3, -2, -1, 21, 22, 23, 24 };
    uint16_t scb3_val = (uint16_t)(((uint16_t)(cam_y - 0x10u) << 7) | 0x21u);
    int base_row = (int)(cam_y >> 4);

    for (int i = 0; i < 8; i++) {
        int slot, map_col;
        uint16_t scb4_val;
        wide_wing_column(cam_x, k_wing_offs[i], &slot, &map_col, &scb4_val);

        /* SCB2: unshrunk (0x0FFF) */
        ng_w16(VRAM_MOD, 1u);
        ng_w16(VRAM_ADDR, (uint16_t)(scb2 + slot));
        ng_w16(VRAM_DATA, 0x0FFFu);

        if (map_col < 0 || map_col >= (int)p->w) {
            /* Hide column cleanly when outside the map's horizontal bounds */
            ng_w16(VRAM_ADDR, (uint16_t)(scb3 + slot));
            ng_w16(VRAM_DATA, 0u);
            continue;
        }

        /* SCB1: populate visible rows (-2 .. +17) matching vertical repeat */
        uint16_t col_scb1 = (uint16_t)(scb1 + (uint16_t)(slot << 6));
        ng_w16(VRAM_MOD, 1u);
        for (int r_off = -2; r_off <= 17; r_off++) {
            int map_row = base_row + r_off;
            int row_slot = map_row & 31;
            ng_w16(VRAM_ADDR, (uint16_t)(col_scb1 + (uint16_t)(row_slot << 1)));
            if (map_row >= 0 && map_row < (int)p->h) {
                uint32_t maddr = p->ptr + 2u * ((uint32_t)map_col * (uint32_t)p->h + (uint32_t)map_row);
                uint16_t word = ng_r16(maddr);
                uint8_t pal = ng_r8(PAL_TABLE + (uint32_t)(word & 0x3FFFu) + (uint32_t)p->toff);
                uint16_t tlo, ahi;
                wide_decode_map_tile(word, pal, p->b0, p->b1, p->toff, &tlo, &ahi);
                ng_w16(VRAM_DATA, tlo);
                ng_w16(VRAM_DATA, ahi);
            } else {
                ng_w16(VRAM_DATA, 0u);
                ng_w16(VRAM_DATA, 0u);
            }
        }

        /* SCB3: Y position + repeat height (0x21, non-sticky) */
        ng_w16(VRAM_ADDR, (uint16_t)(scb3 + slot));
        ng_w16(VRAM_DATA, scb3_val);

        /* SCB4: X position */
        ng_w16(VRAM_ADDR, (uint16_t)(scb4 + slot));
        ng_w16(VRAM_DATA, scb4_val);
    }
}

static void hide_floating_diamond_in_queue(void) {
    uint16_t prev = 0;
    uint16_t cur = ng_r16(QUEUE_BASE + 2u);
    for (int step = 0; step < 256; step++) {
        if (cur == 0x0014u || cur == 0u || cur >= 0x0C60u) break;
        uint16_t nxt  = ng_r16(QUEUE_BASE + (uint32_t)cur + 2u);
        uint16_t prio = ng_r16(QUEUE_BASE + (uint32_t)cur + 0u);
        uint32_t a3   = ng_r32(QUEUE_BASE + (uint32_t)cur + 10u);
        int is_diamond = (prio == 0x6000u && a3 == 0x04B34Au) ||
                         (prio == 0x6001u && (a3 == 0x04B38Au || a3 == 0x04B394u ||
                                              a3 == 0x04B39Eu || a3 == 0x04B3A8u));
        if (is_diamond) {
            ng_w16(QUEUE_BASE + (uint32_t)prev + 2u, nxt);
        } else {
            prev = cur;
        }
        cur = nxt;
    }
}

static void hook_post_scroll(uint32_t addr, void *user) {
    (void)addr; (void)user;
    s_hud_mask = 0;
    if (radar_enabled() && radar_is_active_now()) {
        hide_floating_diamond_in_queue();
    }
    if (!widescreen_scene_wide()) return;

    uint8_t df = ng_r8(DRAW_FLAGS);
    uint32_t cam_base = (ng_r8(BUF_TOGGLE) & 1u) ? CAM_BUF_0 : CAM_BUF_1;
    uint16_t ax = ng_r16(cam_base + 0u);
    uint16_t ay = ng_r16(cam_base + 2u);
    uint16_t bx = ng_r16(cam_base + 4u);
    uint16_t by = ng_r16(cam_base + 6u);

    if ((df & 0x80u) && s_plane[0].wide) {
        fill_plane_wings(&s_plane[0], ax, ay, 0x1840u, 0x8061u, 0x8261u, 0x8461u);
    }
    if ((df & 0x40u) && s_plane[1].wide) {
        fill_plane_wings(&s_plane[1], bx, by, 0x0040u, 0x8001u, 0x8201u, 0x8401u);
    }
    ng_w16(VRAM_MOD, 1u);

    if (s_hud_on) {
        int mask = 0;
        uint16_t d1 = 0;
        for (int step = 0; step < 256; step++) {
            uint16_t nxt = ng_r16(QUEUE_BASE + (uint32_t)d1 + 2u);
            if (nxt == 0x0014u || nxt == 0u || nxt >= 0x0C60u) break;
            d1 = nxt;
            uint16_t prio = ng_r16(QUEUE_BASE + (uint32_t)d1 + 0u);
            uint32_t a3   = ng_r32(QUEUE_BASE + (uint32_t)d1 + 10u);
            int bit = 0;
            int dx = wide_hud_sprite_shift(prio, a3, &bit);
            if (dx != 0) {
                int16_t sx = (int16_t)ng_r16(QUEUE_BASE + (uint32_t)d1 + 6u);
                ng_w16(QUEUE_BASE + (uint32_t)d1 + 6u, (uint16_t)(int16_t)(sx + dx));
                mask |= bit;
            }
        }
        s_hud_mask = mask;
    }

    if (s_log && !s_logged_wide) {
        s_logged_wide = 1;
        fprintf(stderr, "[wide] active df=%02X camA=(%X,%X) camB=(%X,%X) hud=%d mask=%02X\n",
                df, ax, ay, bx, by, s_hud_on, s_hud_mask);
    }
}

int widescreen_args(int *argc, char **argv) {
    int n = 1, on = 0;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--widescreen")) { s_on = s_force = on = 1; continue; }
        if (!strcmp(argv[i], "--wide-hud")) { s_hud_on = s_hud_force = on = 1; continue; }
        if (!strcmp(argv[i], "--widescreen-log")) { s_log = on = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return on;
}

void widescreen_set(int on) {
    if (!s_force) s_on = on ? 1 : 0;
    if (!s_on) { s_logged_wide = 0; s_hud_mask = 0; }
}

int widescreen_on(void) { return s_on; }

void widescreen_hud_set(int on) {
    if (!s_hud_force) s_hud_on = on ? 1 : 0;
    if (!s_hud_on) s_hud_mask = 0;
}

int widescreen_hud_on(void) { return s_hud_on; }

int widescreen_hud_mask(void) {
    return (s_on && s_hud_on && widescreen_scene_wide()) ? s_hud_mask : 0;
}

void widescreen_init(void) {
    memset(s_plane, 0, sizeof(s_plane));
    s_logged_wide = 0;
    s_hud_mask = 0;
    if (!ng_add_code_hook(HOOK_MAP_A, hook_map_a, NULL))
        fprintf(stderr, "[wide] cannot hook $%X\n", (unsigned)HOOK_MAP_A);
    if (!ng_add_code_hook(HOOK_MAP_B, hook_map_b, NULL))
        fprintf(stderr, "[wide] cannot hook $%X\n", (unsigned)HOOK_MAP_B);
    if (!ng_add_code_hook(HOOK_CULL, hook_cull, NULL))
        fprintf(stderr, "[wide] cannot hook $%X\n", (unsigned)HOOK_CULL);
    if (!ng_add_code_hook(HOOK_POST_SCROL, hook_post_scroll, NULL))
        fprintf(stderr, "[wide] cannot hook $%X\n", (unsigned)HOOK_POST_SCROL);
}
