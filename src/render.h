/* A frame renderer for the Neo Geo picture, from the sprite tables, fix map
 * and palette of a whole frame (ng_video_frame_t), at 1x to 4x.
 *
 * Shrink: the hardware drops lines and pixels of a shrunk sprite in fixed
 * patterns (the L0 table, and a 16-pixel pattern per horizontal step).
 * RENDER_SHRINK_ORIGINAL draws exactly that: at 1x it is the scanline
 * renderer's picture, pixel for pixel. RENDER_SHRINK_TRUE scales the whole
 * sprite instead, so at 2x-4x a shrunk sprite keeps detail the hardware
 * dropped. Sprites at full size come out the same either way. */
#pragma once
#include <neogeorecomp/neogeo.h>

enum { RENDER_SHRINK_ORIGINAL, RENDER_SHRINK_TRUE };
#define RENDER_MAX_SCALE   8
#define RENDER_W_STD       320
#define RENDER_W_WIDE      426
#define RENDER_WIDE_MARGIN 53

typedef struct {
    int scale;                  /* 1-8 */
    int shrink;                 /* RENDER_SHRINK_* */
    int crt;                    /* scanlines (each game line's rows lit like a beam), soft edges */
    int deflicker;              /* 0 = hardware exact, 1 = 50% alpha (lag 0), 2 = 50% alpha (lag 1, motion) */
    int wide;                   /* 0 = 320x224, 1 = 426x224 widescreen, 2 = 426x224 pillarboxed 320x224 */
    int wide_hud_mask;          /* WIDE_HUD_* bitmask of anchored HUD elements when wide == 1 */
} render_opts_t;

/* A sprite's place in game pixels, for in-between frames (motion.c): x of
 * its left edge and y of its top as the LSPC counts them (0-511, wrapping),
 * its width (shrink + 1: 1-16) and its height step (vertical shrink + 1:
 * 1-256). Whole numbers that agree with VRAM draw exactly as without. */
typedef struct { float x, y, w, h; } render_geom_t;

void render_init(int threads);          /* 0: as many as there are cores, up to 8 */
/* out: (320 * scale) x (224 * scale) ARGB pixels, `pitch` pixels apart */
void render_frame(const ng_video_frame_t *f, const render_opts_t *o, uint32_t *out, int pitch);
/* The same with each sprite n placed at geom[n] instead (381 of them). */
void render_frame_geom(const ng_video_frame_t *f, const render_geom_t *geom, const render_opts_t *o,
                       uint32_t *out, int pitch);
/* Game lines first .. first + count - 1 only, on this thread; `out` is still row 0. */
void render_lines(const ng_video_frame_t *f, int first, int count, const render_opts_t *o, uint32_t *out, int pitch);
/* The console's own picture (the scanline renderer's 320x224 `fb`) at o->scale, as
 * blocks, with the CRT pass if o->crt; o->shrink is not used. */
void render_from_fb(const uint32_t *fb, const render_opts_t *o, uint32_t *out, int pitch);
/* Scale2x (EPX): `src` w x h to `dst` 2w x 2h, rounding stair-stepped diagonals
 * and keeping flat areas and straight edges as they are. */
void render_scale2x(const uint32_t *src, int w, int h, int src_pitch, uint32_t *dst, int dst_pitch);
/* Frame history for 30 Hz VFX de-flickering: push once per new game frame. */
void render_deflicker_reset(void);
void render_deflicker_push(const ng_video_frame_t *f);
void render_shutdown(void);
