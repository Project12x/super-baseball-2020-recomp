/* widescreen_logic.c — pure-C 16:9 widescreen (426x224) math. */
#include "widescreen_logic.h"

int wide_is_gameplay_map(uint32_t ptr, uint16_t w, uint16_t h) {
    if (ptr == 0x068C40u && w == 224u && h == 144u) return 1; /* overhead fielding */
    if (ptr == 0x078840u && w == 60u  && h == 28u)  return 1; /* batting stadium */
    return 0;
}

/* Matches r_00B2A2 with horizontal screen bounds expanded by `margin` each side. */
int wide_cull_visible(int16_t sx, int16_t sy, int16_t pad_r, int16_t pad_l,
                      int16_t pad_t, int16_t pad_b, int margin) {
    int hi_x = 320 + margin + (int)pad_r;
    int lo_x = -margin - (int)pad_l;
    if ((int)sx > hi_x || (int)sx < lo_x) return 0;
    int hi_y = 0x1F0 + (int)pad_b;
    int lo_y = 0x110 - (int)pad_t;
    if ((int)sy > hi_y || (int)sy < lo_y) return 0;
    return 1;
}

/* Computes VRAM slot (0..31), map column index, and SCB4 X register for a wing column. */
void wide_wing_column(uint16_t cam_x, int col_off, int *out_slot,
                      int *out_map_col, uint16_t *out_scb4) {
    int base_col = (int)(cam_x >> 4);
    int map_col = base_col + col_off;
    int px = (-(int)(cam_x & 15u) + col_off * 16) & 0x1FF;
    if (out_slot)    *out_slot    = map_col & 31;
    if (out_map_col) *out_map_col = map_col;
    if (out_scb4)    *out_scb4    = (uint16_t)(px << 7);
}

/* Matches r_00AFE6: bit 15 -> flip bit b0, bit 14 -> flip bit b1, palette in high byte. */
void wide_decode_map_tile(uint16_t word, uint8_t pal, uint8_t b0, uint8_t b1,
                          uint16_t toff, uint16_t *tile_lo, uint16_t *attr_hi) {
    uint16_t tile = (uint16_t)((word & 0x3FFFu) + toff);
    uint16_t attr = (uint16_t)((uint16_t)pal << 8);
    if (word & 0x8000u) attr |= (uint16_t)(1u << (b0 & 15u));
    if (word & 0x4000u) attr |= (uint16_t)(1u << (b1 & 15u));
    if (tile_lo) *tile_lo = tile;
    if (attr_hi) *attr_hi = attr;
}

/* Maps an LSPC 9-bit X coordinate into widescreen output space [0, 512). */
int wide_screen_x(int lspc_x, int margin) {
    return (lspc_x + margin) & 0x1FF;
}

/* Horizontal shift (in 1x game pixels) for queued gameplay HUD sprites in 16:9. */
int wide_hud_sprite_shift(uint16_t prio, uint32_t desc_addr, int *out_mask_bit) {
    if (out_mask_bit) *out_mask_bit = 0;
    if (prio == 0x6000u) {
        switch (desc_addr) {
        case 0x04B28Au: /* EN scoreboard */
        case 0x020F3Au: /* JP scoreboard */
            if (out_mask_bit) *out_mask_bit = WIDE_HUD_SCORE;
            return -WIDE_MARGIN;
        case 0x04B2F2u: /* batter card */
            if (out_mask_bit) *out_mask_bit = WIDE_HUD_BATTER;
            return -WIDE_MARGIN;
        case 0x04B2BAu: /* pitcher card */
            if (out_mask_bit) *out_mask_bit = WIDE_HUD_PITCHER;
            return WIDE_MARGIN;
        case 0x04B32Au: /* count box */
            if (out_mask_bit) *out_mask_bit = WIDE_HUD_COUNT;
            return WIDE_MARGIN;
        case 0x04B34Au: /* base diamond */
            if (out_mask_bit) *out_mask_bit = WIDE_HUD_DIAMOND;
            return WIDE_MARGIN;
        default:
            return 0;
        }
    }
    if (prio == 0x6001u) {
        switch (desc_addr) {
        case 0x04B362u: /* on-base runner icons on base diamond (ROM table 0x003906, $1000B3 set) */
        case 0x04B36Cu:
        case 0x04B376u:
        case 0x04B380u:
        case 0x04B38Au: /* running runner icons on base diamond (ROM table 0x003906, $1000B2) */
        case 0x04B394u:
        case 0x04B39Eu:
        case 0x04B3A8u:
            if (out_mask_bit) *out_mask_bit = WIDE_HUD_DIAMOND;
            return WIDE_MARGIN;
        default:
            return 0;
        }
    }
    return 0;
}

/* Horizontal shift (in 1x game pixels) for Fix Layer HUD cells when anchored. */
int wide_hud_fix_shift(int col, int row, int hud_mask) {
    if (!hud_mask) return 0;
    if ((hud_mask & WIDE_HUD_SCORE) && col >= 2 && col <= 8 && row >= 4 && row <= 11)
        return -WIDE_MARGIN;
    if ((hud_mask & WIDE_HUD_BATTER) && col >= 2 && col <= 9 &&
        ((row >= 24 && row <= 28) || (row >= 14 && row <= 17)))
        return -WIDE_MARGIN;
    if ((hud_mask & WIDE_HUD_PITCHER) && col >= 30 && col <= 37 && row >= 3 && row <= 8)
        return WIDE_MARGIN;
    if ((hud_mask & WIDE_HUD_COUNT) && col >= 32 && col <= 35 && row >= 25 && row <= 27)
        return WIDE_MARGIN;
    return 0;
}
