/*
 * render.c — the Neo Geo picture from a whole frame's state (see render.h).
 *
 * The rules are the LSPC's, as in neogeorecomp's scanline renderer: 381
 * sprites, later ones over earlier ones, at most 96 on a line (counted
 * before the off-screen test); a sticky sprite continues the previous one
 * (same Y, height and vertical shrink, X advanced by its width); Y and X
 * wrap at 512; heights over 32 repeat the shrunk sprite down the screen.
 * The fix layer goes over the sprites; colour $FFF is the backdrop.
 *
 * Each output row belongs to one game line (row / scale), so the per-line
 * sprite limit applies as on the hardware. The rows are split into bands,
 * one per worker thread, each drawing every sprite clipped to its band.
 *
 * CRT: each game line's rows are lit like a beam crossing it, brightest in
 * the middle, and a bright line's beam is wider (so dark lines show more
 * gap); a 1-2-1 blur along the row softens pixel edges. Done per band, on
 * the same threads.
 */
#include "render.h"
#include "widescreen.h"
#include "widescreen_logic.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#define W 320
#define H 224
#define FIRST_LINE 16
#define MAX_BANDS 16
#define MAX_SPR 762

typedef struct {
    int x, y, rows, zy, zx, n;       /* as in VRAM, chains resolved */
    int moved;                       /* placed by render_geom_t instead: */
    float xf, yf, wf, hf;
    const ng_video_frame_t *frame;   /* s.f or ring-buffer frame for ghost sprites */
    uint8_t alpha;                   /* 0 = opaque, 1 = 50% alpha */
    uint8_t ghost;                   /* 1 = carried over from prev frame (no 96/line cost) */
    uint8_t shadow_check;            /* 1 = blend verified shadow tiles at 50% alpha */
} sprite_t;

typedef struct {
    int head, len, rows, y, zy, vis;
    int x[381];
    int zx[381];
    uint32_t tile0;
    uint8_t pal;
} df_chain_t;

typedef struct { int cost, a, b; } df_pair_t;

static int df_wrapd(int d) { d &= 0x1FF; return d >= 256 ? d - 512 : d; }
static int df_by_cost(const void *pa, const void *pb) {
    const df_pair_t *x = pa, *y = pb;
    if (x->cost != y->cost) return x->cost - y->cost;
    return x->a != y->a ? x->a - y->a : x->b - y->b;
}

static inline uint32_t blend50(uint32_t dst, uint32_t src) {
    return ((dst & src) + (((dst ^ src) & 0x00FEFEFEu) >> 1)) | 0xFF000000u;
}

/* Verified solid-black shadow sprite tiles (all drawn pixels index F / #040404)
 * plus ball shadow (0262A..0262D with palette BF; C0 is the ball, CA..CF trail). */
static inline int is_shadow_tile(uint32_t code, int pal, uint32_t col) {
    int match = 0;
    if (code == 0x04777u && pal == 0xA2) match = 1;
    else if (code >= 0x0262Au && code <= 0x0262Du && pal == 0xBF) match = 1;
    else if ((code >= 0x025B0u && code <= 0x025BAu) ||
             (code >= 0x025D9u && code <= 0x025FCu) ||
             (code >= 0x0275Au && code <= 0x02777u)) match = 1;
    if (!match) return 0;
    /* Guard against unexpected bright palette reuse */
    return ((col >> 16) & 255) <= 16 && ((col >> 8) & 255) <= 16 && (col & 255) <= 16;
}

static struct {
    uint16_t vram[4][0x8600];
    uint32_t pens[4][0x1000];
    ng_video_frame_t frame[4];
    df_chain_t chains[4][381];
    int nchains[4];
    uint8_t flicker_on[4][381];      /* 1 = confirmed ON-phase 30 Hz chain */
    int16_t vel_x[4][381];           /* 2-frame displacement (cur - prev2) */
    int16_t vel_y[4][381];
    uint8_t cut[4];                  /* 1 = scene cut at this frame */
    int head, count;
} df;

static struct {
    const ng_video_frame_t *f;
    ng_video_gfx_t gfx;
    sprite_t spr[MAX_SPR];
    int nspr;
    int scale, shrink, crt, pitch, deflicker;
    int wide, gw, margin, max_line_spr, wide_hud_mask;
    /* CRT: [row in the game line][brightness / 16] -> gain * 256 */
    uint16_t beam[RENDER_MAX_SCALE][17];
    int beam_scale;
    uint32_t *out;
    /* true shrink: source pixel for each output column of a strip w = zx + 1 wide */
    uint8_t colmap[16][16 * RENDER_MAX_SCALE];
    int colmap_scale;
    /* a moved sprite: source pixel for each of w output columns, w = 1 .. 16 * scale */
    uint8_t colmap_w[16 * RENDER_MAX_SCALE + 1][16 * RENDER_MAX_SCALE];
    int colmap_w_ready;
} s;

static SDL_Thread *s_threads[8];
static int s_nthreads;
static SDL_Semaphore *s_go, *s_done;
static SDL_AtomicInt s_next_band, s_quit;
static int s_nbands;

/* ---- one band of output rows ---- */

static int on_line(int scanline, int y, int rows) {
    if (rows > 0x20) rows = 0x20;
    int max_y = (y + rows * 16 - 1) & 0x1FF;
    if (max_y >= y) return scanline >= y && scanline <= max_y;
    return scanline >= y || scanline <= max_y;
}

/* The tile (0-31) and row in it for a sprite line, shrunk as the hardware
 * does (sub < 0) or truly scaled (sub: the output row's centre, 0-1). */
