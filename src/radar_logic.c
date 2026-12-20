/* radar_logic.c — diamond-anchored fielding Field Map & off-screen edge markers.
 * Leaves the game's native floating base diamond (0x04B34A) and animated runner
 * sprites (0x04B38A..0x04B3A8) completely untouched, anchoring the extended
 * outfield fan, curved wall arc, foul lines, fielders, ball, landing 'X',
 * throw-target bracket and dashed camera box directly onto it on the 1x grid. */
#include "radar_logic.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Sampled 2020 Super Baseball Neo Geo HUD & stadium palette (ARGB8888: 0xAARRGGBB). */
#define COL_NG_BLACK    0x040404u
#define COL_NG_RED      0xFF0404u
#define COL_NG_WHITE    0xFFFFFFu
#define COL_NG_BASE_SH  0xAEAEAEu
#define COL_NG_GOLD     0xFFE604u
#define COL_NG_FIELDER  0x38D8FFu
#define COL_DARK_ALPHA  0x080C0Au
#define COL_OF_TINT_A   0x082610u
#define COL_OF_TINT_B   0x04180Au

static const char k_pos_glyph_char[9] = { 'P', 'C', '1', '2', '3', 'S', 'L', 'C', 'R' };

static inline uint32_t blend_rgb(uint32_t dst, uint32_t rgb, int alpha) {
    int inv = 255 - alpha;
    uint32_t sr = (rgb >> 16) & 0xFFu, sg = (rgb >> 8) & 0xFFu, sb = rgb & 0xFFu;
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
    uint32_t r = (sr * (uint32_t)alpha + dr * (uint32_t)inv + 127u) / 255u;
    uint32_t g = (sg * (uint32_t)alpha + dg * (uint32_t)inv + 127u) / 255u;
    uint32_t b = (sb * (uint32_t)alpha + db * (uint32_t)inv + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline void put_px(uint32_t *px, int stride, int w, int h, int x, int y, uint32_t rgb, int alpha) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    uint32_t *p = &px[(size_t)y * (size_t)stride + (size_t)x];
    *p = (alpha >= 255) ? (0xFF000000u | rgb) : blend_rgb(*p, rgb, alpha);
}

/* Draws one 1x game pixel as an exact scale x scale block (matches native Neo Geo art). */
static inline void put_gpx(uint32_t *px, int stride, int w, int h, int scale, int gx, int gy, uint32_t rgb) {
    int x0 = gx * scale, y0 = gy * scale;
    if (x0 < 0 || y0 < 0 || x0 + scale > w || y0 + scale > h) return;
    uint32_t c = 0xFF000000u | rgb;
    for (int yy = 0; yy < scale; yy++) {
        uint32_t *row = px + (size_t)(y0 + yy) * (size_t)stride + (size_t)x0;
        for (int xx = 0; xx < scale; xx++) row[xx] = c;
    }
}

/* Alpha-blends one 1x game pixel as a scale x scale block. */
static inline void put_gpx_alpha(uint32_t *px, int stride, int w, int h, int scale,
                                 int gx, int gy, uint32_t rgb, int alpha) {
    if (alpha >= 255) { put_gpx(px, stride, w, h, scale, gx, gy, rgb); return; }
    int x0 = gx * scale, y0 = gy * scale;
    if (x0 < 0 || y0 < 0 || x0 + scale > w || y0 + scale > h) return;
    for (int yy = 0; yy < scale; yy++) {
        uint32_t *row = px + (size_t)(y0 + yy) * (size_t)stride + (size_t)x0;
        for (int xx = 0; xx < scale; xx++) row[xx] = blend_rgb(row[xx], rgb, alpha);
    }
}

static void fill_rect(uint32_t *px, int stride, int w, int h, int x, int y, int rw, int rh, uint32_t rgb, int alpha) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + rw > w) ? w : (x + rw);
    int y1 = (y + rh > h) ? h : (y + rh);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = px + (size_t)yy * (size_t)stride;
        if (alpha >= 255) {
            uint32_t c = 0xFF000000u | rgb;
            for (int xx = x0; xx < x1; xx++) row[xx] = c;
        } else {
            for (int xx = x0; xx < x1; xx++) row[xx] = blend_rgb(row[xx], rgb, alpha);
        }
    }
}

