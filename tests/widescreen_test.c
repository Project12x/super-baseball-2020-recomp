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

    printf("widescreen_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