static void source_line(const sprite_t *sp, int sprite_line, float sub, int *tile, int *row) {
    int invert = sprite_line & 0x100;
    int zy = sp->zy;
    if (sub < 0) {
        int zl = sprite_line & 0xFF;
        if (invert) zl ^= 0xFF;
        if (sp->rows > 0x20) {
            zl %= (zy + 1) << 1;
            if (zl > zy) { zl = ((zy + 1) << 1) - 1 - zl; invert = !invert; }
        }
        int yt = s.gfx.zoom_rom[(zy << 8) | zl];
        *tile = yt >> 4; *row = yt & 0x0F;
    } else {
        float zf = (float)(sprite_line & 0xFF) + sub;
        if (invert) zf = 256.0f - zf;
        if (sp->rows > 0x20) {
            float period = (float)((zy + 1) << 1);
            zf = SDL_fmodf(zf, period);
            if (zf >= (float)(zy + 1)) { zf = period - zf; invert = !invert; }
        }
        int line = zf < (float)(zy + 1) ? (int)(zf * 256.0f / (float)(zy + 1)) : 255;
        if (line > 255) line = 255;
        *tile = line >> 4; *row = line & 0x0F;
    }
    if (invert) { *row ^= 0x0F; *tile ^= 0x1F; }
}

static void draw_fix_lines(const ng_video_frame_t *f, int g0, int g1);
static void crt_lines(int g0, int g1);

/* The same for a moved sprite: its height step is h (zy + 1, fractional) */
static void source_line_f(const sprite_t *sp, int sprite_line, float sub, int *tile, int *row) {
    if (s.shrink == RENDER_SHRINK_ORIGINAL) { source_line(sp, sprite_line, -1.0f, tile, row); return; }
    int invert = sprite_line & 0x100;
    float h = sp->hf;
    float zf = (float)(sprite_line & 0xFF) + sub;
    if (invert) zf = 256.0f - zf;
    if (sp->rows > 0x20) {
        zf = SDL_fmodf(zf, 2.0f * h);
        if (zf >= h) { zf = 2.0f * h - zf; invert = !invert; }
    }
    int line = zf < h ? (int)(zf * 256.0f / h) : 255;
    if (line > 255) line = 255;
    if (line < 0) line = 0;
    *tile = line >> 4; *row = line & 0x0F;
    if (invert) { *row ^= 0x0F; *tile ^= 0x1F; }
}

/* One output row R of a moved sprite (anywhere on the row: fractional x, y, width). */
static void draw_moved_row(const sprite_t *sp, int R) {
    const ng_video_frame_t *f = sp->frame;
    const uint16_t *vram = f->vram;
    const int scale = s.scale, ow = s.gw * scale, wrap = 512 * scale, moff = s.margin * scale;
    float t = ((float)R + 0.5f) / (float)scale + (float)FIRST_LINE - sp->yf;
    t = SDL_fmodf(t, 512.0f);
    if (t < 0) t += 512.0f;
    int sprite_line = (int)t;
    int rows = sp->rows > 0x20 ? 0x20 : sp->rows;
    if (sprite_line >= rows * 16) return;
    int tile, trow;
    source_line_f(sp, sprite_line, t - (float)sprite_line, &tile, &trow);
    uint32_t tm = (uint32_t)(sp->n << 6) | (uint32_t)(tile << 1);
    uint16_t attr = vram[tm + 1];
    uint32_t code = vram[tm] | (((uint32_t)attr << 12) & 0xF0000u);
    if (attr & 0x0008) code = (code & ~7u) | (f->anim & 7);
    else if (attr & 0x0004) code = (code & ~3u) | (f->anim & 3);
    code &= s.gfx.spr_mask;
    if (attr & 0x0002) trow ^= 0x0F;
    const uint8_t *gfx = s.gfx.spr + ((size_t)code << 8) + (trow << 4);
    int pal_idx = attr >> 8;
    const uint32_t *pal = f->pens + (pal_idx << 4);
    int hflip = attr & 1;
    uint32_t *d = s.out + (size_t)R * s.pitch;
    int X = (int)SDL_floorf(sp->xf * (float)scale + 0.5f) + moff;
    X %= wrap;
    if (X < 0) X += wrap;
    if (s.shrink == RENDER_SHRINK_ORIGINAL) {
        const uint8_t *zx = s.gfx.zoom_x + sp->zx * 16;
        for (int i = 0; i < 16; i++) {
            if (!zx[i]) continue;
            int c = hflip ? gfx[15 - i] : gfx[i];
            if (c) {
                uint32_t col = pal[c];
                int use_alpha = sp->alpha || (sp->shadow_check && is_shadow_tile(code, pal_idx, col));
                for (int k = 0; k < scale; k++, X++) {
                    if (X >= wrap) X -= wrap;
                    if (X < ow) d[X] = use_alpha ? blend50(d[X], col) : col;
                }
            } else {
                X += scale;
                if (X >= wrap) X %= wrap;
            }
        }
        return;
    }
    int X1 = (int)SDL_floorf((sp->xf + sp->wf) * (float)scale + 0.5f);
    int wcols = X1 - (int)SDL_floorf(sp->xf * (float)scale + 0.5f);
    if (wcols < 1) return;
    if (wcols > 16 * scale) wcols = 16 * scale;
    const uint8_t *cm = s.colmap_w[wcols];
    for (int c = 0; c < wcols; c++, X++) {
        if (X >= wrap) X -= wrap;
        if (X >= ow) continue;
        int i = cm[c];
        int v = hflip ? gfx[15 - i] : gfx[i];
        if (v) {
            uint32_t col = pal[v];
            int use_alpha = sp->alpha || (sp->shadow_check && is_shadow_tile(code, pal_idx, col));
            d[X] = use_alpha ? blend50(d[X], col) : col;
        }
    }
}

