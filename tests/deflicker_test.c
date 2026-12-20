/*
 * deflicker_test.c — unit tests for 50% alpha shadow blending and 30 Hz VFX
 * temporal de-flickering in src/render.c, using a mock ng_video_gfx() stub.
 */
#include "render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- mock Neo Geo graphics ---- */
#define MOCK_SPR_TILES 0x5000
static uint8_t s_spr[MOCK_SPR_TILES * 256];
static uint8_t s_fix[64];
static uint8_t s_zoom_rom[65536];
static uint8_t s_zoom_x[16 * 16];

void ng_video_gfx(ng_video_gfx_t *out) {
    out->spr = s_spr;
    out->spr_mask = 0xFFFFu; /* only indices < MOCK_SPR_TILES used in tests */
    out->fix = s_fix;
    out->fix_tiles = 1;
    out->zoom_rom = s_zoom_rom;
    out->zoom_x = s_zoom_x;
}

static void init_mock_gfx(void) {
    memset(s_spr, 0, sizeof(s_spr));
    memset(s_fix, 0, sizeof(s_fix));
    memset(s_zoom_x, 1, sizeof(s_zoom_x));
    for (int z = 0; z < 256; z++)
        for (int l = 0; l < 256; l++)
            s_zoom_rom[(z << 8) | l] = (uint8_t)l;

    /* Tile 1: solid background / opaque sprite (index 1) */
    memset(s_spr + 1 * 256, 1, 256);
    /* Tile 2: solid VFX sprite (index 2) */
    memset(s_spr + 2 * 256, 2, 256);
    /* Tile 3: solid foreground sprite (index 3) */
    memset(s_spr + 3 * 256, 3, 256);
    /* Tile 0x4777: fielding shadow oval tile (index 0xF) */
    memset(s_spr + 0x4777 * 256, 0x0F, 256);
    /* Tile 0x25F1: batter shadow tile (index 0xF) */
    memset(s_spr + 0x25F1 * 256, 0x0F, 256);
    /* Tile 0x262A: ball / ball shadow tile (index 2) */
    memset(s_spr + 0x262A * 256, 2, 256);
}

static void set_spr(uint16_t *vram, int n, int x, int y, int rows, uint32_t tile, int pal) {
    vram[0x8000 + n] = 0x0FFF;                      /* full size (zx=F, zy=FF) */
    vram[0x8200 + n] = (uint16_t)(((0x200 - y) << 7) | (rows & 0x3F));
    vram[0x8400 + n] = (uint16_t)(x << 7);
    vram[(n << 6) + 0] = (uint16_t)(tile & 0xFFFF);
    vram[(n << 6) + 1] = (uint16_t)((pal << 8) | ((tile >> 12) & 0xF0));
}

static void make_base_frame(uint16_t *vram, uint32_t *pens, ng_video_frame_t *f) {
    memset(vram, 0, 0x8600 * sizeof(uint16_t));
    memset(pens, 0, 0x1000 * sizeof(uint32_t));
    pens[0xFFF] = 0xFF00C040u;          /* bright green turf backdrop */
    pens[(1 << 4) + 1] = 0xFF008020u;   /* bg green */
    pens[(0xCA << 4) + 2] = 0xFFFF0000u;/* VFX red */
    pens[(0xC0 << 4) + 2] = 0xFFFFFFFFu;/* white ball */
    pens[(0xBF << 4) + 2] = 0xFF040404u;/* black ball shadow */
    pens[(0xA2 << 4) + 15] = 0xFF040404u;/* black fielder shadow */
    pens[(0x8D << 4) + 15] = 0xFF040404u;/* black batter shadow */
    pens[(2 << 4) + 3] = 0xFF0000FFu;   /* fg blue */
    f->vram = vram;
    f->pens = pens;
    f->anim = 0;
    f->show_video = 1;
    f->show_sprites = 1;
    f->show_fix = 0;
}

static int approx_blend50(uint32_t got, uint32_t dst, uint32_t src) {
    uint32_t exp = ((dst & src) + (((dst ^ src) & 0x00FEFEFEu) >> 1)) | 0xFF000000u;
    return got == exp;
}

static int g_fails;
static void check(int cond, const char *msg) {
    if (!cond) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; }
}

int widescreen_on(void) { return 0; }

