/* Pure-C 3-digit scoreboard arithmetic and digit formatting. */
#pragma once
#include <stdint.h>

uint8_t  scoreboard_add_runs(uint8_t cur, uint8_t add);
uint16_t scoreboard_sprite_tile(uint8_t runs);
int      scoreboard_is_walkoff(uint8_t half_inning, uint8_t vis, uint8_t home);
int      scoreboard_digits(uint8_t runs, int out[3]);
uint16_t scoreboard_inning_offset(uint8_t half_inning);