/* game lines g0 to g1 - 1 */
static void draw_lines(int g0, int g1) {
    const int scale = s.scale, pitch = s.pitch;
    const ng_video_frame_t *f = s.f;
    uint32_t backdrop = f->show_video ? f->pens[0xFFF] : 0xFF000000u;
    const int ow = s.gw * scale;
    const int moff = s.margin * scale;
    const int max_line = s.max_line_spr;
    const int wrap_px = 512;

    for (int r = g0 * scale; r < g1 * scale; r++) {
        uint32_t *row = s.out + (size_t)r * pitch;
        for (int i = 0; i < ow; i++) row[i] = backdrop;
    }
    if (!f->show_video) return;

    if (f->show_sprites) {
        uint8_t count[H];
        memset(count, 0, sizeof(count));
        const uint8_t *zxrom = s.gfx.zoom_x;
        for (int k = 0; k < s.nspr; k++) {
            const sprite_t *sp = &s.spr[k];
            const ng_video_frame_t *sf = sp->frame;
            const uint16_t *vram = sf->vram;
            int offscreen = (s.wide == 1) ? (sp->x >= 373 && sp->x <= 443) : (sp->x >= 0x140 && sp->x <= 0x1F0);
            for (int gl = g0; gl < g1; gl++) {
                int scanline = gl + FIRST_LINE;
                if (sp->moved) {
                    /* counted at its nearest whole line; drawn row by row where it is */
                    int counted = on_line(scanline, sp->y, sp->rows);
                    if (!sp->ghost) {
                        if (counted && count[gl] >= max_line) continue;
                        if (counted) count[gl]++;
                        else if (count[gl] >= max_line) continue;
                    }
                    if (offscreen) continue;
                    for (int sub = 0; sub < scale; sub++) draw_moved_row(sp, gl * scale + sub);
                    continue;
                }
                if (!on_line(scanline, sp->y, sp->rows)) continue;
                if (!sp->ghost) {
                    if (count[gl] >= max_line) continue;
                    count[gl]++;
                }
                if (offscreen) continue;
                int sprite_line = (scanline - sp->y) & 0x1FF;
                /* the original shrink draws the game line as blocks; the true one moves through it */
                int subs = s.shrink == RENDER_SHRINK_ORIGINAL ? 1 : scale;
                for (int sub = 0; sub < subs; sub++) {
                    int tile, trow;
                    source_line(sp, sprite_line, s.shrink == RENDER_SHRINK_ORIGINAL ? -1.0f : ((float)sub + 0.5f) / (float)scale,
                                &tile, &trow);
                    uint32_t tm = (uint32_t)(sp->n << 6) | (uint32_t)(tile << 1);
                    uint16_t attr = vram[tm + 1];
                    uint32_t code = vram[tm] | (((uint32_t)attr << 12) & 0xF0000u);
                    if (attr & 0x0008) code = (code & ~7u) | (sf->anim & 7);
                    else if (attr & 0x0004) code = (code & ~3u) | (sf->anim & 3);
                    code &= s.gfx.spr_mask;
                    if (attr & 0x0002) trow ^= 0x0F;
                    const uint8_t *gfx = s.gfx.spr + ((size_t)code << 8) + (trow << 4);
                    int pal_idx = attr >> 8;
                    const uint32_t *pal = sf->pens + (pal_idx << 4);
                    int hflip = attr & 1;

                    if (s.shrink == RENDER_SHRINK_ORIGINAL) {
                        /* each kept pixel as a scale x scale block */
                        const uint8_t *zx = zxrom + sp->zx * 16;
                        int px = (sp->x + s.margin) & 0x1FF;
                        for (int i = 0; i < 16; i++) {
                            if (!zx[i]) continue;
                            int c = hflip ? gfx[15 - i] : gfx[i];
                            if (c && px < s.gw) {
                                uint32_t col = pal[c];
                                int use_alpha = sp->alpha || (sp->shadow_check && is_shadow_tile(code, pal_idx, col));
                                for (int yy = 0; yy < scale; yy++) {
                                    uint32_t *d = s.out + (size_t)(gl * scale + yy) * pitch + px * scale;
                                    if (use_alpha) {
                                        for (int xx = 0; xx < scale; xx++) d[xx] = blend50(d[xx], col);
                                    } else {
                                        for (int xx = 0; xx < scale; xx++) d[xx] = col;
                                    }
                                }
                            }
                            px = (px + 1) & 0x1FF;
                        }
                    } else {
                        uint32_t *d = s.out + (size_t)(gl * scale + sub) * pitch;
                        const uint8_t *cm = s.colmap[sp->zx];
                        int wcols = (sp->zx + 1) * scale, wrap = wrap_px * scale;
                        int X = sp->x * scale + moff;
                        if (X >= wrap) X -= wrap;
                        for (int c = 0; c < wcols; c++, X++) {
                            if (X >= wrap) X -= wrap;
                            if (X >= ow) continue;
                            int i = cm[c];
                            int v = hflip ? gfx[15 - i] : gfx[i];
                            if (v) {
                                uint32_t col = pal[v];
                                int use_alpha = sp->alpha || (sp->shadow_check && is_shadow_tile(code, pal_idx, col));
                                d[X] = use_alpha ? blend50(d[X], col) : col;
                            }
                        }
                    }
                }
            }
        }
    }

    if (f->show_fix) {
        draw_fix_lines(f, g0, g1);
    }
    if (s.crt) crt_lines(g0, g1);
}

static void draw_fix_lines(const ng_video_frame_t *f, int g0, int g1) {
    const int scale = s.scale, pitch = s.pitch;
    const uint16_t *vram = f->vram;
    {
        const uint8_t *gfx = s.gfx.fix;
        for (int gl = g0; gl < g1; gl++) {
            int scanline = gl + FIRST_LINE, map_row = scanline >> 3, y = scanline & 7;
            for (int col = 0; col < 40; col++) {
                uint16_t e = vram[0x7000 + (col << 5) + map_row];
                uint32_t code = e & 0x0FFF;
                if (code >= s.gfx.fix_tiles) continue;
                const uint8_t *px = gfx + code * 64 + y * 8;
                const uint32_t *pal = f->pens + ((e >> 12) << 4);
                if (s.wide == 1 && (col == 0 || col == 39)) {
                    int mask = 1;
                    for (int i = 0; i < 8; i++)
                        if (!px[i] || (pal[px[i]] & 0x00F0F0F0u) != 0u) { mask = 0; break; }
                    if (mask) continue;
                }
                int hud_dx = (s.wide == 1 && s.wide_hud_mask)
                    ? wide_hud_fix_shift(col, map_row, s.wide_hud_mask) : 0;
                for (int i = 0; i < 8; i++) {
                    if (!px[i]) continue;
                    int px_x = col * 8 + i + s.margin + hud_dx;
                    if (px_x < 0 || px_x >= s.gw) continue;
                    uint32_t c = pal[px[i]];
                    for (int yy = 0; yy < scale; yy++) {
                        uint32_t *d = s.out + (size_t)(gl * scale + yy) * pitch + px_x * scale;
                        for (int xx = 0; xx < scale; xx++) d[xx] = c;
                    }
                }
            }
        }
    }
}

