/* radar_test.c — unit tests for src/radar_logic.c */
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
    /* 1. Radar mapping stays inside the inner panel and preserves orientation. */
    {
        int hx, hy, bx2, by2, fx1, fy1, fx3, fy3;
        radar_map_point(0x700, 0xF00, &hx, &hy);
        radar_map_point(0x700, 0xB00, &bx2, &by2);
        radar_map_point(0x900, 0xD00, &fx1, &fy1);
        radar_map_point(0x500, 0xD00, &fx3, &fy3);
        check(hx >= RADAR_X + 4 && hx <= RADAR_X + RADAR_W - 5, "home X inside radar");
        check(hy >= RADAR_Y + 4 && hy <= RADAR_Y + RADAR_H - 5, "home Y inside radar");
        check(by2 < hy, "2B above home");
        check(fx1 > hx && fx3 < hx, "1B right of home, 3B left of home");
        check(fy1 == fy3, "1B and 3B aligned vertically");

        /* Clamping out-of-bounds long balls. */
        int cx, cy;
        radar_map_point(-0x500, 0x2000, &cx, &cy);
        check(cx == RADAR_X + 4 && cy == RADAR_Y + RADAR_H - 5, "out-of-bounds clamped cleanly");
    }

    /* 2. Screen projection formula matches verified game formula. */
    {
        int sx, sy;
        radar_project_screen(1802, 3100, 0, 1680, 1272, &sx, &sy);
        check(sx == 122 && sy == 278, "screen projection matches empirical pitcher coords");
    }

    /* 3. Edge markers: on-screen returns 0; off-screen avoids scoreboard & radar boxes. */
    {
        int ex, ey;
        float dx, dy;
        check(radar_edge_marker(160, 112, &ex, &ey, &dx, &dy) == 0, "center is on-screen");
        check(radar_edge_marker(800, 112, &ex, &ey, &dx, &dy) == 1 && ex == 312 && dx > 0.9f, "right off-screen marker");
        check(radar_edge_marker(-300, -200, &ex, &ey, &dx, &dy) == 1 && !(ex >= 8 && ex < 76 && ey < 92),
              "top-left marker avoids scoreboard");
        check(radar_edge_marker(600, -200, &ex, &ey, &dx, &dy) == 1 && !(ex >= RADAR_X - 4 && ey < RADAR_Y + RADAR_H + 4),
              "top-right marker avoids radar");
    }

    /* 4. radar_draw() renders pixels inside radar box & off-screen arrow, and is no-op when inactive. */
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
        int inside_radar = 0, outside_radar = 0;
        for (int y = 0; y < 448; y++) {
            for (int x = 0; x < 640; x++) {
                if (!buf[y * 640 + x]) continue;
                int in_box = (x >= RADAR_X * 2 && x < (RADAR_X + RADAR_W) * 2 &&
                              y >= RADAR_Y * 2 && y < (RADAR_Y + RADAR_H) * 2);
                if (in_box) inside_radar++;
                else outside_radar++;
            }
        }
        check(inside_radar > 1000, "radar box rendered at 2x");
        check(outside_radar > 20, "off-screen arrows rendered outside radar box");
        /* Confirm native Neo Geo HUD panel red border & blue interior colors exist. */
        int has_red = 0, has_blue = 0, has_turf = 0;
        for (int y = RADAR_Y * 2; y < (RADAR_Y + RADAR_H) * 2; y++) {
            for (int x = RADAR_X * 2; x < (RADAR_X + RADAR_W) * 2; x++) {
                uint32_t c = buf[y * 640 + x];
                if (c == 0xFFFF0404u) has_red = 1;
                if (c == 0xFF0404FFu) has_blue = 1;
                if (c == 0xFF04C644u) has_turf = 1;
            }
        }
        check(has_red && has_blue && has_turf, "native Neo Geo HUD red border, blue grid, and green turf present");
    }

    /* 5. Widescreen Centered vs Anchored placement checks. */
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
        check(wbuf[(RADAR_Y + 1) * 2 * 852 + (RADAR_X + 53 + 2) * 2] == 0xFFFF0404u,
              "16:9 centered field map aligns at RADAR_X + 53");

        st.hud_anchored = 1;
        memset(wbuf, 0, sizeof(wbuf));
        radar_draw(wbuf, 852, 2, &st);
        check(wbuf[(RADAR_Y + 1) * 2 * 852 + (426 - RADAR_W - 8 + 2) * 2] == 0xFFFF0404u,
              "16:9 anchored field map aligns at right corner");
    }

    printf("[radar_test] %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
