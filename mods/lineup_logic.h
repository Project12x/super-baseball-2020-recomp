/* lineup_logic.h — pure-C batting order and defensive position reordering (#11). */
#pragma once
#include <stdint.h>

#define LINEUP_SLOTS     9
#define LINEUP_POS_COUNT 9

/* pos: 0=P, 1=C, 2=1B, 3=2B, 4=3B, 5=SS, 6=LF, 7=CF, 8=RF */
const char *lineup_pos_name(int pos);
int  lineup_find_field_pos(const uint8_t field[LINEUP_POS_COUNT], uint8_t roster_idx);
int  lineup_swap_batting(uint8_t batting[LINEUP_SLOTS], int slot_a, int slot_b);
int  lineup_swap_positions(uint8_t field[LINEUP_POS_COUNT], int pos_a, int pos_b);
void lineup_decode_name(const uint8_t raw8[8], char out[9]);
int  lineup_calc_avg(uint8_t raw_avg);
