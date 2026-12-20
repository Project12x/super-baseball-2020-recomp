/* widescreen_test.c — unit tests for pure-C 16:9 widescreen helpers. */
#include "widescreen_logic.h"
#include <stdio.h>

static int s_pass, s_fail;
#define CHECK(cond, msg) do { \
    if (cond) s_pass++; \
    else { fprintf(stderr, "FAIL: %s\n", msg); s_fail++; } \
} while (0)

int main(void) {
    /* Map detection */
    CHECK(wide_is_gameplay_map(0x068C40u, 224, 144) == 1, "fielding map recognized");
    CHECK(wide_is_gameplay_map(0x078840u, 60, 28) == 1, "batting map recognized");
    CHECK(wide_is_gameplay_map(0x07AA60u, 32, 32) == 0, "other map rejected");
    CHECK(wide_is_gameplay_map(0x068C40u, 60, 28) == 0, "wrong dims rejected");

    /* Culling boundaries */
    CHECK(wide_cull_visible(160, 0x180, 16, 16, 16, 16, 0) == 1, "center visible at margin 0");
    CHECK(wide_cull_visible(-40, 0x180, 0, 0, 0, 0, 0) == 0, "left wing culled at margin 0");
    CHECK(wide_cull_visible(-40, 0x180, 0, 0, 0, 0, 53) == 1, "left wing visible at margin 53");
    CHECK(wide_cull_visible(-54, 0x180, 0, 0, 0, 0, 53) == 0, "just left of wing culled");
    CHECK(wide_cull_visible(360, 0x180, 0, 0, 0, 0, 0) == 0, "right wing culled at margin 0");
    CHECK(wide_cull_visible(360, 0x180, 0, 0, 0, 0, 53) == 1, "right wing visible at margin 53");
    CHECK(wide_cull_visible(374, 0x180, 0, 0, 0, 0, 53) == 0, "just right of wing culled");
    CHECK(wide_cull_visible(160, 0x100, 0, 0, 0, 0, 53) == 0, "above top culled");
    CHECK(wide_cull_visible(160, 0x200, 0, 0, 0, 0, 53) == 0, "below bottom culled");
    CHECK(wide_cull_visible(380, 0x180, 16, 0, 0, 0, 53) == 1, "pad_r extends right bound");
    CHECK(wide_cull_visible(-60, 0x180, 0, 16, 0, 0, 53) == 1, "pad_l extends left bound");

    /* Wing column math */
    int slot, map_col;
    uint16_t scb4;
    wide_wing_column(0x0140u, -1, &slot, &map_col, &scb4);
    CHECK(map_col == 19, "cam 0x140 col -1 -> map_col 19");
    CHECK(slot == 19, "map_col 19 -> slot 19");
    CHECK(scb4 == (uint16_t)(((-16) & 0x1FF) << 7), "col -1 at -16px mod 512");

    wide_wing_column(0x0145u, 21, &slot, &map_col, &scb4);
    CHECK(map_col == 41, "cam 0x145 col 21 -> map_col 41");
    CHECK(slot == 9, "map_col 41 wraps to slot 9");
    CHECK(scb4 == (uint16_t)(((21 * 16 - 5) & 0x1FF) << 7), "col 21 at 331px");

    /* Tile decode */
    uint16_t tlo, ahi;
    wide_decode_map_tile(0xA049u, 0x12u, 0, 1, 0, &tlo, &ahi);
    CHECK(tlo == 0x2049u, "tile_lo masks upper 2 bits");
    CHECK(ahi == 0x1201u, "bit 15 sets hflip bit 0 with pal 0x12");
    wide_decode_map_tile(0xC123u, 0x05u, 0, 1, 0x0010u, &tlo, &ahi);
    CHECK(tlo == 0x0133u, "tile_lo adds toff");
    CHECK(ahi == 0x0503u, "bits 15+14 set both flip bits");

    /* Screen X mapping */
    CHECK(wide_screen_x(0, 53) == 53, "x=0 maps to 53");
    CHECK(wide_screen_x(320, 53) == 373, "x=320 maps to 373");
    CHECK(wide_screen_x(459, 53) == 0, "x=-53 (459) maps to left edge 0");
    CHECK(wide_screen_x(511, 53) == 52, "x=-1 (511) maps to 52");

    /* HUD sprite shift */
    int bit = 0;
    CHECK(wide_hud_sprite_shift(0x6000u, 0x04B28Au, &bit) == -53 && bit == WIDE_HUD_SCORE, "EN scoreboard shifts left");
    CHECK(wide_hud_sprite_shift(0x6000u, 0x020F3Au, &bit) == -53 && bit == WIDE_HUD_SCORE, "JP scoreboard shifts left");
    CHECK(wide_hud_sprite_shift(0x6000u, 0x04B2F2u, &bit) == -53 && bit == WIDE_HUD_BATTER, "batter card shifts left");
    CHECK(wide_hud_sprite_shift(0x6000u, 0x04B2BAu, &bit) == 53 && bit == WIDE_HUD_PITCHER, "pitcher card shifts right");
    CHECK(wide_hud_sprite_shift(0x6000u, 0x04B32Au, &bit) == 53 && bit == WIDE_HUD_COUNT, "count box shifts right");
    CHECK(wide_hud_sprite_shift(0x6000u, 0x04B34Au, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "base diamond shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B362u, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "on-base runner icon 0 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B36Cu, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "on-base runner icon 1 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B376u, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "on-base runner icon 2 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B380u, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "on-base runner icon 3 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B38Au, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "running runner icon 0 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B394u, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "running runner icon 1 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B39Eu, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "running runner icon 2 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B3A8u, &bit) == 53 && bit == WIDE_HUD_DIAMOND, "running runner icon 3 shifts right");
    CHECK(wide_hud_sprite_shift(0x6001u, 0x04B28Au, &bit) == 0 && bit == 0, "wrong prio rejected");
    CHECK(wide_hud_sprite_shift(0x6000u, 0x04B38Au, &bit) == 0 && bit == 0, "runner icon wrong prio rejected");
    CHECK(wide_hud_sprite_shift(0x4AC0u, 0x038D66u, &bit) == 0 && bit == 0, "non-HUD sprite untouched");

    /* HUD Fix Layer shift */
    int all = WIDE_HUD_SCORE | WIDE_HUD_BATTER | WIDE_HUD_PITCHER | WIDE_HUD_COUNT | WIDE_HUD_DIAMOND;
    CHECK(wide_hud_fix_shift(4, 6, 0) == 0, "mask 0 shifts nothing");
    CHECK(wide_hud_fix_shift(2, 4, WIDE_HUD_SCORE) == -53, "score TL shifts left");
    CHECK(wide_hud_fix_shift(8, 11, WIDE_HUD_SCORE) == -53, "score BR shifts left");
    CHECK(wide_hud_fix_shift(1, 6, WIDE_HUD_SCORE) == 0, "col 1 untouched");
    CHECK(wide_hud_fix_shift(9, 6, WIDE_HUD_SCORE) == 0, "col 9 score untouched");
    CHECK(wide_hud_fix_shift(2, 24, WIDE_HUD_BATTER) == -53, "batter card TL shifts left");
    CHECK(wide_hud_fix_shift(9, 28, WIDE_HUD_BATTER) == -53, "batter card BR shifts left");
    CHECK(wide_hud_fix_shift(4, 15, WIDE_HUD_BATTER) == -53, "power-up badge shifts left");
    CHECK(wide_hud_fix_shift(10, 26, WIDE_HUD_BATTER) == 0, "col 10 untouched");
    CHECK(wide_hud_fix_shift(30, 3, WIDE_HUD_PITCHER) == 53, "pitcher TL shifts right");
    CHECK(wide_hud_fix_shift(37, 8, WIDE_HUD_PITCHER) == 53, "pitcher BR shifts right");
    CHECK(wide_hud_fix_shift(29, 5, WIDE_HUD_PITCHER) == 0, "col 29 untouched");
    CHECK(wide_hud_fix_shift(38, 5, WIDE_HUD_PITCHER) == 0, "col 38 untouched");
    CHECK(wide_hud_fix_shift(32, 25, WIDE_HUD_COUNT) == 53, "count TL shifts right");
    CHECK(wide_hud_fix_shift(35, 27, WIDE_HUD_COUNT) == 53, "count BR shifts right");
    CHECK(wide_hud_fix_shift(20, 15, all) == 0, "centered banner untouched");
    CHECK(wide_hud_fix_shift(4, 6, WIDE_HUD_BATTER) == 0, "score rect gated by WIDE_HUD_SCORE");

    printf("widescreen_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