/* ---- CRT ---- */

static void make_beam(int scale) {
    for (int r = 0; r < scale; r++) {
        float d = ((float)r + 0.5f) / (float)scale - 0.5f;          /* -0.5 .. 0.5 across the line */
        for (int l = 0; l <= 16; l++) {
            float sigma = 0.28f + 0.22f * (float)l / 16.0f;          /* wider when bright */
            float w = SDL_expf(-(d * d) / (2.0f * sigma * sigma));
            s.beam[r][l] = (uint16_t)(w * 1.18f * 256.0f);
        }
    }
    s.beam_scale = scale;
}

static void crt_lines(int g0, int g1) {
    const int scale = s.scale, ow = s.gw * scale;
    uint32_t tmp[RENDER_W_WIDE * RENDER_MAX_SCALE + 2];
    for (int r = g0 * scale; r < g1 * scale; r++) {
        uint32_t *row = s.out + (size_t)r * s.pitch;
        const uint16_t *beam = s.beam[r % scale];
        memcpy(tmp + 1, row, (size_t)ow * 4);
        tmp[0] = tmp[1]; tmp[ow + 1] = tmp[ow];
        for (int x = 0; x < ow; x++) {
            uint32_t a = tmp[x], b = tmp[x + 1], c = tmp[x + 2];
            int rr = (int)(((a >> 16) & 255) + 2 * ((b >> 16) & 255) + ((c >> 16) & 255)) >> 2;
            int gg = (int)(((a >> 8) & 255) + 2 * ((b >> 8) & 255) + ((c >> 8) & 255)) >> 2;
            int bb = (int)((a & 255) + 2 * (b & 255) + (c & 255)) >> 2;
            int luma = (rr * 77 + gg * 150 + bb * 29) >> 8;                 /* 0-255 */
            int g = beam[(luma + 8) >> 4];
            rr = (rr * g) >> 8; gg = (gg * g) >> 8; bb = (bb * g) >> 8;
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bb > 255) bb = 255;
            row[x] = 0xFF000000u | (uint32_t)rr << 16 | (uint32_t)gg << 8 | (uint32_t)bb;
        }
    }
}

/* ---- Scale2x ---- */

void render_scale2x(const uint32_t *src, int w, int h, int sp, uint32_t *dst, int dp) {
    for (int y = 0; y < h; y++) {
        const uint32_t *up = src + (size_t)(y > 0 ? y - 1 : y) * sp;
        const uint32_t *mid = src + (size_t)y * sp;
        const uint32_t *dn = src + (size_t)(y < h - 1 ? y + 1 : y) * sp;
        uint32_t *o0 = dst + (size_t)(2 * y) * dp, *o1 = o0 + dp;
        for (int x = 0; x < w; x++) {
            uint32_t b = up[x], d = mid[x > 0 ? x - 1 : x], e = mid[x], f = mid[x < w - 1 ? x + 1 : x], hh = dn[x];
            if (b != hh && d != f) {
                o0[2 * x]     = d == b ? d : e;
                o0[2 * x + 1] = b == f ? f : e;
                o1[2 * x]     = d == hh ? d : e;
                o1[2 * x + 1] = hh == f ? f : e;
            } else {
                o0[2 * x] = o0[2 * x + 1] = o1[2 * x] = o1[2 * x + 1] = e;
            }
        }
    }
}

/* ---- the frame ---- */

static void fb_lines(int g0, int g1);
static void (*s_job)(int g0, int g1);

static void work(void) {
    for (;;) {
        int b = SDL_AddAtomicInt(&s_next_band, 1);
        if (b >= s_nbands) return;
        s_job(b * H / s_nbands, (b + 1) * H / s_nbands);
    }
}

static int SDLCALL worker(void *unused) {
    (void)unused;
    for (;;) {
        SDL_WaitSemaphore(s_go);
        if (SDL_GetAtomicInt(&s_quit)) return 0;
        work();
        SDL_SignalSemaphore(s_done);
    }
}

void render_init(int threads) {
    if (threads <= 0) threads = SDL_GetNumLogicalCPUCores();
    if (threads > 8) threads = 8;
    s_go = SDL_CreateSemaphore(0);
    s_done = SDL_CreateSemaphore(0);
    s_nthreads = 0;
    for (int i = 0; i < threads - 1; i++) {           /* the caller is one of them */
        s_threads[i] = SDL_CreateThread(worker, "render", NULL);
        if (s_threads[i]) s_nthreads++;
    }
}

void render_shutdown(void) {
    SDL_SetAtomicInt(&s_quit, 1);
    for (int i = 0; i < s_nthreads; i++) SDL_SignalSemaphore(s_go);
    for (int i = 0; i < s_nthreads; i++) SDL_WaitThread(s_threads[i], NULL);
    s_nthreads = 0;
    SDL_DestroySemaphore(s_go);
    SDL_DestroySemaphore(s_done);
}

static void make_colmap(int scale) {
    for (int zx = 0; zx < 16; zx++) {
        int w = (zx + 1) * scale;
        for (int c = 0; c < w; c++) s.colmap[zx][c] = (uint8_t)(((2 * c + 1) * 16) / (2 * w));
    }
    s.colmap_scale = scale;
}

static void make_colmap_w(int scale) {
    for (int w = 1; w <= 16 * scale; w++)
        for (int c = 0; c < w; c++) s.colmap_w[w][c] = (uint8_t)(((2 * c + 1) * 16) / (2 * w));
    s.colmap_w_ready = scale;
}

/* ---- 30 Hz VFX de-flickering ring buffer ---- */