static int in_native_diamond(int gx, int gy, int map_cx) {
    /* Native 0x04B34A diamond spans [map_cx-32..map_cx+32] x [96..127] (rhombus + bag corners). */
    float nd = fabsf((float)(gx - map_cx) / 33.0f) + fabsf((float)(gy - 111.5f) / 16.5f);
    return nd <= 1.02f;
}

static void draw_gline_masked(uint32_t *px, int stride, int w, int h, int scale, int map_cx,
                              int x0, int y0, int x1, int y1, uint32_t rgb) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (!in_native_diamond(x0, y0, map_cx)) {
            put_gpx(px, stride, w, h, scale, x0, y0, rgb);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_gline_outlined_outside_diamond(uint32_t *px, int stride, int w, int h, int scale, int map_cx,
                                                int x0, int y0, int x1, int y1,
                                                uint32_t fg, uint32_t bevel, uint32_t out_col) {
    draw_gline_masked(px, stride, w, h, scale, map_cx, x0 - 1, y0, x1 - 1, y1, out_col);
    draw_gline_masked(px, stride, w, h, scale, map_cx, x0 + 1, y0, x1 + 1, y1, out_col);
    draw_gline_masked(px, stride, w, h, scale, map_cx, x0, y0 - 1, x1, y1 - 1, out_col);
    draw_gline_masked(px, stride, w, h, scale, map_cx, x0, y0 + 1, x1, y1 + 1, out_col);
    if (bevel) {
        draw_gline_masked(px, stride, w, h, scale, map_cx, x0, y0 + 1, x1, y1 + 1, bevel);
        draw_gline_masked(px, stride, w, h, scale, map_cx, x0, y0 + 2, x1, y1 + 2, out_col);
    }
    draw_gline_masked(px, stride, w, h, scale, map_cx, x0, y0, x1, y1, fg);
}

static void draw_grect_dashed_outside_diamond(uint32_t *px, int stride, int w, int h, int scale, int map_cx,
                                              int x0, int y0, int x1, int y1, uint32_t rgb, int alpha) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int x = x0; x <= x1; x++) {
        if (((x + y0) & 1) == 0 && !in_native_diamond(x, y0, map_cx))
            put_gpx_alpha(px, stride, w, h, scale, x, y0, rgb, alpha);
        if (((x + y1) & 1) == 0 && !in_native_diamond(x, y1, map_cx))
            put_gpx_alpha(px, stride, w, h, scale, x, y1, rgb, alpha);
    }
    for (int y = y0; y <= y1; y++) {
        if (((x0 + y) & 1) == 0 && !in_native_diamond(x0, y, map_cx))
            put_gpx_alpha(px, stride, w, h, scale, x0, y, rgb, alpha);
        if (((x1 + y) & 1) == 0 && !in_native_diamond(x1, y, map_cx))
            put_gpx_alpha(px, stride, w, h, scale, x1, y, rgb, alpha);
    }
}

static void draw_filled_tri(uint32_t *px, int stride, int w, int h,
                            float x0, float y0, float x1, float y1, float x2, float y2,
                            uint32_t rgb, int alpha) {
    int minx = (int)floorf(fminf(x0, fminf(x1, x2)));
    int maxx = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int miny = (int)floorf(fminf(y0, fminf(y1, y2)));
    int maxy = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= w) maxx = w - 1;
    if (maxy >= h) maxy = h - 1;

    float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (fabsf(area) < 0.001f) return;
    float inv = (area > 0.0f) ? 1.0f : -1.0f;

    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            float px_f = (float)x + 0.5f, py_f = (float)y + 0.5f;
            float e0 = ((x1 - x0) * (py_f - y0) - (y1 - y0) * (px_f - x0)) * inv;
            float e1 = ((x2 - x1) * (py_f - y1) - (y2 - y1) * (px_f - x1)) * inv;
            float e2 = ((x0 - x2) * (py_f - y2) - (y0 - y2) * (px_f - x2)) * inv;
            if (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) {
                put_px(px, stride, w, h, x, y, rgb, alpha);
            }
        }
    }
}

