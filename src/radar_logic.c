/* radar_logic.c — Neo Geo-styled fielding Field Map & off-screen edge markers.
 * Extends the game's existing base-running diamond graphic and HUD panel style
 * (rounded red/black frame, 2x2 blue-dot grid, bright turf, HR Zone wall, dirt
 * apron, extended white base paths and crisp outlined markers) on the 1x pixel grid. */
#include "radar_logic.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Sampled 2020 Super Baseball Neo Geo HUD & stadium palette (ARGB8888: 0xAARRGGBB). */
#define COL_NG_BLACK    0x040404u
#define COL_NG_RED      0xFF0404u
#define COL_NG_BLUE     0x0404FFu
#define COL_NG_TURF     0x04C644u
#define COL_NG_TURF_DK  0x04A438u
#define COL_NG_DIRT     0xFFA504u
#define COL_NG_DIRT_DK  0xFF7504u
#define COL_NG_WHITE    0xFFFFFFu
#define COL_NG_BASE_SH  0xAEAEAEu
#define COL_NG_GOLD     0xFFE604u
#define COL_NG_RUNNER   0xFF4C04u
#define COL_NG_FIELDER  0x38D8FFu
#define COL_DARK_ALPHA  0x080C0Au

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

static void draw_gline(uint32_t *px, int stride, int w, int h, int scale,
                       int x0, int y0, int x1, int y1, uint32_t rgb) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_gpx(px, stride, w, h, scale, x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_gline_outlined(uint32_t *px, int stride, int w, int h, int scale,
                                int x0, int y0, int x1, int y1, uint32_t fg, uint32_t out_col) {
    draw_gline(px, stride, w, h, scale, x0 - 1, y0, x1 - 1, y1, out_col);
    draw_gline(px, stride, w, h, scale, x0 + 1, y0, x1 + 1, y1, out_col);
    draw_gline(px, stride, w, h, scale, x0, y0 - 1, x1, y1 - 1, out_col);
    draw_gline(px, stride, w, h, scale, x0, y0 + 1, x1, y1 + 1, out_col);
    draw_gline(px, stride, w, h, scale, x0, y0, x1, y1, fg);
}

static void draw_grect_dashed(uint32_t *px, int stride, int w, int h, int scale,
                              int x0, int y0, int x1, int y1, uint32_t rgb) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int x = x0; x <= x1; x++) {
        if (((x + y0) & 1) == 0) put_gpx(px, stride, w, h, scale, x, y0, rgb);
        if (((x + y1) & 1) == 0) put_gpx(px, stride, w, h, scale, x, y1, rgb);
    }
    for (int y = y0; y <= y1; y++) {
        if (((x0 + y) & 1) == 0) put_gpx(px, stride, w, h, scale, x0, y, rgb);
        if (((x1 + y) & 1) == 0) put_gpx(px, stride, w, h, scale, x1, y, rgb);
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
    int x_lo = RADAR_X + 4, x_hi = RADAR_X + RADAR_W - 5;
    int y_lo = RADAR_Y + 4, y_hi = RADAR_Y + RADAR_H - 5;
    int mx = x_lo + ((int)fx - RADAR_FIELD_X_MIN) * (x_hi - x_lo) / (RADAR_FIELD_X_MAX - RADAR_FIELD_X_MIN);
    int my = y_lo + ((int)fy - RADAR_FIELD_Y_MIN) * (y_hi - y_lo) / (RADAR_FIELD_Y_MAX - RADAR_FIELD_Y_MIN);
    if (rx) *rx = clamp_int(mx, x_lo, x_hi);
    if (ry) *ry = clamp_int(my, y_lo, y_hi);
}

void radar_project_screen(int16_t fx, int16_t fy, int16_t fz, int16_t cam_x, int16_t cam_y, int *sx, int *sy) {
    if (sx) *sx = (int)fx - (int)cam_x;
    if (sy) *sy = ((int)fy >> 1) - ((int)fz >> 1) - (int)cam_y;
}

static int edge_marker_view(int sx, int sy, int view_w, int sb_x0, int radar_x,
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
    /* Push out of top-right Field Map [radar_x-4 .. radar_x+RADAR_W+4] x [0..RADAR_Y+RADAR_H+4]. */
    int rm_x0 = radar_x - 4, rm_x1 = radar_x + RADAR_W + 4, rm_y1 = RADAR_Y + RADAR_H + 4;
    if (mx >= rm_x0 && mx <= rm_x1 && my < rm_y1) {
        if (rm_y1 - my <= mx - rm_x0) my = rm_y1 + 4;
        else mx = rm_x0 - 4;
    }

    if (ex) *ex = mx;
    if (ey) *ey = my;
    if (dx) *dx = ux;
    if (dy) *dy = uy;
    return 1;
}