static int df_parse_chains(const uint16_t *v, df_chain_t *out) {
    int nch = 0;
    for (int n = 0; n < 381; n++) {
        uint16_t ctl = v[0x8200 + n], zoom = v[0x8000 + n];
        df_chain_t *c;
        if (!(ctl & 0x40) || nch == 0) {
            c = &out[nch++];
            c->head = n; c->len = 0; c->rows = ctl & 0x3F; c->y = 0x200 - (ctl >> 7);
            c->zy = zoom & 0xFF; c->vis = 0;
            uint16_t attr = v[(n << 6) + 1];
            c->tile0 = v[n << 6] | (((uint32_t)attr << 12) & 0xF0000u);
            c->pal = (uint8_t)(attr >> 8);
            c->x[0] = v[0x8400 + n] >> 7;
        } else {
            c = &out[nch - 1];
            c->x[c->len] = (c->x[c->len - 1] + c->zx[c->len - 1] + 1) & 0x1FF;
        }
        c->zx[c->len] = (zoom >> 8) & 0x0F;
        int x = c->x[c->len];
        c->len++;
        int off = widescreen_on() ? (x >= 373 && x <= 443) : (x >= 0x140 && x <= 0x1F0);
        if (c->rows && !c->vis && !off) {
            int h = (c->rows > 0x20 ? 0x20 : c->rows) * 16;
            if (((16 - c->y) & 0x1FF) < h || ((c->y - 16) & 0x1FF) < 224) c->vis = 1;
        }
    }
    return nch;
}

/* Greedy nearest 1-to-1 chain match on (len, rows, pal) within max_d each way. */
static void df_match(const df_chain_t *A, int na, const df_chain_t *B, int nb,
                     int max_d, int only_unmatched_a, const int *skip_a,
                     int only_unmatched_b, const int *skip_b,
                     int *a_to_b, int *b_to_a) {
    static df_pair_t pairs[381 * 381];
    for (int i = 0; i < na; i++) a_to_b[i] = -1;
    for (int j = 0; j < nb; j++) b_to_a[j] = -1;
    int np = 0;
    for (int i = 0; i < na; i++) {
        if (!A[i].rows || (only_unmatched_a && skip_a[i] >= 0)) continue;
        for (int j = 0; j < nb; j++) {
            if (!B[j].rows || (only_unmatched_b && skip_b[j] >= 0)) continue;
            if (A[i].len != B[j].len || A[i].rows != B[j].rows || A[i].pal != B[j].pal) continue;
            int dx = abs(df_wrapd(B[j].x[0] - A[i].x[0]));
            int dy = abs(df_wrapd(B[j].y - A[i].y));
            if (dx > max_d || dy > max_d) continue;
            df_pair_t *q = &pairs[np++];
            q->a = i; q->b = j;
            q->cost = 4 * (dx + dy) + (A[i].tile0 != B[j].tile0 ? 8 : 0) + (A[i].head != B[j].head ? 2 : 0);
        }
    }
    qsort(pairs, (size_t)np, sizeof(df_pair_t), df_by_cost);
    for (int k = 0; k < np; k++) {
        const df_pair_t *q = &pairs[k];
        if (a_to_b[q->a] >= 0 || b_to_a[q->b] >= 0) continue;
        a_to_b[q->a] = q->b;
        b_to_a[q->b] = q->a;
    }
}

/* Match persistent chains ignoring palette (for Z-order anchoring). */
static void df_match_any(const df_chain_t *A, int na, const df_chain_t *B, int nb,
                         int max_d, int *a_to_b, int *b_to_a) {
    static df_pair_t pairs[381 * 381];
    for (int i = 0; i < na; i++) a_to_b[i] = -1;
    for (int j = 0; j < nb; j++) b_to_a[j] = -1;
    int np = 0;
    for (int i = 0; i < na; i++) {
        if (!A[i].rows) continue;
        for (int j = 0; j < nb; j++) {
            if (!B[j].rows) continue;
            if (A[i].len != B[j].len || A[i].rows != B[j].rows) continue;
            int dx = abs(df_wrapd(B[j].x[0] - A[i].x[0]));
            int dy = abs(df_wrapd(B[j].y - A[i].y));
            if (dx > max_d || dy > max_d) continue;
            df_pair_t *q = &pairs[np++];
            q->a = i; q->b = j;
            q->cost = 4 * (dx + dy) + (A[i].pal != B[j].pal ? 16 : 0) +
                      (A[i].tile0 != B[j].tile0 ? 8 : 0) + (A[i].head != B[j].head ? 2 : 0);
        }
    }
    qsort(pairs, (size_t)np, sizeof(df_pair_t), df_by_cost);
    for (int k = 0; k < np; k++) {
        const df_pair_t *q = &pairs[k];
        if (a_to_b[q->a] >= 0 || b_to_a[q->b] >= 0) continue;
        a_to_b[q->a] = q->b;
        b_to_a[q->b] = q->a;
    }
}

void render_deflicker_reset(void) {
    df.head = 0;
    df.count = 0;
    memset(df.flicker_on, 0, sizeof(df.flicker_on));
    memset(df.vel_x, 0, sizeof(df.vel_x));
    memset(df.vel_y, 0, sizeof(df.vel_y));
    memset(df.cut, 0, sizeof(df.cut));
}

