/*
 * motion.c — in-between frames for displays faster than the game's 59.19 Hz.
 *
 * The game draws objects as sprite chains: a head sprite and the sticky
 * sprites after it, side by side. Between the previous game frame (P) and
 * the newest (C), each chain of P that is the same object in C is drawn
 * part of the way to its place in C (x, y, each strip's width, the height
 * step); the picture is otherwise P's (tiles, palette, fix layer), so this
 * shows the game one frame late.
 *
 * Which chain of C is P's object: one of the same length and height, at
 * most 64 pixels away each way; of those, the nearest, a different first
 * tile (an animated object) or another slot counting as a little further.
 * The game swaps most objects between two sets of slots every frame, and
 * animates some (the HOME RUN ZONE sign) as they move, so neither is
 * needed to match. Pairs are taken nearest first, each chain once. A chain
 * with no match (gone, or moved further: a cut, a slot reused for another
 * object) stays where it is in P.
 */
#include "motion.h"
#include "widescreen.h"
#include <stdlib.h>
#include <string.h>

#define JUMP 64

typedef struct {
    int head, len, rows, y, zy, vis;
    int x[381];                /* only [0, len) used; per strip */
    int zx[381];
    uint32_t tile0;
} chain_t;

static uint16_t s_vram[2][0x8600];
static uint32_t s_pens[2][0x1000];
static ng_video_frame_t s_view[2];
static int s_newest, s_held;
static render_geom_t s_from[381];
static float s_dx[381], s_dy[381], s_dw[381], s_dh[381];
static int s_moving;                           /* any sprite on its way somewhere */
static motion_stats_t s_stats;
static chain_t s_P[381], s_C[381];

static int wrapd(int d) { d &= 0x1FF; return d >= 256 ? d - 512 : d; }

typedef struct { int cost, p, c; } pair_t;
static int by_cost(const void *a, const void *b) {
    const pair_t *x = a, *y = b;
    if (x->cost != y->cost) return x->cost - y->cost;
    return x->p != y->p ? x->p - y->p : x->c - y->c;     /* the same every run */
}