/* Crisp 3x5 bitmap glyphs for off-screen active fielder arrows: P, C, 1, 2, 3, S, L, R. */
static const uint8_t *glyph_3x5(char ch) {
    static const uint8_t gP[5] = { 0x6, 0x5, 0x6, 0x4, 0x4 };
    static const uint8_t gC[5] = { 0x3, 0x4, 0x4, 0x4, 0x3 };
    static const uint8_t g1[5] = { 0x2, 0x6, 0x2, 0x2, 0x7 };
    static const uint8_t g2[5] = { 0x6, 0x1, 0x2, 0x4, 0x7 };
    static const uint8_t g3[5] = { 0x6, 0x1, 0x2, 0x1, 0x6 };
    static const uint8_t gS[5] = { 0x3, 0x4, 0x2, 0x1, 0x6 };
    static const uint8_t gL[5] = { 0x4, 0x4, 0x4, 0x4, 0x7 };
    static const uint8_t gR[5] = { 0x6, 0x5, 0x6, 0x5, 0x5 };
    switch (ch) {
    case 'P': return gP;
    case 'C': return gC;
    case '1': return g1;
    case '2': return g2;
    case '3': return g3;
    case 'S': return gS;
    case 'L': return gL;
    case 'R': return gR;
    default:  return NULL;
    }
}

static void draw_glyph(uint32_t *px, int stride, int w, int h, int cx, int cy, int scale, char ch, uint32_t fg) {
    const uint8_t *g = glyph_3x5(ch);
    if (!g) return;
    int gw = 3 * scale, gh = 5 * scale;
    int x0 = cx - gw / 2, y0 = cy - gh / 2;
    fill_rect(px, stride, w, h, x0 - scale, y0 - scale, gw + 2 * scale, gh + 2 * scale, COL_DARK_ALPHA, 210);
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 3; c++) {
            if (g[r] & (1u << (2 - c))) {
                fill_rect(px, stride, w, h, x0 + c * scale, y0 + r * scale, scale, scale, fg, 255);
            }
        }
    }
}

static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void radar_map_point(int16_t fx, int16_t fy, int *rx, int *ry) {
    float dx = (float)((int)fx - 0x700);
    float dy = (float)((int)fy - 0xD00);
    float u = (fy < 0xD00) ? ((float)(0xD00 - (int)fy) / 2560.0f) : 0.0f;
    float persp_x = 1.0f / (1.0f + 1.30f * u);
    int mx = (int)lroundf((float)RADAR_DIAMOND_CX + dx * (26.0f / 512.0f) * persp_x);
    int my = (int)lroundf(111.5f + dy * (12.0f / 512.0f));
    if (rx) *rx = clamp_int(mx, RADAR_X + 2, RADAR_X + RADAR_W - 3);
    if (ry) *ry = clamp_int(my, RADAR_Y + 2, RADAR_Y + RADAR_H - 3);
}

void radar_project_screen(int16_t fx, int16_t fy, int16_t fz, int16_t cam_x, int16_t cam_y, int *sx, int *sy) {
    if (sx) *sx = (int)fx - (int)cam_x;
    if (sy) *sy = ((int)fy >> 1) - ((int)fz >> 1) - (int)cam_y;
}

static int edge_marker_view(int sx, int sy, int view_w, int sb_x0, int map_cx,
                            int *ex, int *ey, float *dx, float *dy) {
    if (sx >= 4 && sx <= view_w - 4 && sy >= 4 && sy <= RADAR_GAME_H - 4) {
        return 0;
    }
    const float cx = view_w * 0.5f;
    const float cy = RADAR_GAME_H * 0.5f;
    float vx = (float)sx - cx;
    float vy = (float)sy - cy;
    float len = sqrtf(vx * vx + vy * vy);
    if (len < 0.001f) { vx = 0.0f; vy = 1.0f; len = 1.0f; }
    float ux = vx / len, uy = vy / len;

    float t_best = 1e9f;
    const float left = 8.0f, right = (float)view_w - 8.0f;
    const float top = 8.0f, bottom = RADAR_GAME_H - 8.0f;
    if (ux > 1e-4f)  { float t = (right - cx) / ux;  if (t > 0 && t < t_best) t_best = t; }
    if (ux < -1e-4f) { float t = (left - cx) / ux;   if (t > 0 && t < t_best) t_best = t; }
    if (uy > 1e-4f)  { float t = (bottom - cy) / uy; if (t > 0 && t < t_best) t_best = t; }
    if (uy < -1e-4f) { float t = (top - cy) / uy;    if (t > 0 && t < t_best) t_best = t; }

    int mx = clamp_int((int)lroundf(cx + ux * t_best), 8, view_w - 8);
    int my = clamp_int((int)lroundf(cy + uy * t_best), 8, RADAR_GAME_H - 8);

    /* Push out of top-left Scoreboard [sb_x0-4 .. sb_x0+64] x [0..92]. */
    if (mx >= sb_x0 - 4 && mx < sb_x0 + 64 && my < 92) {
        if (92 - my <= (sb_x0 + 64) - mx) my = 96;
        else mx = sb_x0 + 68;
    }
    /* Push out of anchored Field Map [map_cx-54 .. map_cx+54] x [RADAR_Y-4 .. RADAR_Y+RADAR_H+4]. */
    int fm_x0 = map_cx - 54, fm_x1 = map_cx + 54;
    int fm_y0 = RADAR_Y - 4, fm_y1 = RADAR_Y + RADAR_H + 4;
    if (mx >= fm_x0 && mx <= fm_x1 && my >= fm_y0 && my <= fm_y1) {
        int d_top = my - fm_y0;
        int d_bot = fm_y1 - my;
        int d_left = mx - fm_x0;
        if (d_top <= d_bot && d_top <= d_left) my = fm_y0 - 4;
        else if (d_bot <= d_left) my = fm_y1 + 4;
        else mx = fm_x0 - 4;
    }

    if (ex) *ex = mx;
    if (ey) *ey = my;
    if (dx) *dx = ux;
    if (dy) *dy = uy;
    return 1;
}