void render_deflicker_push(const ng_video_frame_t *f) {
    int cur = df.count ? ((df.head + 1) & 3) : 0;
    memcpy(df.vram[cur], f->vram, sizeof(df.vram[cur]));
    memcpy(df.pens[cur], f->pens, sizeof(df.pens[cur]));
    df.frame[cur] = *f;
    df.frame[cur].vram = df.vram[cur];
    df.frame[cur].pens = df.pens[cur];
    df.nchains[cur] = df_parse_chains(df.vram[cur], df.chains[cur]);
    memset(df.flicker_on[cur], 0, sizeof(df.flicker_on[cur]));
    memset(df.vel_x[cur], 0, sizeof(df.vel_x[cur]));
    memset(df.vel_y[cur], 0, sizeof(df.vel_y[cur]));
    df.cut[cur] = 0;
    df.head = cur;
    if (df.count < 4) df.count++;

    if (!f->show_video || !f->show_sprites) { df.cut[cur] = 1; return; }
    if (df.count < 2) return;

    int prev1 = (cur + 3) & 3;
    int nc = df.nchains[cur], n1 = df.nchains[prev1];
    static int c2p1[381], p12c[381], c2p2[381], p22c[381];
    df_match(df.chains[cur], nc, df.chains[prev1], n1, 32, 0, NULL, 0, NULL, c2p1, p12c);

    int vis_cur = 0, vis_matched = 0;
    for (int i = 0; i < nc; i++) {
        if (df.chains[cur][i].rows && df.chains[cur][i].vis) {
            vis_cur++;
            if (c2p1[i] >= 0) vis_matched++;
        }
    }
    if (!df.frame[prev1].show_video || !df.frame[prev1].show_sprites ||
        (vis_cur >= 8 && vis_matched * 4 < vis_cur)) {
        df.cut[cur] = 1;
        return;
    }

    if (df.count < 3) return;
    int prev2 = (cur + 2) & 3;
    if (df.cut[prev1] || !df.frame[prev2].show_video || !df.frame[prev2].show_sprites) return;
    int n2 = df.nchains[prev2];
    /* Unmatched in prev1 vs cur, matched against prev2: ON-phase 30 Hz VFX */
    static int p2_skip[381];
    static int p2_to_p1[381], p1_to_p2[381];
    df_match(df.chains[prev1], n1, df.chains[prev2], n2, 32, 0, NULL, 0, NULL, p1_to_p2, p2_to_p1);
    for (int j = 0; j < n2; j++) p2_skip[j] = p2_to_p1[j];
    df_match(df.chains[cur], nc, df.chains[prev2], n2, 64, 1, c2p1, 1, p2_skip, c2p2, p22c);

    for (int i = 0; i < nc; i++) {
        const df_chain_t *c = &df.chains[cur][i];
        if (!c->rows || !c->vis || c2p1[i] >= 0 || c2p2[i] < 0) continue;
        const df_chain_t *p = &df.chains[prev2][c2p2[i]];
        df.flicker_on[cur][i] = 1;
        df.vel_x[cur][i] = (int16_t)df_wrapd(c->x[0] - p->x[0]);
        df.vel_y[cur][i] = (int16_t)df_wrapd(c->y - p->y);
    }
}