int radar_edge_marker(int sx, int sy, int *ex, int *ey, float *dx, float *dy) {
    return edge_marker_view(sx, sy, RADAR_GAME_W, 12, RADAR_X, ex, ey, dx, dy);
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

/* Draws the Neo Geo-style rounded red/black frame + 2x2 blue-dot grid matching the Scoreboard. */
static void draw_hud_panel(uint32_t *px, int stride, int w, int h, int scale, int rx, int ry, int rw, int rh) {
    for (int ly = 0; ly < rh; ly++) {
        for (int lx = 0; lx < rw; lx++) {
            int cx = (lx == 0 || lx == rw - 1);
            int cy = (ly == 0 || ly == rh - 1);
            if (cx && cy) continue; /* rounded outer corners */
            uint32_t col;
            if (cx || cy) {
                col = COL_NG_BLACK;
            } else if (lx == 1 || lx == rw - 2 || ly == 1 || ly == rh - 2) {
                col = COL_NG_RED;
            } else if ((lx == 2 && (ly == 2 || ly == rh - 3)) ||
                       (lx == rw - 3 && (ly == 2 || ly == rh - 3))) {
                col = COL_NG_RED; /* crisp inner corner bevel */
            } else {
                col = (((lx & 1) == 0) && ((ly & 1) == 0)) ? COL_NG_BLACK : COL_NG_BLUE;
            }
            put_gpx(px, stride, w, h, scale, rx + lx, ry + ly, col);
        }
    }
}

/* Draws the filled stadium field (outfield turf, mowing stripes, HR Zone wall, dirt apron, mound). */
static void draw_field_surface(uint32_t *px, int stride, int w, int h, int scale, int radar_x, int dx_off,
                               const int bx[4], const int by[4], int mdx, int mdy) {
    static const int16_t poly_x[10] = {
        0x700, 0x140, 0x220, 0x380, 0x540, 0x700, 0x8C0, 0xA80, 0xBE0, 0xCC0
    };
    static const int16_t poly_y[10] = {
        0xF40, 0x940, 0x6A0, 0x480, 0x360, 0x300, 0x360, 0x480, 0x6A0, 0x940
    };
    int wx[10], wy[10];
    for (int i = 0; i < 10; i++) {
        radar_map_point(poly_x[i], poly_y[i], &wx[i], &wy[i]);
        wx[i] += dx_off;
    }

    int ix0 = radar_x + 3, ix1 = radar_x + RADAR_W - 4;
    int iy0 = RADAR_Y + 3, iy1 = RADAR_Y + RADAR_H - 4;
    int iw = ix1 - ix0 + 1, ih = iy1 - iy0 + 1;
    uint8_t mask[80 * 80];
    memset(mask, 0, sizeof(mask));
    for (int y = iy0; y <= iy1; y++) {
        for (int x = ix0; x <= ix1; x++) {
            if (point_in_poly(x, y, wx, wy, 10)) {
                mask[(y - iy0) * iw + (x - ix0)] = 1;
            }
        }
    }

    /* 1. Black outer contour around fair-field silhouette for high contrast over blue dot grid. */
    for (int ly = 0; ly < ih; ly++) {
        for (int lx = 0; lx < iw; lx++) {
            if (mask[ly * iw + lx]) continue;
            int adj = (lx > 0 && mask[ly * iw + (lx - 1)]) ||
                      (lx + 1 < iw && mask[ly * iw + (lx + 1)]) ||
                      (ly > 0 && mask[(ly - 1) * iw + lx]) ||
                      (ly + 1 < ih && mask[(ly + 1) * iw + lx]);
            if (adj) put_gpx(px, stride, w, h, scale, ix0 + lx, iy0 + ly, COL_NG_BLACK);
        }
    }

    /* 2. Turf fill with alternating mowing stripes + orange infield dirt apron. */
    int hx = bx[0], hy = by[0];
    int center_x = bx[0];
    int cf_lo_x = center_x - 16, cf_hi_x = center_x + 16;
    for (int ly = 0; ly < ih; ly++) {
        int gy = iy0 + ly;
        for (int lx = 0; lx < iw; lx++) {
            if (!mask[ly * iw + lx]) continue;
            int gx = ix0 + lx;
            uint32_t col = (((lx / 4) & 1) == 0) ? COL_NG_TURF : COL_NG_TURF_DK;

            /* Outfield warning track / Home Run Zone band along top boundary pixels. */
            int is_top_edge = (ly == 0 || !mask[(ly - 1) * iw + lx]) ||
                              (ly > 1 && !mask[(ly - 2) * iw + lx] && gy < by[2] - 8);
            int is_side_edge = (lx == 0 || !mask[ly * iw + (lx - 1)]) ||
                               (lx + 1 >= iw || !mask[ly * iw + (lx + 1)]);
            if (is_top_edge && gy < by[2] - 2) {
                if (gx >= cf_lo_x && gx <= cf_hi_x) {
                    col = ((gx & 2) == 0) ? COL_NG_RED : COL_NG_GOLD; /* Home Run Zone wall */
                } else {
                    col = COL_NG_DIRT_DK; /* LF/RF warning track */
                }
            } else if (!is_side_edge) {
                /* Subtle infield dirt arc near bases & home plate dirt circle. */
                int ddx = gx - hx, ddy = gy - hy;
                int dist_h2 = ddx * ddx + ddy * ddy;
                int dmx = gx - mdx, dmy = gy - mdy;
                int dist_m2 = dmx * dmx + dmy * dmy;
                if (dist_h2 <= 25) {
                    col = (dist_h2 <= 16) ? COL_NG_DIRT : COL_NG_DIRT_DK;
                } else if (gy >= by[2] - 2 && gy <= by[0] + 1) {
                    /* Soft orange infield base-path skirt just around the diamond perimeter. */
                    int dx_c = abs(gx - mdx), dy_c = abs(gy - mdy);
                    int manh = dx_c + dy_c;
                    if (manh >= 8 && manh <= 12) col = COL_NG_DIRT;
                    else if (dist_m2 <= 6) col = (dist_m2 <= 2) ? COL_NG_DIRT : COL_NG_DIRT_DK;
                }
            }
            put_gpx(px, stride, w, h, scale, gx, gy, col);
        }
    }

    /* 3. Crisp Home Run Zone top highlight pixel & mound center. */
    put_gpx(px, stride, w, h, scale, mdx, mdy, COL_NG_DIRT);
    put_gpx(px, stride, w, h, scale, mdx - 1, mdy, COL_NG_DIRT_DK);
    put_gpx(px, stride, w, h, scale, mdx + 1, mdy, COL_NG_DIRT_DK);
}

static void draw_base_bag(uint32_t *px, int stride, int w, int h, int scale, int cx, int cy, int is_tgt) {
    uint32_t rim = is_tgt ? COL_NG_RED : COL_NG_BLACK;
    uint32_t fill = is_tgt ? COL_NG_GOLD : COL_NG_WHITE;
    uint32_t shade = is_tgt ? COL_NG_DIRT : COL_NG_BASE_SH;
    int r = is_tgt ? 2 : 1;
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int adx = abs(dx), ady = abs(dy);
            if (adx == r + 1 && ady == r + 1) continue; /* rounded diamond bag */
            if (adx <= r && ady <= r) {
                put_gpx(px, stride, w, h, scale, cx + dx, cy + dy, (dx == r || dy == r) ? shade : fill);
            } else {
                put_gpx(px, stride, w, h, scale, cx + dx, cy + dy, rim);
            }
        }
    }
}

