/* radar_logic.c — pure-C ARGB8888 renderer for the fielding radar and off-screen edge markers. */
#include "radar_logic.h"
#include <math.h>
#include <stdlib.h>

/* Color helpers (ARGB8888: 0xAARRGGBB). */
#define COL_BG        0x0C1612u
#define COL_BORDER    0x5A7A6Au
#define COL_LINE      0x4A6E5Au
#define COL_DIAMOND   0x82A68Eu
#define COL_VIEW      0xFFFFFFu
#define COL_BASE      0xE8ECEAu
#define COL_GOLD      0xFFE033u
#define COL_GOLD_BAG  0xFFD43Bu
#define COL_RUNNER    0xFF5A36u
#define COL_FIELDER   0x4FD1FFu
#define COL_BALL      0xFFFFFFu
#define COL_DARK      0x080C0Au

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

static void draw_line(uint32_t *px, int stride, int w, int h, int x0, int y0, int x1, int y1, uint32_t rgb, int alpha) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_px(px, stride, w, h, x0, y0, rgb, alpha);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_rect_outline(uint32_t *px, int stride, int w, int h, int x0, int y0, int x1, int y1, uint32_t rgb, int alpha) {
    draw_line(px, stride, w, h, x0, y0, x1, y0, rgb, alpha);
    draw_line(px, stride, w, h, x1, y0, x1, y1, rgb, alpha);
    draw_line(px, stride, w, h, x1, y1, x0, y1, rgb, alpha);
    draw_line(px, stride, w, h, x0, y1, x0, y0, rgb, alpha);
}

static void draw_dot(uint32_t *px, int stride, int w, int h, int cx, int cy, int r, uint32_t rgb, uint32_t outline) {
    if (outline) {
        int ro = r + 1;
        for (int dy = -ro; dy <= ro; dy++) {
            for (int dx = -ro; dx <= ro; dx++) {
                if (dx * dx + dy * dy <= ro * ro) {
                    put_px(px, stride, w, h, cx + dx, cy + dy, outline, 230);
                }
            }
        }
    }
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) {
                put_px(px, stride, w, h, cx + dx, cy + dy, rgb, 255);
            }
        }
    }
}

static void draw_ring(uint32_t *px, int stride, int w, int h, int cx, int cy, int r, uint32_t rgb) {
    int inner2 = (r - 1) * (r - 1);
    int outer2 = r * r + r;
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= inner2 && d2 <= outer2) {
                put_px(px, stride, w, h, cx + dx, cy + dy, rgb, 255);
            }
        }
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
    fill_rect(px, stride, w, h, x0 - scale, y0 - scale, gw + 2 * scale, gh + 2 * scale, COL_DARK, 190);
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

static int edge_marker_view(int sx, int sy, int view_w, int view_margin, int radar_x,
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

    /* Push out of top-left scoreboard [margin..margin+76] x [0..78]. */
    if (mx >= view_margin - 4 && mx < view_margin + 76 && my < 78) {
        if (78 - my <= (view_margin + 76) - mx) my = 82;
        else mx = view_margin + 80;
    }
    /* Push out of top-right radar [radar_x-4..view_w] x [0..82]. */
    if (mx > radar_x - 4 && my < 82) {
        if (82 - my <= mx - (radar_x - 4)) my = 86;
        else mx = radar_x - 8;
    }

    if (ex) *ex = mx;
    if (ey) *ey = my;
    if (dx) *dx = ux;
    if (dy) *dy = uy;
    return 1;
}

int radar_edge_marker(int sx, int sy, int *ex, int *ey, float *dx, float *dy) {
    return edge_marker_view(sx, sy, RADAR_GAME_W, 0, RADAR_X, ex, ey, dx, dy);
}

static void draw_outfield_arc(uint32_t *px, int stride, int w, int h, int scale, int dx_off) {
    /* Smooth polygonal outfield wall: LF foul pole -> LCF -> CF -> RCF -> RF foul pole. */
    static const int16_t wall_x[5] = { 0x140, 0x380, 0x700, 0xA80, 0xCC0 };
    static const int16_t wall_y[5] = { 0x940, 0x480, 0x300, 0x480, 0x940 };
    int wx[5], wy[5];
    for (int i = 0; i < 5; i++) {
        radar_map_point(wall_x[i], wall_y[i], &wx[i], &wy[i]);
        wx[i] = (wx[i] + dx_off) * scale;
        wy[i] *= scale;
    }
    for (int i = 0; i < 4; i++) {
        draw_line(px, stride, w, h, wx[i], wy[i], wx[i + 1], wy[i + 1], COL_LINE, 230);
    }
    /* Foul lines from home plate to foul poles. */
    int hx, hy;
    radar_map_point(0x700, 0xF00, &hx, &hy);
    hx = (hx + dx_off) * scale; hy *= scale;
    draw_line(px, stride, w, h, hx, hy, wx[0], wy[0], COL_LINE, 210);
    draw_line(px, stride, w, h, hx, hy, wx[4], wy[4], COL_LINE, 210);
}