static void prepare_ghosts(const ng_video_frame_t *f, const render_geom_t *geom,
                           int cur_slot, int lag) {
    /* First build base sprite list with per-chain [start, end) ranges in base[]. */
    static sprite_t base[381];
    static int ch_start[381], ch_end[381];
    int nbase = 0;
    const df_chain_t *cc = df.chains[cur_slot];
    int nc = df.nchains[cur_slot];

    for (int i = 0; i < nc; i++) {
        const df_chain_t *c = &cc[i];
        ch_start[i] = nbase;
        if (c->rows == 0) { ch_end[i] = nbase; continue; }
        int on_flag = 0;
        /* ON-phase 30 Hz detection */
        if (df.flicker_on[cur_slot][i]) on_flag = 1;
        for (int k = 0; k < c->len; k++) {
            int n = c->head + k;
            sprite_t *sp = &base[nbase++];
            sp->x = c->x[k]; sp->y = c->y; sp->rows = c->rows; sp->zy = c->zy; sp->zx = c->zx[k]; sp->n = n;
            sp->moved = 0;
            sp->frame = f;
            sp->alpha = (uint8_t)on_flag;
            sp->ghost = 0;
            sp->shadow_check = 1;
            if (geom) {
                const render_geom_t *g = &geom[n];
                if (g->x != (float)sp->x || g->y != (float)sp->y || g->w != (float)(sp->zx + 1) || g->h != (float)(sp->zy + 1)) {
                    sp->moved = 1;
                    sp->xf = g->x; sp->yf = g->y; sp->wf = g->w; sp->hf = g->h < 1.0f ? 1.0f : g->h;
                    sp->x = (int)SDL_floorf(g->x + 0.5f) & 0x1FF;
                    sp->y = (int)SDL_floorf(g->y + 0.5f) & 0x1FF;
                    if (s.colmap_w_ready != s.scale) make_colmap_w(s.scale);
                }
            }
        }
        ch_end[i] = nbase;
    }

    /* Determine source frame for OFF-phase ghosts */
    if (!f->show_video || !f->show_sprites || df.cut[cur_slot] || df.count < (lag ? 3 : 2)) {
        memcpy(s.spr, base, (size_t)nbase * sizeof(sprite_t));
        s.nspr = nbase;
        return;
    }

    int src_slot = (cur_slot + 3) & 3;   /* t-1 (lag 0) or t-2 (lag 1) */
    if (!df.frame[src_slot].show_video || !df.frame[src_slot].show_sprites) {
        memcpy(s.spr, base, (size_t)nbase * sizeof(sprite_t));
        s.nspr = nbase;
        return;
    }

    const df_chain_t *sc = df.chains[src_slot];
    int ns = df.nchains[src_slot];
    static int s2c[381], c2s[381], s2next[381], next2s[381], c2prev2[381], prev22c[381];
    static uint8_t is_ghost[381];
    static float g_dx[381], g_dy[381];
    memset(is_ghost, 0, sizeof(is_ghost));
    memset(g_dx, 0, sizeof(g_dx));
    memset(g_dy, 0, sizeof(g_dy));

    /* Match persistent chains for Z-order anchoring */
    df_match_any(sc, ns, cc, nc, 64, s2c, c2s);

    int nghost = 0;
    if (lag == 1) {
        int next_slot = df.head;          /* t */
        int nn = df.nchains[next_slot];
        if (!df.cut[next_slot] && df.frame[next_slot].show_video && df.frame[next_slot].show_sprites) {
            static int s_to_c_pal[381], c_to_s_pal[381], n_to_c_pal[381], c_to_n_pal[381];
            df_match(sc, ns, cc, nc, 32, 0, NULL, 0, NULL, s_to_c_pal, c_to_s_pal);
            df_match(df.chains[next_slot], nn, cc, nc, 32, 0, NULL, 0, NULL, n_to_c_pal, c_to_n_pal);
            /* OFF-phase: present in src (t-2), absent in cur (t-1), matched in next (t) */
            df_match(sc, ns, df.chains[next_slot], nn, 64, 1, s_to_c_pal, 1, n_to_c_pal, s2next, next2s);
            for (int j = 0; j < ns; j++) {
                if (!sc[j].rows || !sc[j].vis || s_to_c_pal[j] >= 0 || s2next[j] < 0) continue;
                const df_chain_t *nx = &df.chains[next_slot][s2next[j]];
                is_ghost[j] = 1;
                g_dx[j] = (float)df_wrapd(nx->x[0] - sc[j].x[0]) * 0.5f;
                g_dy[j] = (float)df_wrapd(nx->y - sc[j].y) * 0.5f;
                nghost++;
            }
            /* Also catch ON-phase in t-1 not yet flagged by push (absent in t-2 and t, matched in t-3) */
            if (df.count >= 4) {
                int p3_slot = (cur_slot + 2) & 3;
                if (!df.cut[p3_slot]) {
                    df_match(cc, nc, df.chains[p3_slot], df.nchains[p3_slot], 64, 1, c_to_s_pal, 0, NULL, c2prev2, prev22c);
                    for (int i = 0; i < nc; i++) {
                        if (c_to_s_pal[i] < 0 && c_to_n_pal[i] < 0 && c2prev2[i] >= 0 && cc[i].vis) {
                            for (int p = ch_start[i]; p < ch_end[i]; p++) base[p].alpha = 1;
                        }
                    }
                }
            }
        }
    } else {
        /* lag == 0: src is t-1; carry over chains that were confirmed ON-phase at t-1 and absent in t */
        static int s_to_c_pal[381], c_to_s_pal[381];
        df_match(sc, ns, cc, nc, 32, 0, NULL, 0, NULL, s_to_c_pal, c_to_s_pal);
        for (int j = 0; j < ns; j++) {
            if (!sc[j].rows || !sc[j].vis || !df.flicker_on[src_slot][j] || s_to_c_pal[j] >= 0) continue;
            is_ghost[j] = 1;
            int vx = df.vel_x[src_slot][j], vy = df.vel_y[src_slot][j];
            if (abs(vx) <= 16 && abs(vy) <= 16) {
                g_dx[j] = (float)vx * 0.5f;
                g_dy[j] = (float)vy * 0.5f;
            }
            nghost++;
        }
    }

    if (!nghost) {
        memcpy(s.spr, base, (size_t)nbase * sizeof(sprite_t));
        s.nspr = nbase;
        return;
    }

    /* Anchor each ghost chain j in base[] between nearest matched preceding chain and following chain. */
    static int ins_head[382];
    static int ins_next[381];
    static int ins_tail[382];
    for (int p = 0; p <= nbase; p++) { ins_head[p] = -1; ins_tail[p] = -1; }
    for (int j = 0; j < ns; j++) {
        if (!is_ghost[j]) continue;
        int pos = -1, before = -1;
        for (int a = j - 1; a >= 0; a--) {
            if (s2c[a] >= 0 && ch_end[s2c[a]] > ch_start[s2c[a]]) { pos = ch_end[s2c[a]]; break; }
        }
        for (int b = j + 1; b < ns; b++) {
            if (s2c[b] >= 0 && ch_end[s2c[b]] > ch_start[s2c[b]]) { before = ch_start[s2c[b]]; break; }
        }
        if (pos < 0) pos = (before >= 0) ? before : nbase;
        else if (before >= 0 && pos > before) pos = before;
        ins_next[j] = -1;
        if (ins_head[pos] < 0) ins_head[pos] = ins_tail[pos] = j;
        else { ins_next[ins_tail[pos]] = j; ins_tail[pos] = j; }
    }

    /* Emit merged s.spr[] in a single pass */
    int out_n = 0;
    const ng_video_frame_t *sf = &df.frame[src_slot];
    for (int p = 0; p <= nbase; p++) {
        for (int j = ins_head[p]; j >= 0; j = ins_next[j]) {
            const df_chain_t *c = &sc[j];
            for (int k = 0; k < c->len && out_n < MAX_SPR; k++) {
                sprite_t *sp = &s.spr[out_n++];
                float xf = (float)c->x[k] + g_dx[j];
                float yf = (float)c->y + g_dy[j];
                if (xf < 0) xf += 512.0f; else if (xf >= 512.0f) xf -= 512.0f;
                if (yf <= 0) yf += 512.0f; else if (yf > 512.0f) yf -= 512.0f;
                sp->x = (int)SDL_floorf(xf + 0.5f) & 0x1FF;
                sp->y = (int)SDL_floorf(yf + 0.5f) & 0x1FF;
                sp->rows = c->rows; sp->zy = c->zy; sp->zx = c->zx[k]; sp->n = c->head + k;
                sp->frame = sf;
                sp->alpha = 1;
                sp->ghost = 1;
                sp->shadow_check = 0;
                if (g_dx[j] != 0.0f || g_dy[j] != 0.0f) {
                    sp->moved = 1;
                    sp->xf = xf; sp->yf = yf; sp->wf = (float)(c->zx[k] + 1); sp->hf = (float)(c->zy + 1);
                    if (s.colmap_w_ready != s.scale) make_colmap_w(s.scale);
                } else {
                    sp->moved = 0;
                }
            }
        }
        if (p < nbase && out_n < MAX_SPR) s.spr[out_n++] = base[p];
    }
    s.nspr = out_n;
}