/* Crisp 3x3 outlined marker (runners, fielders). */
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
    int radar_x, sb_x0;
    if (view_w > RADAR_GAME_W && !st->hud_anchored) {
        /* 16:9 Centered: align with centered 4:3 HUD coordinates inside 426px frame. */
        radar_x = RADAR_X + view_margin;
        sb_x0 = view_margin + 12;
    } else if (view_w > RADAR_GAME_W) {
        /* 16:9 Anchored: hug outer corners. */
        radar_x = view_w - RADAR_W - 8;
        sb_x0 = 12;
    } else {
        radar_x = RADAR_X;
        sb_x0 = 12;
    }
    int dx_off = radar_x - RADAR_X;
    int w = view_w * scale;
    int h = RADAR_GAME_H * scale;

    /* 1. Native Neo Geo rounded red/black HUD panel with 2x2 blue-dot grid. */
    draw_hud_panel(pixels, stride, w, h, scale, radar_x, RADAR_Y, RADAR_W, RADAR_H);

    /* Base coordinates in 1x game pixels. */
    static const int16_t base_x[4] = { 0x700, 0x900, 0x700, 0x500 };
    static const int16_t base_y[4] = { 0xF00, 0xD00, 0xB00, 0xD00 };
    int bx[4], by[4];
    for (int i = 0; i < 4; i++) {
        radar_map_point(base_x[i], base_y[i], &bx[i], &by[i]);
        bx[i] += dx_off;
    }
    int mdx, mdy;
    radar_map_point(0x700, 0xCF0, &mdx, &mdy);
    mdx += dx_off;

    /* 2. Filled field extending the base-running diamond graphic. */
    draw_field_surface(pixels, stride, w, h, scale, radar_x, dx_off, bx, by, mdx, mdy);

    /* 3. Extended crisp white base-running diamond with black outline. */
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        draw_gline_outlined(pixels, stride, w, h, scale, bx[i], by[i], bx[j], by[j], COL_NG_WHITE, COL_NG_BLACK);
    }

    /* 4. Camera viewport rectangle (dashed 1x white, clamped to inner panel). */
    int vx0, vy0, vx1, vy1;
    radar_map_point((int16_t)(st->cam_x - view_margin), (int16_t)(st->cam_y * 2), &vx0, &vy0);
    radar_map_point((int16_t)(st->cam_x - view_margin + view_w), (int16_t)((st->cam_y + RADAR_GAME_H) * 2), &vx1, &vy1);
    vx0 = clamp_int(vx0 + dx_off, radar_x + 3, radar_x + RADAR_W - 4);
    vx1 = clamp_int(vx1 + dx_off, radar_x + 3, radar_x + RADAR_W - 4);
    vy0 = clamp_int(vy0, RADAR_Y + 3, RADAR_Y + RADAR_H - 4);
    vy1 = clamp_int(vy1, RADAR_Y + 3, RADAR_Y + RADAR_H - 4);
    draw_grect_dashed(pixels, stride, w, h, scale, vx0, vy0, vx1, vy1, COL_NG_WHITE);

    /* 5. Base bags (native white/shaded, gold with red rim when targeted by a throw). */
    for (int i = 0; i < 4; i++) {
        int is_tgt = (st->ball_kind == 2 && st->ball_target_base == i);
        draw_base_bag(pixels, stride, w, h, scale, bx[i], by[i], is_tgt);
    }

    /* 6. Predicted landing spot 'X' for batted balls still in flight. */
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

    /* 7. Active baserunners (vivid red-orange replacing the floating runner icons). */
    for (int i = 0; i < 4; i++) {
        if (!st->runners[i].active) continue;
        int mx, my;
        radar_map_point(st->runners[i].x, st->runners[i].y, &mx, &my);
        draw_marker_3x3(pixels, stride, w, h, scale, mx + dx_off, my, COL_NG_RUNNER, COL_NG_WHITE, 0);
    }

    /* 8. Nine fielders (cyan; controlled/chaser gold with full black outline; white ring if holding ball). */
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

    /* 9. Baseball on top (2x2 white core with red 4-neighbor rim, matching native sprite). */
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

    /* 10. On-screen controlled fielder caret. */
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

    /* 11. Off-screen fielder edge markers (avoiding exact Scoreboard & Field Map positions). */
    for (int i = 0; i < 9; i++) {
        int is_ctrl = (i == st->controlled_idx);
        int is_chaser = st->human_defense && ((st->chaser_mask & (1u << i)) != 0);
        if (!is_ctrl && !is_chaser) continue;
        int sx, sy, ex, ey;
        float ux, uy;
        radar_project_screen(st->fielders[i].x, st->fielders[i].y, 0, st->cam_x, st->cam_y, &sx, &sy);
        sx += view_margin;
        if (edge_marker_view(sx, sy, view_w, sb_x0, radar_x, &ex, &ey, &ux, &uy)) {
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
        if (!edge_marker_view(sx, sy, view_w, sb_x0, radar_x, &ex, &ey, &ux, &uy)) continue;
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
        if (edge_marker_view(sx, sy, view_w, sb_x0, radar_x, &ex, &ey, &ux, &uy)) {
            draw_edge_arrow(pixels, stride, w, h, scale, ex, ey, ux, uy, 4.0f, COL_NG_FIELDER, 0);
        }
    }
}
