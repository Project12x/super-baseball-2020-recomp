/* widescreen_logic.h — pure-C 16:9 widescreen (426x224) geometry & tile helpers. */
#pragma once
#include <stdint.h>

#define WIDE_W      426
#define WIDE_H      224
#define WIDE_MARGIN 53

#define WIDE_HUD_SCORE   (1 << 0)
#define WIDE_HUD_BATTER  (1 << 1)
#define WIDE_HUD_PITCHER (1 << 2)
#define WIDE_HUD_COUNT   (1 << 3)
#define WIDE_HUD_DIAMOND (1 << 4)

int  wide_is_gameplay_map(uint32_t ptr, uint16_t w, uint16_t h);
int  wide_cull_visible(int16_t sx, int16_t sy, int16_t pad_r, int16_t pad_l,
                       int16_t pad_t, int16_t pad_b, int margin);
void wide_wing_column(uint16_t cam_x, int col_off, int *out_slot,
                      int *out_map_col, uint16_t *out_scb4);
void wide_decode_map_tile(uint16_t word, uint8_t pal, uint8_t b0, uint8_t b1,
                          uint16_t toff, uint16_t *tile_lo, uint16_t *attr_hi);
int  wide_screen_x(int lspc_x, int margin);
int  wide_hud_sprite_shift(uint16_t prio, uint32_t desc_addr, int *out_mask_bit);
int  wide_hud_fix_shift(int col, int row, int hud_mask);