static int chains(const uint16_t *v, chain_t *out, int *chain_of_head) {
    int nch = 0;
    for (int n = 0; n < 381; n++) {
        uint16_t ctl = v[0x8200 + n], zoom = v[0x8000 + n];
        chain_of_head[n] = -1;
        chain_t *c;
        if (!(ctl & 0x40) || nch == 0) {
            c = &out[nch++];
            c->head = n; c->len = 0; c->rows = ctl & 0x3F; c->y = 0x200 - (ctl >> 7);
            c->zy = zoom & 0xFF; c->vis = 0;
            c->tile0 = v[n << 6] | (((uint32_t)v[(n << 6) + 1] << 12) & 0xF0000u);
            c->x[0] = v[0x8400 + n] >> 7;
            chain_of_head[n] = nch - 1;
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

static void match(void) {
    static int headP[381], headC[381], to[381];
    static unsigned char taken[381];
    static pair_t pairs[381 * 381];
    const uint16_t *P = s_vram[s_newest ^ 1], *C = s_vram[s_newest];
    int np = chains(P, s_P, headP), nc = chains(C, s_C, headC);
    memset(s_dx, 0, sizeof(s_dx)); memset(s_dy, 0, sizeof(s_dy));
    memset(s_dw, 0, sizeof(s_dw)); memset(s_dh, 0, sizeof(s_dh));
    s_moving = 0;

    /* where everything is in P: the renderer's own reading of VRAM */
    for (int i = 0; i < np; i++) {
        const chain_t *p = &s_P[i];
        for (int k = 0; k < p->len; k++) {
            render_geom_t *g = &s_from[p->head + k];
            g->x = (float)p->x[k]; g->y = (float)p->y; g->w = (float)(p->zx[k] + 1); g->h = (float)(p->zy + 1);
        }
    }

    int npairs = 0;
    for (int i = 0; i < np; i++) {
        const chain_t *p = &s_P[i];
        to[i] = -1;
        if (!p->rows) continue;
        for (int j = 0; j < nc; j++) {
            const chain_t *c = &s_C[j];
            if (c->len != p->len || c->rows != p->rows) continue;
            int dx = abs(wrapd(c->x[0] - p->x[0])), dy = abs(wrapd(c->y - p->y));
            if (dx > JUMP || dy > JUMP) continue;
            pair_t *q = &pairs[npairs++];
            q->p = i; q->c = j;
            q->cost = 4 * (dx + dy) + (c->tile0 != p->tile0 ? 64 : 0) + (c->head != p->head ? 16 : 0);
        }
    }
    qsort(pairs, (size_t)npairs, sizeof(pair_t), by_cost);
    memset(taken, 0, sizeof(taken));
    for (int k = 0; k < npairs; k++) {
        const pair_t *q = &pairs[k];
        if (to[q->p] >= 0 || taken[q->c]) continue;
        to[q->p] = q->c; taken[q->c] = 1;
    }

    for (int i = 0; i < np; i++) {
        const chain_t *p = &s_P[i];
        if (!p->rows || !p->vis) continue;
        s_stats.chains++;
        if (to[i] < 0) {
            int j = headC[p->head];
            if (j < 0) s_stats.snapped_gone++;
            else if (s_C[j].len == p->len && s_C[j].rows == p->rows) s_stats.snapped_jump++;
            else s_stats.snapped_changed++;
            continue;
        }
        const chain_t *c = &s_C[to[i]];
        int any = 0;
        for (int k = 0; k < p->len; k++) {
            int n = p->head + k;
            s_dx[n] = (float)wrapd(c->x[k] - p->x[k]);
            s_dy[n] = (float)wrapd(c->y - p->y);
            s_dw[n] = (float)(c->zx[k] - p->zx[k]);
            s_dh[n] = (float)(c->zy - p->zy);
            any |= s_dx[n] != 0 || s_dy[n] != 0 || s_dw[n] != 0 || s_dh[n] != 0;
        }
        if (any) s_stats.moved++;
        else s_stats.still++;
        s_moving |= any;
    }
}

void motion_reset(void) {
    s_held = 0;
    memset(&s_stats, 0, sizeof(s_stats));
}

void motion_push(const ng_video_frame_t *f) {
    int slot = s_held ? s_newest ^ 1 : 0;
    memcpy(s_vram[slot], f->vram, sizeof(s_vram[slot]));
    memcpy(s_pens[slot], f->pens, sizeof(s_pens[slot]));
    s_view[slot] = *f;
    s_view[slot].vram = s_vram[slot];
    s_view[slot].pens = s_pens[slot];
    s_newest = slot;
    if (s_held < 2) s_held++;
    if (s_held == 2) match();
}

int motion_ready(void) { return s_held == 2; }
int motion_moving(void) { return s_held == 2 && s_moving; }

const ng_video_frame_t *motion_frame(float alpha, render_geom_t *geom) {
    if (alpha < 0) alpha = 0;
    if (alpha > 1) alpha = 1;
    for (int n = 0; n < 381; n++) {
        const render_geom_t *a = &s_from[n];
        render_geom_t *g = &geom[n];
        g->x = a->x + s_dx[n] * alpha;
        g->y = a->y + s_dy[n] * alpha;
        g->w = a->w + s_dw[n] * alpha;
        g->h = a->h + s_dh[n] * alpha;
        if (g->x < 0) g->x += 512.0f; else if (g->x >= 512.0f) g->x -= 512.0f;     /* x: 0-511 */
        if (g->y <= 0) g->y += 512.0f; else if (g->y > 512.0f) g->y -= 512.0f;     /* y: 1-512 */
    }
    return &s_view[s_newest ^ 1];
}

void motion_stats(motion_stats_t *out) { *out = s_stats; }
