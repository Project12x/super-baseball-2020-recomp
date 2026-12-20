/* lineup_logic.c — pure-C rules for batting order and defensive position swaps. */
#include "lineup_logic.h"

static const char *const k_pos_names[LINEUP_POS_COUNT] = {
    "P", "C", "1B", "2B", "3B", "SS", "LF", "CF", "RF"
};

const char *lineup_pos_name(int pos) {
    if (pos < 0 || pos >= LINEUP_POS_COUNT) return "?";
    return k_pos_names[pos];
}

int lineup_find_field_pos(const uint8_t field[LINEUP_POS_COUNT], uint8_t roster_idx) {
    if (!field) return -1;
    for (int i = 0; i < LINEUP_POS_COUNT; i++) {
        if (field[i] == roster_idx) return i;
    }
    return -1;
}

int lineup_swap_batting(uint8_t batting[LINEUP_SLOTS], int slot_a, int slot_b) {
    if (!batting) return 0;
    if (slot_a < 0 || slot_a >= LINEUP_SLOTS || slot_b < 0 || slot_b >= LINEUP_SLOTS) return 0;
    if (slot_a == slot_b) return 0;
    uint8_t tmp = batting[slot_a];
    batting[slot_a] = batting[slot_b];
    batting[slot_b] = tmp;
    return 1;
}

int lineup_swap_positions(uint8_t field[LINEUP_POS_COUNT], int pos_a, int pos_b) {
    if (!field) return 0;
    /* Position 0 (P) is locked: only roster slots 0..3 have pitcher stamina/tables. */
    if (pos_a < 1 || pos_a >= LINEUP_POS_COUNT || pos_b < 1 || pos_b >= LINEUP_POS_COUNT) return 0;
    if (pos_a == pos_b) return 0;
    uint8_t tmp = field[pos_a];
    field[pos_a] = field[pos_b];
    field[pos_b] = tmp;
    return 1;
}

void lineup_decode_name(const uint8_t raw8[8], char out[9]) {
    if (!out) return;
    if (!raw8) { out[0] = 0; return; }
    int last = -1;
    for (int i = 0; i < 8; i++) {
        uint8_t b = raw8[i];
        char c = (b >= 32 && b < 127) ? (char)b : '?';
        out[i] = c;
        if (c != ' ') last = i;
    }
    out[last + 1] = 0;
}

int lineup_calc_avg(uint8_t raw_avg) {
    return 150 + (int)raw_avg;
}
