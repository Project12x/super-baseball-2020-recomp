/* scoreboard_logic.c — prevents 99-run clamping/wrap and formats 3-digit scores (0..255). */
#include "scoreboard_logic.h"

#define SCORE_TILE_BASE 0x18BEu

uint8_t scoreboard_add_runs(uint8_t cur, uint8_t add) {
    unsigned sum = (unsigned)cur + (unsigned)add;
    return (uint8_t)(sum > 255u ? 255u : sum);
}

uint16_t scoreboard_sprite_tile(uint8_t runs) {
    unsigned clamped = runs > 99u ? 99u : (unsigned)runs;
    return (uint16_t)(SCORE_TILE_BASE + clamped);
}

int scoreboard_is_walkoff(uint8_t half_inning, uint8_t vis, uint8_t home) {
    if (!(half_inning & 1u)) return 0;
    if ((half_inning >> 1) < 8u) return 0;
    return home > vis;
}

int scoreboard_digits(uint8_t runs, int out[3]) {
    if (runs >= 100u) {
        out[0] = (int)(runs / 100u);
        out[1] = (int)((runs / 10u) % 10u);
        out[2] = (int)(runs % 10u);
        return 3;
    }
    if (runs >= 10u) {
        out[0] = -1;
        out[1] = (int)(runs / 10u);
        out[2] = (int)(runs % 10u);
        return 2;
    }
    out[0] = -1;
    out[1] = -1;
    out[2] = (int)runs;
    return 1;
}

/* Exact replica of r_00EFA8 inning table offset (6 bytes per inning, +2 for bottom). */
uint16_t scoreboard_inning_offset(uint8_t half_inning) {
    uint16_t inn = (uint16_t)((half_inning >> 1) % 10u);
    return (uint16_t)(inn * 6u + ((half_inning & 1u) ? 2u : 0u));
}
