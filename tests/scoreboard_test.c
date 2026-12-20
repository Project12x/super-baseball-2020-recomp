/* Pure-C tests for 3-digit scoreboard logic (mods/scoreboard_logic.c). */
#include "scoreboard_logic.h"
#include <stdio.h>

static int s_fail;
static int s_pass;

static void check(int cond, const char *msg) {
    if (cond) {
        s_pass++;
    } else {
        fprintf(stderr, "FAIL: %s\n", msg);
        s_fail++;
    }
}

int main(void) {
    /* 1. Run addition across 99 and saturation at 255. */
    check(scoreboard_add_runs(99, 1) == 100, "99 + 1 = 100");
    check(scoreboard_add_runs(100, 4) == 104, "100 + 4 = 104");
    check(scoreboard_add_runs(250, 10) == 255, "250 + 10 saturates at 255");
    check(scoreboard_add_runs(0, 0) == 0, "0 + 0 = 0");

    /* 2. Sprite tile clamping keeps stadium scoreboard index valid. */
    check(scoreboard_sprite_tile(0) == 0x18BEu, "tile 0");
    check(scoreboard_sprite_tile(99) == 0x18BEu + 99u, "tile 99");
    check(scoreboard_sprite_tile(105) == 0x18BEu + 99u, "tile 105 clamped to 99");
    check(scoreboard_sprite_tile(255) == 0x18BEu + 99u, "tile 255 clamped to 99");

    /* 3. Digit formatting. */
    int d[3];
    check(scoreboard_digits(0, d) == 1 && d[0] == -1 && d[1] == -1 && d[2] == 0, "digits(0)");
    check(scoreboard_digits(9, d) == 1 && d[0] == -1 && d[1] == -1 && d[2] == 9, "digits(9)");
    check(scoreboard_digits(10, d) == 2 && d[0] == -1 && d[1] == 1 && d[2] == 0, "digits(10)");
    check(scoreboard_digits(99, d) == 2 && d[0] == -1 && d[1] == 9 && d[2] == 9, "digits(99)");
    check(scoreboard_digits(100, d) == 3 && d[0] == 1 && d[1] == 0 && d[2] == 0, "digits(100)");
    check(scoreboard_digits(105, d) == 3 && d[0] == 1 && d[1] == 0 && d[2] == 5, "digits(105)");
    check(scoreboard_digits(199, d) == 3 && d[0] == 1 && d[1] == 9 && d[2] == 9, "digits(199)");
    check(scoreboard_digits(255, d) == 3 && d[0] == 2 && d[1] == 5 && d[2] == 5, "digits(255)");

    /* 4. Walk-off checks with scores > 99. */
    check(scoreboard_is_walkoff(0x0E, 100, 105) == 0, "top 8th not walk-off");
    check(scoreboard_is_walkoff(0x10, 100, 105) == 0, "top 9th not walk-off");
    check(scoreboard_is_walkoff(0x11, 100, 100) == 0, "bottom 9th tie not walk-off");
    check(scoreboard_is_walkoff(0x11, 100, 101) == 1, "bottom 9th home ahead is walk-off");
    check(scoreboard_is_walkoff(0x13, 120, 123) == 1, "bottom 10th home ahead is walk-off");

    /* 5. Inning table offset matches r_00EFA8. */
    check(scoreboard_inning_offset(0x00) == 0, "top 1st -> 0");
    check(scoreboard_inning_offset(0x01) == 2, "bot 1st -> 2");
    check(scoreboard_inning_offset(0x10) == 48, "top 9th -> 48");
    check(scoreboard_inning_offset(0x11) == 50, "bot 9th -> 50");
    check(scoreboard_inning_offset(0x14) == 0, "top 11th wraps mod 10 -> 0");

    printf("scoreboard_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
