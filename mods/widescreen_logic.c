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