static void draw_edge_arrow(uint32_t *px, int stride, int w, int h, int scale,
                            int ex, int ey, float ux, float uy,
                            float size_v, uint32_t rgb, char glyph) {
    float cx = (float)(ex * scale);
    float cy = (float)(ey * scale);
    float sz = size_v * (float)scale;
    float nx = -uy, ny = ux;

    /* Outer dark triangle for contrast, then crisp inner arrow. */
    float pad = (float)scale;
    float ox0 = cx + ux * (sz * 0.65f + pad), oy0 = cy + uy * (sz * 0.65f + pad);
    float ox1 = cx - ux * (sz * 0.55f + pad) + nx * (sz * 0.55f + pad);
    float oy1 = cy - uy * (sz * 0.55f + pad) + ny * (sz * 0.55f + pad);
    float ox2 = cx - ux * (sz * 0.55f + pad) - nx * (sz * 0.55f + pad);
    float oy2 = cy - uy * (sz * 0.55f + pad) - ny * (sz * 0.55f + pad);
    draw_filled_tri(px, stride, w, h, ox0, oy0, ox1, oy1, ox2, oy2, COL_DARK, 220);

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

void radar_draw(uint32_t *pixels, int stride, int scale, const radar_state_t *st) {
    if (!pixels || !st || !st->active || scale < 1 || scale > 8) return;
    int view_w = st->view_w > 0 ? st->view_w : RADAR_GAME_W;
    int view_margin = st->view_w > 0 ? st->view_margin : 0;
    int radar_x = view_w - RADAR_W - 8;
    int dx_off = radar_x - RADAR_X;
    int w = view_w * scale;
    int h = RADAR_GAME_H * scale;

    int rx0 = radar_x * scale, ry0 = RADAR_Y * scale;
    int rw = RADAR_W * scale, rh = RADAR_H * scale;

    /* 1. Translucent radar background and 1px border. */
    fill_rect(pixels, stride, w, h, rx0, ry0, rw, rh, COL_BG, 185);
    draw_rect_outline(pixels, stride, w, h, rx0, ry0, rx0 + rw - 1, ry0 + rh - 1, COL_BORDER, 235);

    /* 2. Outfield wall, foul lines, infield diamond, mound. */
    draw_outfield_arc(pixels, stride, w, h, scale, dx_off);

    static const int16_t base_x[4] = { 0x700, 0x900, 0x700, 0x500 };
    static const int16_t base_y[4] = { 0xF00, 0xD00, 0xB00, 0xD00 };
    int bx[4], by[4];
    for (int i = 0; i < 4; i++) {
        radar_map_point(base_x[i], base_y[i], &bx[i], &by[i]);
        bx[i] = (bx[i] + dx_off) * scale;
        by[i] *= scale;
    }
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        draw_line(pixels, stride, w, h, bx[i], by[i], bx[j], by[j], COL_DIAMOND, 230);
    }
    int mdx, mdy;
    radar_map_point(0x700, 0xCF0, &mdx, &mdy);
    draw_dot(pixels, stride, w, h, (mdx + dx_off) * scale, mdy * scale, (scale > 1) ? 1 : 0, COL_DIAMOND, 0);

    /* 3. Camera viewport rectangle in translucent white. */
    int vx0, vy0, vx1, vy1;
    radar_map_point((int16_t)(st->cam_x - view_margin), (int16_t)(st->cam_y * 2), &vx0, &vy0);
    radar_map_point((int16_t)(st->cam_x - view_margin + view_w), (int16_t)((st->cam_y + RADAR_GAME_H) * 2), &vx1, &vy1);
    draw_rect_outline(pixels, stride, w, h, (vx0 + dx_off) * scale, vy0 * scale, (vx1 + dx_off) * scale, vy1 * scale, COL_VIEW, 95);

    /* 4. Base squares (highlight target base in gold on throws). */
    for (int i = 0; i < 4; i++) {
        int is_tgt = (st->ball_kind == 2 && st->ball_target_base == i);
        int br = is_tgt ? (2 * scale) : scale;
        uint32_t col = is_tgt ? COL_GOLD_BAG : COL_BASE;
        fill_rect(pixels, stride, w, h, bx[i] - br, by[i] - br, br * 2 + 1, br * 2 + 1, col, 240);
    }

    /* 5. Predicted landing spot 'X' for batted balls still in flight. */
    if (st->ball_kind == 1 && !st->ball_down) {
        int lx, ly;
        radar_map_point(st->land_x, st->land_y, &lx, &ly);
        lx = (lx + dx_off) * scale; ly *= scale;
        int arm = 2 * scale;
        draw_line(pixels, stride, w, h, lx - arm, ly - arm, lx + arm, ly + arm, COL_GOLD, 245);
        draw_line(pixels, stride, w, h, lx - arm, ly + arm, lx + arm, ly - arm, COL_GOLD, 245);
    }

    /* 6. Active baserunners. */
    for (int i = 0; i < 4; i++) {
        if (!st->runners[i].active) continue;
        int mx, my;
        radar_map_point(st->runners[i].x, st->runners[i].y, &mx, &my);
        draw_dot(pixels, stride, w, h, (mx + dx_off) * scale, my * scale, scale, COL_RUNNER, COL_DARK);
    }

    /* 7. Nine fielders (cyan; controlled/chaser highlighted in gold; holder gets white ring). */
    for (int i = 0; i < 9; i++) {
        int mx, my;
        radar_map_point(st->fielders[i].x, st->fielders[i].y, &mx, &my);
        int cx = (mx + dx_off) * scale, cy = my * scale;
        int is_ctrl = (i == st->controlled_idx);
        int is_chaser = is_ctrl || ((st->chaser_mask & (1u << i)) != 0);
        int r = is_ctrl ? (scale + (scale >= 2 ? 1 : 0)) : scale;
        uint32_t col = is_chaser ? COL_GOLD : COL_FIELDER;
        draw_dot(pixels, stride, w, h, cx, cy, r, col, COL_DARK);
        if (i == st->holder_idx) {
            draw_ring(pixels, stride, w, h, cx, cy, r + scale, COL_BALL);
        }
    }

    /* 8. Ball dot on top. */
    {
        int mx, my;
        radar_map_point(st->ball_x, st->ball_y, &mx, &my);
        draw_dot(pixels, stride, w, h, (mx + dx_off) * scale, my * scale, (scale >= 2) ? (scale - 1) : 1, COL_BALL, COL_DARK);
    }

    /* 9. On-screen controlled fielder caret. */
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
                            COL_DARK, 220);
            draw_filled_tri(pixels, stride, w, h,
                            cx, cy + hs, cx - hs, cy - hs * 0.6f, cx + hs, cy - hs * 0.6f,
                            COL_GOLD, 255);
        }
    }

    /* 10. Off-screen fielder edge markers. */
    /* Always draw off-screen controlled fielder and human chasers in gold with glyph. */
    for (int i = 0; i < 9; i++) {
        int is_ctrl = (i == st->controlled_idx);
        int is_chaser = st->human_defense && ((st->chaser_mask & (1u << i)) != 0);
        if (!is_ctrl && !is_chaser) continue;
        int sx, sy, ex, ey;
        float ux, uy;
        radar_project_screen(st->fielders[i].x, st->fielders[i].y, 0, st->cam_x, st->cam_y, &sx, &sy);
        sx += view_margin;
        if (edge_marker_view(sx, sy, view_w, view_margin, radar_x, &ex, &ey, &ux, &uy)) {
            draw_edge_arrow(pixels, stride, w, h, scale, ex, ey, ux, uy, 6.0f, COL_GOLD, k_pos_glyph_char[i]);
        }
    }

    /* Draw up to 3 nearest off-screen non-chaser fielders in cyan (compact arrow). */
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
        if (!edge_marker_view(sx, sy, view_w, view_margin, radar_x, &ex, &ey, &ux, &uy)) continue;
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
        if (edge_marker_view(sx, sy, view_w, view_margin, radar_x, &ex, &ey, &ux, &uy)) {
            draw_edge_arrow(pixels, stride, w, h, scale, ex, ey, ux, uy, 4.0f, COL_FIELDER, 0);
        }
    }
}