int radar_edge_marker(int sx, int sy, int *ex, int *ey, float *dx, float *dy) {
    return edge_marker_view(sx, sy, RADAR_GAME_W, 12, RADAR_DIAMOND_CX, ex, ey, dx, dy);
}

static int point_in_poly(int x, int y, const int *px, const int *py, int n) {
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        int yi = py[i], yj = py[j];
        if (((yi > y) != (yj > y)) &&
            ((double)x < (double)(px[j] - px[i]) * (double)(y - yi) / (double)(yj - yi) + (double)px[i])) {
            inside = !inside;
        }
    }
    return inside;
}

static void draw_edge_arrow(uint32_t *px, int stride, int w, int h, int scale,
                            int ex, int ey, float ux, float uy,
                            float size_v, uint32_t rgb, char glyph) {
    float cx = (float)(ex * scale);
    float cy = (float)(ey * scale);
    float sz = size_v * (float)scale;
    float nx = -uy, ny = ux;

    float pad = (float)scale;
    float ox0 = cx + ux * (sz * 0.65f + pad), oy0 = cy + uy * (sz * 0.65f + pad);
    float ox1 = cx - ux * (sz * 0.55f + pad) + nx * (sz * 0.55f + pad);
    float oy1 = cy - uy * (sz * 0.55f + pad) + ny * (sz * 0.55f + pad);
    float ox2 = cx - ux * (sz * 0.55f + pad) - nx * (sz * 0.55f + pad);
    float oy2 = cy - uy * (sz * 0.55f + pad) - ny * (sz * 0.55f + pad);
    draw_filled_tri(px, stride, w, h, ox0, oy0, ox1, oy1, ox2, oy2, COL_DARK_ALPHA, 225);

    float x0 = cx + ux * (sz * 0.65f), y0 = cy + uy * (sz * 0.65f);
    float x1 = cx - ux * (sz * 0.55f) + nx * (sz * 0.55f);
    float y1 = cy - uy * (sz * 0.55f) + ny * (sz * 0.55f);
    float x2 = cx - ux * (sz * 0.55f) - nx * (sz * 0.55f);
    float y2 = cy - uy * (sz * 0.55f) - ny * (sz * 0.55f);
    draw_filled_tri(px, stride, w, h, x0, y0, x1, y1, x2, y2, rgb, 255);

    if (glyph) {
        int gx = (int)lroundf((float)ex - ux * (size_v + 4.5f)) * scale;
        int gy = (int)lroundf((float)ey - uy * (size_v + 4.5f)) * scale;
        gx = clamp_int(gx, 6 * scale, w - 6 * scale);
        gy = clamp_int(gy, 6 * scale, h - 6 * scale);
        draw_glyph(px, stride, w, h, gx, gy, scale, glyph, rgb);
    }
}

/* Draws the translucent outfield fan, matching black-outlined white foul lines,
 * curved outfield wall arc and HR Zone accent strictly outside the native diamond. */
