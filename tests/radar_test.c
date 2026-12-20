/* radar_test.c — unit tests for src/radar_logic.c (diamond-anchored field map) */
#include "radar_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks, g_fails;

static void check(int cond, const char *name) {
    g_checks++;
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fails++;
    }
}

int main(void) {
    /* 1. Anchored projection hits exact native 0x04B34A base bags and bounds outfield walls. */
    {
        int hx, hy, bx1, by1, bx2, by2, bx3, by3;
        radar_map_point(0x700, 0xF00, &hx, &hy);
        radar_map_point(0x900, 0xD00, &bx1, &by1);
        radar_map_point(0x700, 0xB00, &bx2, &by2);
        radar_map_point(0x500, 0xD00, &bx3, &by3);
        check(hx == 264 && hy == 124, "Home anchored at (264, 124)");
        check(bx1 == 290 && by1 == 112, "1B anchored at (290, 112)");
        check(bx2 == 264 && by2 == 100, "2B anchored at (264, 100)");
        check(bx3 == 238 && by3 == 112, "3B anchored at (238, 112)");

        int lfx, lfy, cfx, cfy, rfx, rfy;
        radar_map_point(0x140, 0x940, &lfx, &lfy);
        radar_map_point(0x700, 0x300, &cfx, &cfy);
        radar_map_point(0xCC0, 0x940, &rfx, &rfy);
        check(lfx >= RADAR_X + 2 && lfx < bx3, "LF pole inside left bound");
        check(rfx <= RADAR_X + RADAR_W - 3 && rfx > bx1, "RF pole inside right bound");
        check(cfx == 264 && cfy == 52, "CF wall centered at (264, 52)");
        check(cfy >= RADAR_Y + 2 && lfy == rfy, "outfield poles symmetric and inside top bound");

        /* Clamping out-of-bounds long balls. */
        int cx, cy;
        radar_map_point(-0x500, 0x2000, &cx, &cy);
        check(cx == RADAR_X + 2 && cy == RADAR_Y + RADAR_H - 3, "out-of-bounds clamped cleanly");
    }

    /* 2. Screen projection formula matches verified game formula. */
    {
        int sx, sy;
        radar_project_screen(1802, 3100, 0, 1680, 1272, &sx, &sy);
        check(sx == 122 && sy == 278, "screen projection matches empirical pitcher coords");
    }

    /* 3. Edge markers: on-screen returns 0; off-screen avoids scoreboard & anchored field map. */
    {
        int ex, ey;
        float dx, dy;
        check(radar_edge_marker(160, 112, &ex, &ey, &dx, &dy) == 0, "center is on-screen");
        check(radar_edge_marker(800, 180, &ex, &ey, &dx, &dy) == 1 && ex == 312 && dx > 0.9f,
              "right off-screen marker below diamond");
        check(radar_edge_marker(800, 112, &ex, &ey, &dx, &dy) == 1 &&
              !(ex >= 210 && ex <= 318 && ey >= 44 && ey <= 134),
              "right off-screen marker avoids anchored field map");
        check(radar_edge_marker(-300, -200, &ex, &ey, &dx, &dy) == 1 && !(ex >= 8 && ex < 76 && ey < 92),
              "top-left marker avoids scoreboard");
    }

    /* 4. radar_draw() renders outfield extension while keeping native diamond interior untouched. */
    {
        static uint32_t buf[640 * 448];
        memset(buf, 0, sizeof(buf));
        radar_state_t st;
        memset(&st, 0, sizeof(st));
        st.active = 0;
        radar_draw(buf, 640, 2, &st);
        int any = 0;
        for (int i = 0; i < 640 * 448; i++) if (buf[i]) any = 1;
        check(any == 0, "inactive radar draws nothing");

        st.active = 1;
        st.cam_x = 1680;
        st.cam_y = 1272;
        st.ball_kind = 1;
        st.ball_x = 0x720;
        st.ball_y = 0xB00;
        st.land_x = 0x720;
        st.land_y = 0x600;
        st.holder_idx = -1;
        st.controlled_idx = 7; /* off-screen CF */
        st.chaser_mask = (1u << 7);
        st.human_defense = 1;
        const int16_t xs[9] = { 0x700, 0x700, 0x900, 0x800, 0x500, 0x600, 0x400, 0x700, 0xA00 };
        const int16_t ys[9] = { 0xCF0, 0xF00, 0xD00, 0xB80, 0xD00, 0xB80, 0x900, 0x600, 0x900 };
        for (int i = 0; i < 9; i++) { st.fielders[i].x = xs[i]; st.fielders[i].y = ys[i]; }
        st.runners[0].active = 1; st.runners[0].x = 0x820; st.runners[0].y = 0xDD0;

        radar_draw(buf, 640, 2, &st);
        int inside_map = 0, outside_map = 0;
        int has_white = 0, has_black = 0;
        for (int y = 0; y < 448; y++) {
            for (int x = 0; x < 640; x++) {
                uint32_t c = buf[y * 640 + x];
                if (!c) continue;
                int in_box = (x >= RADAR_X * 2 && x < (RADAR_X + RADAR_W) * 2 &&
                              y >= RADAR_Y * 2 && y < (RADAR_Y + RADAR_H) * 2);
                if (in_box) {
                    inside_map++;
                    if (c == 0xFFFFFFFFu) has_white = 1;
                    if (c == 0xFF040404u) has_black = 1;
                } else {
                    outside_map++;
                }
            }
        }
        check(inside_map > 300, "floating back-wall field map rendered at 2x");
        check(outside_map > 20, "off-screen arrows rendered outside field map");
        check(has_white && has_black, "white wall arc and black outline present");
        /* Open outfield interior and side-wall midpoint stay completely transparent (0). */
        check(buf[76 * 2 * 640 + (264 - 16) * 2] == 0, "outfield interior left completely transparent");
        check(buf[99 * 2 * 640 + (264 - 40) * 2] == 0, "no side wall drawn between 3B and LF pole");
        /* Clear pixel along native 3B-Home path must stay untouched (0). */
        check(buf[117 * 2 * 640 + (264 - 13) * 2] == 0, "native diamond interior pixel left untouched");
        /* Pitcher and stationary basemen hidden from the diamond; outfielders LF/CF visible. */
        check(buf[111 * 2 * 640 + 264 * 2] == 0 &&
              buf[124 * 2 * 640 + 264 * 2] == 0 &&
              buf[112 * 2 * 640 + 290 * 2] == 0 &&
              buf[112 * 2 * 640 + 238 * 2] == 0,
              "pitcher, catcher, 1B and 3B hidden from diamond");
        check(buf[88 * 2 * 640 + 238 * 2] == 0xFF38D8FFu &&
              buf[70 * 2 * 640 + 264 * 2] == 0xFFFFFFFFu,
              "outfielders LF (cyan) and controlled CF (white shine) rendered");
    }

    /* 5. Widescreen Centered (cx=317) vs Anchored (cx=370) CF wall alignment checks. */
    {
        static uint32_t wbuf[852 * 448];
        radar_state_t st;
        memset(&st, 0, sizeof(st));
        st.active = 1;
        st.view_w = 426;
        st.view_margin = 53;
        st.hud_anchored = 0;
        memset(wbuf, 0, sizeof(wbuf));
        radar_draw(wbuf, 852, 2, &st);
        check(wbuf[52 * 2 * 852 + 317 * 2] == 0xFFFFFFFFu,
              "16:9 centered CF wall aligns at (317, 52)");

        st.hud_anchored = 1;
        memset(wbuf, 0, sizeof(wbuf));
        radar_draw(wbuf, 852, 2, &st);
        check(wbuf[52 * 2 * 852 + 370 * 2] == 0xFFFFFFFFu,
              "16:9 anchored CF wall aligns at (370, 52)");
    }

    printf("[radar_test] %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