static void prepare(const ng_video_frame_t *f, const render_geom_t *geom, const render_opts_t *o, uint32_t *out, int pitch) {
    int scale = o->scale < 1 ? 1 : o->scale > RENDER_MAX_SCALE ? RENDER_MAX_SCALE : o->scale;
    s.f = f; s.scale = scale; s.shrink = o->shrink; s.crt = o->crt; s.deflicker = o->deflicker;
    s.wide = o->wide;
    s.gw = (o->wide == 1) ? RENDER_W_WIDE : RENDER_W_STD;
    s.margin = (o->wide == 1) ? RENDER_WIDE_MARGIN : 0;
    s.max_line_spr = (o->wide == 1) ? 128 : 96;
    s.wide_hud_mask = (o->wide == 1) ? o->wide_hud_mask : 0;
    s.out = out; s.pitch = pitch;
    ng_video_gfx(&s.gfx);
    if (s.colmap_scale != scale) make_colmap(scale);
    if (s.crt && s.beam_scale != scale) make_beam(scale);

    if (o->deflicker && df.count > 0) {
        int lag = (o->deflicker == 2 && df.count >= 2) ? 1 : 0;
        int cur_slot = lag ? ((df.head + 3) & 3) : df.head;
        /* Only use ring-buffer history when the rendered frame matches the expected slot. */
        if (f->vram[0x8200 + 129] == df.vram[cur_slot][0x8200 + 129] &&
            f->vram[0x8200 + 255] == df.vram[cur_slot][0x8200 + 255] &&
            f->vram[0x8400] == df.vram[cur_slot][0x8400]) {
            prepare_ghosts(f, geom, cur_slot, lag);
            return;
        }
    }

    /* the sprite list, chains resolved */
    int x = 0, y = 0, rows = 0, zy = 0, zx = 0;
    s.nspr = 0;
    for (int n = 0; n < 381; n++) {
        uint16_t ctl = f->vram[0x8200 + n];
        uint16_t zoom = f->vram[0x8000 + n];
        if (ctl & 0x40) {
            x = (x + zx + 1) & 0x1FF;
            zx = (zoom >> 8) & 0x0F;
        } else {
            y = 0x200 - (ctl >> 7);
            x = f->vram[0x8400 + n] >> 7;
            zy = zoom & 0xFF;
            zx = (zoom >> 8) & 0x0F;
            rows = ctl & 0x3F;
        }
        if (rows == 0) continue;
        sprite_t *sp = &s.spr[s.nspr++];
        sp->x = x; sp->y = y; sp->rows = rows; sp->zy = zy; sp->zx = zx; sp->n = n;
        sp->moved = 0;
        sp->frame = f;
        sp->alpha = 0;
        sp->ghost = 0;
        sp->shadow_check = (uint8_t)(o->deflicker != 0);
        if (geom) {
            const render_geom_t *g = &geom[n];
            if (g->x != (float)x || g->y != (float)y || g->w != (float)(zx + 1) || g->h != (float)(zy + 1)) {
                sp->moved = 1;
                sp->xf = g->x; sp->yf = g->y; sp->wf = g->w; sp->hf = g->h < 1.0f ? 1.0f : g->h;
                /* where the hardware's rules (line limit, off-screen test) see it */
                sp->x = (int)SDL_floorf(g->x + 0.5f) & 0x1FF;
                sp->y = (int)SDL_floorf(g->y + 0.5f) & 0x1FF;
                if (s.colmap_w_ready != scale) make_colmap_w(scale);
            }
        }
    }
}

static const uint32_t *s_fb;

static void fb_lines(int g0, int g1) {
    const int scale = s.scale;
    for (int gl = g0; gl < g1; gl++) {
        const uint32_t *src = s_fb + gl * W;
        uint32_t *d0 = s.out + (size_t)(gl * scale) * s.pitch;
        for (int x = 0; x < W; x++)
            for (int k = 0; k < scale; k++) d0[x * scale + k] = src[x];
        for (int yy = 1; yy < scale; yy++) memcpy(d0 + (size_t)yy * s.pitch, d0, (size_t)W * scale * 4);
    }
    if (s.crt) crt_lines(g0, g1);
}

void render_lines(const ng_video_frame_t *f, int first, int count, const render_opts_t *o, uint32_t *out, int pitch) {
    prepare(f, NULL, o, out, pitch);
    draw_lines(first, first + count);
}

static void run_bands(void (*job)(int, int)) {
    s_job = job;
    /* bands of whole game lines, a few per thread so they even out */
    s_nbands = s_nthreads ? (s_nthreads + 1) * 2 : 1;
    if (s_nbands > MAX_BANDS) s_nbands = MAX_BANDS;
    SDL_SetAtomicInt(&s_next_band, 0);
    for (int i = 0; i < s_nthreads; i++) SDL_SignalSemaphore(s_go);
    work();
    for (int i = 0; i < s_nthreads; i++) SDL_WaitSemaphore(s_done);
}

static void clear_pillarbox(uint32_t *out, int pitch, int scale) {
    int m = RENDER_WIDE_MARGIN * scale;
    int r0 = (RENDER_W_STD + RENDER_WIDE_MARGIN) * scale;
    int total_w = RENDER_W_WIDE * scale;
    int h = H * scale;
    for (int y = 0; y < h; y++) {
        uint32_t *row = out + (size_t)y * pitch;
        for (int x = 0; x < m; x++) row[x] = 0xFF000000u;
        for (int x = r0; x < total_w; x++) row[x] = 0xFF000000u;
    }
}

void render_from_fb(const uint32_t *fb, const render_opts_t *o, uint32_t *out, int pitch) {
    s.scale = o->scale < 1 ? 1 : o->scale > RENDER_MAX_SCALE ? RENDER_MAX_SCALE : o->scale;
    s.crt = o->crt; s.wide = o->wide; s.gw = W; s.margin = 0; s.wide_hud_mask = 0; s.pitch = pitch;
    s.out = (o->wide == 2) ? (out + RENDER_WIDE_MARGIN * s.scale) : out;
    if (s.crt && s.beam_scale != s.scale) make_beam(s.scale);
    s_fb = fb;
    if (o->wide == 2) clear_pillarbox(out, pitch, s.scale);
    run_bands(fb_lines);
}

void render_frame(const ng_video_frame_t *f, const render_opts_t *o, uint32_t *out, int pitch) {
    uint32_t *dst = (o->wide == 2) ? (out + RENDER_WIDE_MARGIN * (o->scale < 1 ? 1 : o->scale > RENDER_MAX_SCALE ? RENDER_MAX_SCALE : o->scale)) : out;
    prepare(f, NULL, o, dst, pitch);
    if (o->wide == 2) clear_pillarbox(out, pitch, s.scale);
    run_bands(draw_lines);
}

void render_frame_geom(const ng_video_frame_t *f, const render_geom_t *geom, const render_opts_t *o,
                       uint32_t *out, int pitch) {
    uint32_t *dst = (o->wide == 2) ? (out + RENDER_WIDE_MARGIN * (o->scale < 1 ? 1 : o->scale > RENDER_MAX_SCALE ? RENDER_MAX_SCALE : o->scale)) : out;
    prepare(f, geom, o, dst, pitch);
    if (o->wide == 2) clear_pillarbox(out, pitch, s.scale);
    run_bands(draw_lines);
}