static void draw_anchored_outfield(uint32_t *px, int stride, int w, int h, int scale,
                                   int map_x0, int map_cx, int dx_off) {
    static const int16_t arc_x[9] = {
        0x140, 0x220, 0x380, 0x540, 0x700, 0x8C0, 0xA80, 0xBE0, 0xCC0
    };
    static const int16_t arc_y[9] = {
        0x940, 0x6A0, 0x480, 0x360, 0x300, 0x360, 0x480, 0x6A0, 0x940
    };
    /* 12-point fair-field polygon hugging the exact foul-line extensions from outer 3B/1B corners. */
    int wx[12], wy[12];
    wx[0]  = map_cx;      wy[0]  = 124;
    wx[1]  = map_cx - 30; wy[1]  = 108;
    for (int i = 0; i < 9; i++) {
        radar_map_point(arc_x[i], arc_y[i], &wx[i + 2], &wy[i + 2]);
        wx[i + 2] += dx_off;
    }
    wx[11] = map_cx + 30; wy[11] = 108;

    int ix0 = map_x0, ix1 = map_x0 + RADAR_W - 1;
    int iy0 = RADAR_Y, iy1 = RADAR_Y + RADAR_H - 1;
    int iw = RADAR_W, ih = RADAR_H;
    uint8_t mask[112 * 88];
    memset(mask, 0, sizeof(mask));
    for (int y = iy0; y <= iy1; y++) {
        for (int x = ix0; x <= ix1; x++) {
            if (point_in_poly(x, y, wx, wy, 12)) {
                mask[(y - iy0) * iw + (x - ix0)] = 1;
            }
        }
    }

    /* 1. Subtle translucent outfield fan tint strictly outside the native diamond. */
    for (int ly = 0; ly < ih; ly++) {
        int gy = iy0 + ly;
        if (gy > 111) break;
        for (int lx = 0; lx < iw; lx++) {
            if (!mask[ly * iw + lx]) continue;
            int gx = ix0 + lx;
            if (in_native_diamond(gx, gy, map_cx)) continue;
            uint32_t tint = (((lx / 4) & 1) == 0) ? COL_OF_TINT_A : COL_OF_TINT_B;
            put_gpx_alpha(px, stride, w, h, scale, gx, gy, tint, 115);
        }
    }

    /* 2. Foul-line extensions & curved outfield wall arc in matching 0x04B34A style. */
    /* Black outline pass first, then gray bevel on wall arc, then white core on top. */
    draw_gline_outlined_outside_diamond(px, stride, w, h, scale, map_cx,
                                        wx[1], wy[1], wx[2], wy[2],
                                        COL_NG_WHITE, 0, COL_NG_BLACK);
    draw_gline_outlined_outside_diamond(px, stride, w, h, scale, map_cx,
                                        wx[11], wy[11], wx[10], wy[10],
                                        COL_NG_WHITE, 0, COL_NG_BLACK);
    for (int i = 2; i < 10; i++) {
        draw_gline_masked(px, stride, w, h, scale, map_cx, wx[i] - 1, wy[i],     wx[i + 1] - 1, wy[i + 1],     COL_NG_BLACK);
        draw_gline_masked(px, stride, w, h, scale, map_cx, wx[i] + 1, wy[i],     wx[i + 1] + 1, wy[i + 1],     COL_NG_BLACK);
        draw_gline_masked(px, stride, w, h, scale, map_cx, wx[i],     wy[i] - 1, wx[i + 1],     wy[i + 1] - 1, COL_NG_BLACK);
        draw_gline_masked(px, stride, w, h, scale, map_cx, wx[i],     wy[i] + 2, wx[i + 1],     wy[i + 1] + 2, COL_NG_BLACK);
    }
    for (int i = 2; i < 10; i++) {
        draw_gline_masked(px, stride, w, h, scale, map_cx, wx[i], wy[i] + 1, wx[i + 1], wy[i + 1] + 1, COL_NG_BASE_SH);
    }
    for (int i = 2; i < 10; i++) {
        draw_gline_masked(px, stride, w, h, scale, map_cx, wx[i], wy[i], wx[i + 1], wy[i + 1], COL_NG_WHITE);
    }

    /* 3. Subtle HR Zone accent immediately below the center-field white wall arc. */
    for (int lx = 0; lx < iw; lx++) {
        int gx = ix0 + lx;
        if (abs(gx - map_cx) > 16) continue;
        for (int ly = 0; ly < ih; ly++) {
            int gy = iy0 + ly;
            if (gy > 62) break;
            if (mask[ly * iw + lx]) {
                uint32_t hz = ((gx & 2) == 0) ? COL_NG_RED : COL_NG_GOLD;
                put_gpx(px, stride, w, h, scale, gx, gy + 1, hz);
                break;
            }
        }
    }
}

