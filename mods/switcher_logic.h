/* switcher_logic.h — pure-C rules for manual fielder switching. */
#pragma once
#include <stdint.h>

#define SWITCH_NUM_FIELDERS 9
#define SWITCH_PLAYER_MIN   0x0000F700u
#define SWITCH_PLAYER_MAX   0x00010500u
#define SWITCH_BUSY_MIN     0x0000FA76u
#define SWITCH_BUSY_MAX     0x00010500u

#define SWITCH_RTN_CHASE_AIR   0x0000F72Eu
#define SWITCH_RTN_CHASE_LOOSE 0x0000F7E2u
#define SWITCH_RTN_ONSCREEN    0x0000F8D6u
#define SWITCH_RTN_RETURN      0x00006A5Cu

#define SWITCH_POOL_MIN_COUNT  4
#define SWITCH_POOL_MAX_COUNT  5
#define SWITCH_POOL_MAX_DIST   0x0400

typedef struct {
    int16_t  x, y;
    uint32_t routine;
    int16_t  base_idx;
    uint8_t  on_base;
    uint8_t  base_bit;
} switch_fielder_t;

typedef struct {
    switch_fielder_t f[SWITCH_NUM_FIELDERS];
    int16_t  target_x, target_y;
    int      current;       /* 0..8 or -1 */
    uint16_t visited_mask;  /* bitmask of fielders already cycled through this play */
} switch_play_t;

int      switcher_is_player_chaser(uint32_t routine);
int      switcher_is_busy_anim(uint32_t routine);
int      switcher_pick_next(const switch_play_t *p, uint16_t *next_visited_mask);
uint32_t switcher_target_routine(int16_t fx, int16_t fy, int16_t cam_x, int16_t cam_y, int ball_down);
