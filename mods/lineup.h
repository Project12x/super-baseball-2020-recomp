/* lineup.h — live RAM access for batting order and defensive position reordering. */
#pragma once
#include "lineup_logic.h"

typedef struct {
    uint8_t roster_idx;
    int     field_pos;          /* 0..8 or -1 */
    char    name[9];
    int     avg;                /* e.g. 292 for .292 */
    int     hr;
    int     is_robot;
} lineup_entry_t;

typedef struct {
    int            valid;
    int            is_cpu;
    int            next_slot;   /* pa % 9 */
    int            cur_slot;    /* team+$44 */
    lineup_entry_t entries[LINEUP_SLOTS];
} lineup_view_t;

int  lineup_available(void);
int  lineup_ball_live(void);
int  lineup_read(int side, lineup_view_t *out);
int  lineup_swap_batting_live(int side, int slot_a, int slot_b);
int  lineup_swap_pos_live(int side, int pos_a, int pos_b);

/* Headless CLI testing helpers */
int  lineup_args(int *argc, char **argv);
void lineup_frame(long frame);