/* Hollow corner highlight ring around the native base bag during a throw (ball_kind == 2). */
static void draw_target_base_ring(uint32_t *px, int stride, int w, int h, int scale, int cx, int cy) {
    static const int8_t dx_o[16] = { -4,-3,-2, 2, 3, 4,  4, 4,  4, 3, 2,-2,-3,-4, -4,-4 };
    static const int8_t dy_o[16] = { -3,-4,-4,-4,-4,-3, -2, 2,  3, 4, 4, 4, 4, 3,  2,-2 };
    for (int i = 0; i < 16; i++) {
        put_gpx(px, stride, w, h, scale, cx + dx_o[i], cy + dy_o[i], COL_NG_RED);
    }
    static const int8_t dx_i[12] = { -3,-2, 2, 3,  3, 3,  3, 2,-2,-3, -3,-3 };
    static const int8_t dy_i[12] = { -3,-3,-3,-3, -2, 2,  3, 3, 3, 3,  2,-2 };
    for (int i = 0; i < 12; i++) {
        put_gpx(px, stride, w, h, scale, cx + dx_i[i], cy + dy_i[i], COL_NG_GOLD);
    }
}

/* Crisp 3x3 outlined marker (fielders). */
static void draw_marker_3x3(uint32_t *px, int stride, int w, int h, int scale,
                            int cx, int cy, uint32_t fg, uint32_t shine, int full_outline) {
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int adx = abs(dx), ady = abs(dy);
            if (adx <= 1 && ady <= 1) continue;
            if (!full_outline && (adx == 2 && ady == 2)) continue;
            if (adx == 2 && ady == 2) {
                put_gpx(px, stride, w, h, scale, cx + dx, cy + dy, COL_NG_BLACK);
            } else if ((adx == 2 && ady <= 1) || (ady == 2 && adx <= 1)) {
                put_gpx(px, stride, w, h, scale, cx + dx, cy + dy, COL_NG_BLACK);
            }
        }
    }
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            uint32_t c = fg;
            if (shine && dx == 0 && dy == 0 && full_outline) c = shine;
            else if (shine && dx == -1 && dy == -1 && !full_outline) c = shine;
            put_gpx(px, stride, w, h, scale, cx + dx, cy + dy, c);
        }
    }
}