int main(void) {
    init_mock_gfx();
    render_init(1);

    static uint16_t vram[0x8600];
    static uint32_t pens[0x1000];
    static uint32_t out[320 * 224];
    static uint32_t out2[320 * 224];
    ng_video_frame_t f;
    render_opts_t opt_off = { 1, RENDER_SHRINK_ORIGINAL, 0, 0, 0, 0 };
    render_opts_t opt_on  = { 1, RENDER_SHRINK_ORIGINAL, 0, 1, 0, 0 };

    /* 1. Verified shadow tiles render at 50% alpha with deflicker=1, solid black with deflicker=0. */
    render_deflicker_reset();
    make_base_frame(vram, pens, &f);
    set_spr(vram, 1, 20, 40, 1, 0x4777, 0xA2);   /* fielder shadow over green turf */
    set_spr(vram, 2, 50, 40, 1, 0x25F1, 0x8D);   /* batter shadow over green turf */
    set_spr(vram, 3, 80, 40, 1, 0x262A, 0xBF);   /* ball shadow over green turf */
    set_spr(vram, 4, 110, 40, 1, 0x262A, 0xC0);  /* actual white ball -> stays opaque! */
    set_spr(vram, 5, 140, 40, 1, 0x0001, 0x01);  /* solid bg sprite -> stays opaque! */

    render_frame(&f, &opt_off, out, 320);
    check(out[(40 - 16) * 320 + 20] == 0xFF040404u, "deflicker=0 fielder shadow stays solid black");
    check(out[(40 - 16) * 320 + 50] == 0xFF040404u, "deflicker=0 batter shadow stays solid black");
    check(out[(40 - 16) * 320 + 80] == 0xFF040404u, "deflicker=0 ball shadow stays solid black");

    render_deflicker_push(&f);
    render_frame(&f, &opt_on, out, 320);
    check(approx_blend50(out[(40 - 16) * 320 + 20], 0xFF00C040u, 0xFF040404u), "fielder shadow 0x4777 blends at 50%");
    check(approx_blend50(out[(40 - 16) * 320 + 50], 0xFF00C040u, 0xFF040404u), "batter shadow 0x25F1 blends at 50%");
    check(approx_blend50(out[(40 - 16) * 320 + 80], 0xFF00C040u, 0xFF040404u), "ball shadow 0x262A/BF blends at 50%");
    check(out[(40 - 16) * 320 + 110] == 0xFFFFFFFFu, "white ball 0x262A/C0 stays opaque");
    check(out[(40 - 16) * 320 + 140] == 0xFF008020u, "solid bg sprite stays opaque");

    /* 2. Bright palette reuse on a shadow tile range stays opaque (safety guard). */
    render_deflicker_reset();
    make_base_frame(vram, pens, &f);
    pens[(0x8D << 4) + 15] = 0xFFFF8000u; /* bright orange */
    set_spr(vram, 1, 20, 40, 1, 0x25F1, 0x8D);
    render_frame(&f, &opt_on, out, 320);
    check(out[(40 - 16) * 320 + 20] == 0xFFFF8000u, "bright palette on shadow tile stays opaque");

    /* 3. 30 Hz alternating VFX sprite (double-buffered banks 129 vs 255) blends on BOTH ON and OFF frames
     *    and preserves Z-order (above bg, below fg). */
    render_deflicker_reset();
    for (int t = 0; t < 6; t++) {
        int bank = (t & 1) ? 255 : 129;
        make_base_frame(vram, pens, &f);
        /* 8 persistent anchors so scene-cut guard sees a continuous scene */
        for (int a = 0; a < 8; a++)
            set_spr(vram, bank + a, 10 + a * 24, 100, 1, 1, 1);
        /* fg overlaps the VFX at x=60, y=50 (right half only: x=68..75) */
        if (t & 1) set_spr(vram, bank + 10, 60, 50, 1, 2, 0xCA); /* 30 Hz VFX ON odd frames */
        set_spr(vram, bank + 12, 68, 50, 1, 3, 2);              /* fg blue overlaps right half */

        render_deflicker_push(&f);
        render_frame(&f, &opt_on, t == 4 ? out : out2, 320);
        if (t == 5) {
            /* t=4 was OFF (ghost), t=5 was ON (live alpha) */
            check(approx_blend50(out[(50 - 16) * 320 + 62], 0xFF00C040u, 0xFFFF0000u),
                  "30 Hz VFX OFF frame (bank-swapped) renders at 50% alpha");
            check(approx_blend50(out2[(50 - 16) * 320 + 62], 0xFF00C040u, 0xFFFF0000u),
                  "30 Hz VFX ON frame (bank-swapped) renders at 50% alpha");
            check(out[(50 - 16) * 320 + 70] == 0xFF0000FFu,
                  "30 Hz VFX OFF frame stays BEHIND foreground sprite");
            check(out2[(50 - 16) * 320 + 70] == 0xFF0000FFu,
                  "30 Hz VFX ON frame stays BEHIND foreground sprite");
        }
    }

    /* 4. 15 Hz blinking sprite (2 ON, 2 OFF) must NOT be treated as 30 Hz transparency. */
    render_deflicker_reset();
    for (int t = 0; t < 8; t++) {
        make_base_frame(vram, pens, &f);
        for (int a = 0; a < 8; a++)
            set_spr(vram, 10 + a, 10 + a * 24, 100, 1, 1, 1);
        if ((t / 2) & 1) set_spr(vram, 20, 60, 50, 1, 2, 0xCA);
        render_deflicker_push(&f);
        render_frame(&f, &opt_on, out, 320);
        if (t == 6) /* ON frame following ON (2-frame hold) */
            check(out[(50 - 16) * 320 + 62] == 0xFFFF0000u, "15 Hz blink stays opaque on ON frame");
        if (t == 4) /* OFF frame following ON, absent in t-2 */
            check(out[(50 - 16) * 320 + 62] == 0xFF00C040u, "15 Hz blink is NOT ghosted on OFF frame");
    }

    /* 5. Scene cut suppresses ghost carry-over. */
    render_deflicker_reset();
    for (int t = 0; t < 4; t++) {
        make_base_frame(vram, pens, &f);
        for (int a = 0; a < 10; a++)
            set_spr(vram, 10 + a, 10 + a * 24, 100, 1, 1, 1);
        if (t & 1) set_spr(vram, 25, 60, 50, 1, 2, 0xCA);
        render_deflicker_push(&f);
    }
    /* Sudden cut: completely different scene */
    make_base_frame(vram, pens, &f);
    pens[0xFFF] = 0xFF102030u;
    for (int a = 0; a < 10; a++)
        set_spr(vram, 100 + a, 5 + a * 28, 180, 2, 3, 2);
    render_deflicker_push(&f);
    render_frame(&f, &opt_on, out, 320);
    check(out[(50 - 16) * 320 + 62] == 0xFF102030u, "scene cut suppresses ghost carry-over");

    render_shutdown();
    if (g_fails) { fprintf(stderr, "%d deflicker test(s) failed\n", g_fails); return 1; }
    printf("ok: deflicker and shadow alpha tests passed\n");
    return 0;
}
