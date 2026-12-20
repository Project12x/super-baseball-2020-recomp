/* switcher_test.c — unit tests for mods/switcher_logic.c */
#include "switcher_logic.h"
#include <stdio.h>
#include <string.h>

static int g_checks, g_fails;

static void check(int cond, const char *name) {
    g_checks++;
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fails++;
    }
}

static switch_play_t make_field(void) {
    switch_play_t p;
    memset(&p, 0, sizeof(p));
    /* Standard ballpark layout */
    const int16_t xs[9] = { 0x700, 0x700, 0x900, 0x800, 0x500, 0x600, 0x400, 0x700, 0xA00 };
    const int16_t ys[9] = { 0xCF0, 0xF00, 0xD00, 0xB80, 0xD00, 0xB80, 0x900, 0x700, 0x900 };
    for (int i = 0; i < 9; i++) {
        p.f[i].x = xs[i];
        p.f[i].y = ys[i];
        p.f[i].routine = 0x6A34u;
        p.f[i].base_idx = -1;
    }
    return p;
}

int main(void) {
    /* 1. Routine classification helpers. */
    check(switcher_is_player_chaser(0xF72Eu) == 1, "F72E is player chaser");
    check(switcher_is_player_chaser(0xF8D6u) == 1, "F8D6 is player chaser");
    check(switcher_is_player_chaser(0x104FFu) == 1, "104FF is player chaser");
    check(switcher_is_player_chaser(0x10698u) == 0, "CPU chaser not player chaser");
    check(switcher_is_player_chaser(0x6A34u) == 0, "standing not player chaser");
    check(switcher_is_busy_anim(0xFA76u) == 1, "FA76 is busy anim");
    check(switcher_is_busy_anim(0xF9B8u) == 0, "F9B8 is not busy anim");

    /* 2. Cycles cleanly through top nearest candidates around a ball to LF/CF gap. */
    {
        switch_play_t p = make_field();
        p.target_x = 0x500;
        p.target_y = 0x800;
        p.current = 6; /* LF */
        p.f[6].routine = 0xF8D6u;
        uint16_t mask = 0;

        int n1 = switcher_pick_next(&p, &mask);
        check(n1 == 7, "first switch picks CF (next nearest)");
        p.current = n1;
        p.visited_mask = mask;

        int n2 = switcher_pick_next(&p, &mask);
        check(n2 == 5, "second switch picks SS");
        p.current = n2;
        p.visited_mask = mask;

        int n3 = switcher_pick_next(&p, &mask);
        check(n3 == 3, "third switch picks 2B");
        p.current = n3;
        p.visited_mask = mask;

        /* After pool exhausted, wraps cleanly back to nearest != current (LF). */
        int n4 = switcher_pick_next(&p, &mask);
        check(n4 != p.current && (n4 == 6 || n4 == 7 || n4 == 5 || n4 == 4), "wrap picks valid pool fielder != current");
    }

    /* 3. Skips fielders currently in busy jump/dive animation. */
    {
        switch_play_t p = make_field();
        p.target_x = 0x500;
        p.target_y = 0x800;
        p.current = 6; /* LF */
        p.f[7].routine = 0xFA80u; /* CF mid-dive */
        uint16_t mask = 0;
        int n1 = switcher_pick_next(&p, &mask);
        check(n1 == 5, "skips busy CF and picks SS");
    }

    /* 4. Target routine selection: on-screen -> F8D6, off-screen -> F72E (air) or F7E2 (down). */
    {
        int16_t cam_x = 0x500, cam_y = 0x300;
        /* On screen: fx=0x580 (sx=0x80=128), fy=0x700 (fy/2=0x380, sy=0x80=128). */
        check(switcher_target_routine(0x580, 0x700, cam_x, cam_y, 0) == SWITCH_RTN_ONSCREEN, "on-screen gets F8D6");
        /* Off screen: fx=0x900 (sx=1024). */
        check(switcher_target_routine(0x900, 0x700, cam_x, cam_y, 0) == SWITCH_RTN_CHASE_AIR, "off-screen air gets F72E");
        check(switcher_target_routine(0x900, 0x700, cam_x, cam_y, 1) == SWITCH_RTN_CHASE_LOOSE, "off-screen loose gets F7E2");
    }

    printf("[switcher_test] %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