void radar_draw(uint32_t *pixels, int stride, int scale, const radar_state_t *st) {
    if (!pixels || !st || !st->active || scale < 1 || scale > 8) return;
    int view_w = st->view_w > 0 ? st->view_w : RADAR_GAME_W;
    int view_margin = st->view_w > 0 ? st->view_margin : 0;
    int dx_off, sb_x0;
    if (view_w > RADAR_GAME_W && !st->hud_anchored) {
        /* 16:9 Centered: matches native 0x04B34A centered at 264 + 53 = 317. */
        dx_off = view_margin;
        sb_x0 = view_margin + 12;
    } else if (view_w > RADAR_GAME_W) {
        /* 16:9 Anchored: matches native 0x04B34A shifted +53 (+margin*2 from 4:3 origin) -> 370. */
        dx_off = view_margin * 2;
        sb_x0 = 12;
    } else {
        dx_off = 0;
        sb_x0 = 12;
    }
    int map_x0 = RADAR_X + dx_off;
    int map_cx = RADAR_DIAMOND_CX + dx_off;
    int w = view_w * scale;
    int h = RADAR_GAME_H * scale;

    /* 1. Extended outfield fan, foul lines, curved wall arc & HR Zone anchored to native diamond. */
    draw_anchored_outfield(pixels, stride, w, h, scale, map_x0, map_cx, dx_off);

    /* Base coordinates anchored to native 0x04B34A base bags. */
    static const int16_t base_x[4] = { 0x700, 0x900, 0x700, 0x500 };
    static const int16_t base_y[4] = { 0xF00, 0xD00, 0xB00, 0xD00 };
    int bx[4], by[4];
    for (int i = 0; i < 4; i++) {
        radar_map_point(base_x[i], base_y[i], &bx[i], &by[i]);
        bx[i] += dx_off;
    }

    /* 2. Subtle dashed camera viewport rectangle (skips native diamond pixels). */
    int vx0, vy0, vx1, vy1;
    radar_map_point((int16_t)(st->cam_x - view_margin), (int16_t)(st->cam_y * 2), &vx0, &vy0);
    radar_map_point((int16_t)(st->cam_x - view_margin + view_w), (int16_t)((st->cam_y + RADAR_GAME_H) * 2), &vx1, &vy1);
    vx0 = clamp_int(vx0 + dx_off, map_x0 + 2, map_x0 + RADAR_W - 3);
    vx1 = clamp_int(vx1 + dx_off, map_x0 + 2, map_x0 + RADAR_W - 3);
    vy0 = clamp_int(vy0, RADAR_Y + 2, RADAR_Y + RADAR_H - 3);
    vy1 = clamp_int(vy1, RADAR_Y + 2, RADAR_Y + RADAR_H - 3);
    draw_grect_dashed_outside_diamond(pixels, stride, w, h, scale, map_cx, vx0, vy0, vx1, vy1, COL_NG_WHITE, 160);

    /* 3. Throw-target base highlight bracket around the native base bag (only when throwing). */
    if (st->ball_kind == 2 && st->ball_target_base >= 0 && st->ball_target_base < 4) {
        int tgt = st->ball_target_base;
        draw_target_base_ring(pixels, stride, w, h, scale, bx[tgt], by[tgt]);
    }

    /* 4. Predicted landing spot 'X' for batted balls still in flight. */
    if (st->ball_kind == 1 && !st->ball_down) {
        int lx, ly;
        radar_map_point(st->land_x, st->land_y, &lx, &ly);
        lx += dx_off;
        for (int k = -2; k <= 2; k++) {
            put_gpx(pixels, stride, w, h, scale, lx + k, ly + k + 1, COL_NG_BLACK);
            put_gpx(pixels, stride, w, h, scale, lx + k, ly - k + 1, COL_NG_BLACK);
        }
        for (int k = -2; k <= 2; k++) {
            put_gpx(pixels, stride, w, h, scale, lx + k, ly + k, COL_NG_GOLD);
            put_gpx(pixels, stride, w, h, scale, lx + k, ly - k, COL_NG_GOLD);
        }
    }

    /* 5. Nine fielders (cyan; controlled/chaser gold with full black outline; white ring if holding ball).
     *    Runners are intentionally NOT redrawn — native animated runner sprites remain visible. */
    for (int i = 0; i < 9; i++) {
        int mx, my;
        radar_map_point(st->fielders[i].x, st->fielders[i].y, &mx, &my);
        int cx = mx + dx_off, cy = my;
        int is_ctrl = (i == st->controlled_idx);
        int is_chaser = is_ctrl || ((st->chaser_mask & (1u << i)) != 0);
        if (i == st->holder_idx) {
            for (int dy = -3; dy <= 3; dy++) {
                for (int dx = -3; dx <= 3; dx++) {
                    int adx = abs(dx), ady = abs(dy);
                    if ((adx == 3 && ady <= 1) || (ady == 3 && adx <= 1) || (adx == 2 && ady == 2)) {
                        put_gpx(pixels, stride, w, h, scale, cx + dx, cy + dy, COL_NG_WHITE);
                    }
                }
            }
        }
        draw_marker_3x3(pixels, stride, w, h, scale, cx, cy,
                        is_chaser ? COL_NG_GOLD : COL_NG_FIELDER,
                        is_chaser ? COL_NG_WHITE : 0,
                        is_ctrl ? 1 : 0);
    }

    /* 6. Baseball on top (2x2 white core with red 4-neighbor rim, matching native sprite). */
    {
        int mx, my;
        radar_map_point(st->ball_x, st->ball_y, &mx, &my);
        int bx0 = mx + dx_off, by0 = my;
        put_gpx(pixels, stride, w, h, scale, bx0,     by0 - 1, COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0 + 1, by0 - 1, COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0 - 1, by0,     COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0 + 2, by0,     COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0 - 1, by0 + 1, COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0 + 2, by0 + 1, COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0,     by0 + 2, COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0 + 1, by0 + 2, COL_NG_RED);
        put_gpx(pixels, stride, w, h, scale, bx0,     by0,     COL_NG_WHITE);
        put_gpx(pixels, stride, w, h, scale, bx0 + 1, by0,     COL_NG_WHITE);
        put_gpx(pixels, stride, w, h, scale, bx0,     by0 + 1, COL_NG_WHITE);
        put_gpx(pixels, stride, w, h, scale, bx0 + 1, by0 + 1, COL_NG_WHITE);
    }

    /* 7. On-screen controlled fielder caret. */
    if (st->controlled_idx >= 0 && st->controlled_idx < 9) {
        int sx, sy;
        radar_project_screen(st->fielders[st->controlled_idx].x, st->fielders[st->controlled_idx].y, 0,
                             st->cam_x, st->cam_y, &sx, &sy);
        sx += view_margin;
        if (sx >= 4 && sx <= view_w - 4 && sy >= 4 && sy <= RADAR_GAME_H - 4) {
            float cx = (float)(sx * scale);
            float cy = (float)((sy - 26) * scale);
            if (cy < 4.0f * (float)scale) cy = 4.0f * (float)scale;
            float hs = 3.5f * (float)scale;
            float p = (float)scale;
            draw_filled_tri(pixels, stride, w, h,
                            cx, cy + hs + p, cx - hs - p, cy - hs * 0.6f - p, cx + hs + p, cy - hs * 0.6f - p,
                            COL_DARK_ALPHA, 225);
            draw_filled_tri(pixels, stride, w, h,
                            cx, cy + hs, cx - hs, cy - hs * 0.6f, cx + hs, cy - hs * 0.6f,
                            COL_NG_GOLD, 255);
        }
    }

    /* 8. Off-screen fielder edge markers (avoiding exact Scoreboard & Field Map positions). */
    for (int i = 0; i < 9; i++) {
        int is_ctrl = (i == st->controlled_idx);
        int is_chaser = st->human_defense && ((st->chaser_mask & (1u << i)) != 0);
        if (!is_ctrl && !is_chaser) continue;
        int sx, sy, ex, ey;
        float ux, uy;
        radar_project_screen(st->fielders[i].x, st->fielders[i].y, 0, st->cam_x, st->cam_y, &sx, &sy);
        sx += view_margin;
        if (edge_marker_view(sx, sy, view_w, sb_x0, map_cx, &ex, &ey, &ux, &uy)) {
            draw_edge_arrow(pixels, stride, w, h, scale, ex, ey, ux, uy, 6.0f, COL_NG_GOLD, k_pos_glyph_char[i]);
        }
    }

    int cand[9];
    int cd2[9];
    int ncand = 0;
    for (int i = 0; i < 9; i++) {
        int is_ctrl = (i == st->controlled_idx);
        int is_chaser = st->human_defense && ((st->chaser_mask & (1u << i)) != 0);
        if (is_ctrl || is_chaser) continue;
        int sx, sy, ex, ey;
        float ux, uy;
        radar_project_screen(st->fielders[i].x, st->fielders[i].y, 0, st->cam_x, st->cam_y, &sx, &sy);
        sx += view_margin;
        if (!edge_marker_view(sx, sy, view_w, sb_x0, map_cx, &ex, &ey, &ux, &uy)) continue;
        int ddx = sx - view_w / 2;
        int ddy = sy - RADAR_GAME_H / 2;
        cand[ncand] = i;
        cd2[ncand] = ddx * ddx + ddy * ddy;
        ncand++;
    }
    for (int i = 1; i < ncand; i++) {
        int ci = cand[i], di = cd2[i], j = i - 1;
        while (j >= 0 && cd2[j] > di) {
            cand[j + 1] = cand[j];
            cd2[j + 1] = cd2[j];
            j--;
        }
        cand[j + 1] = ci;
        cd2[j + 1] = di;
    }
    int limit = ncand < 3 ? ncand : 3;
    for (int k = 0; k < limit; k++) {
        int i = cand[k];
        int sx, sy, ex, ey;
        float ux, uy;
        radar_project_screen(st->fielders[i].x, st->fielders[i].y, 0, st->cam_x, st->cam_y, &sx, &sy);
        sx += view_margin;
        if (edge_marker_view(sx, sy, view_w, sb_x0, map_cx, &ex, &ey, &ux, &uy)) {
            draw_edge_arrow(pixels, stride, w, h, scale, ex, ey, ux, uy, 4.0f, COL_NG_FIELDER, 0);
        }
    }
}
