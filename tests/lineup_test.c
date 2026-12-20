/* lineup_test.c — unit tests for pure-C lineup reordering logic. */
#include "lineup_logic.h"
#include <stdio.h>
#include <string.h>

static int s_pass, s_fail;
#define CHECK(cond, msg) do { \
    if (cond) s_pass++; \
    else { fprintf(stderr, "FAIL: %s\n", msg); s_fail++; } \
} while (0)

int main(void) {
    /* Position names */
    CHECK(!strcmp(lineup_pos_name(0), "P"), "pos 0 is P");
    CHECK(!strcmp(lineup_pos_name(1), "C"), "pos 1 is C");
    CHECK(!strcmp(lineup_pos_name(2), "1B"), "pos 2 is 1B");
    CHECK(!strcmp(lineup_pos_name(5), "SS"), "pos 5 is SS");
    CHECK(!strcmp(lineup_pos_name(7), "CF"), "pos 7 is CF");
    CHECK(!strcmp(lineup_pos_name(8), "RF"), "pos 8 is RF");
    CHECK(!strcmp(lineup_pos_name(9), "?"), "pos 9 out of bounds");
    CHECK(!strcmp(lineup_pos_name(-1), "?"), "pos -1 out of bounds");

    /* Batting order swaps */
    uint8_t bat[9] = { 4, 5, 6, 7, 8, 9, 10, 11, 0 };
    CHECK(lineup_swap_batting(bat, 0, 3) == 1, "swap batting 0<->3 succeeds");
    CHECK(bat[0] == 7 && bat[3] == 4, "batting slots swapped");
    CHECK(lineup_swap_batting(bat, 2, 2) == 0, "swap same slot rejected");
    CHECK(lineup_swap_batting(bat, -1, 2) == 0, "swap negative slot rejected");
    CHECK(lineup_swap_batting(bat, 0, 9) == 0, "swap slot 9 rejected");
    CHECK(lineup_swap_batting(NULL, 0, 1) == 0, "swap NULL rejected");

    /* Bijection preserved */
    int seen[16] = { 0 };
    for (int i = 0; i < 9; i++) seen[bat[i]]++;
    int uniq = 1;
    for (int i = 0; i < 9; i++) if (seen[bat[i]] != 1) uniq = 0;
    CHECK(uniq, "batting order remains a bijection");

    /* Position swaps (pitcher pos 0 locked) */
    uint8_t fld[9] = { 0, 4, 5, 6, 7, 8, 9, 10, 11 };
    CHECK(lineup_swap_positions(fld, 0, 2) == 0, "pitcher pos 0 locked (a=0)");
    CHECK(lineup_swap_positions(fld, 3, 0) == 0, "pitcher pos 0 locked (b=0)");
    CHECK(lineup_swap_positions(fld, 2, 7) == 1, "swap 1B<->CF succeeds");
    CHECK(fld[2] == 10 && fld[7] == 5 && fld[0] == 0, "positions swapped, P untouched");
    CHECK(lineup_swap_positions(fld, 5, 5) == 0, "swap same position rejected");
    CHECK(lineup_swap_positions(fld, 1, 9) == 0, "swap pos 9 rejected");
    CHECK(lineup_find_field_pos(fld, 10) == 2, "find roster 10 at 1B (2)");
    CHECK(lineup_find_field_pos(fld, 5) == 7, "find roster 5 at CF (7)");
    CHECK(lineup_find_field_pos(fld, 0) == 0, "find roster 0 at P (0)");
    CHECK(lineup_find_field_pos(fld, 14) == -1, "bench player returns -1");

    /* Name decoding & AVG */
    const uint8_t n1[8] = { 'K','E','N','T',' ',' ',' ',' ' };
    char out[9];
    lineup_decode_name(n1, out);
    CHECK(!strcmp(out, "KENT"), "decode trims trailing spaces");
    const uint8_t n2[8] = { 'F','I','R','E','M','A','N',' ' };
    lineup_decode_name(n2, out);
    CHECK(!strcmp(out, "FIREMAN"), "decode 7-char name");
    const uint8_t n3[8] = { 'A', 0xFF, 'C', ' ', ' ', ' ', ' ', ' ' };
    lineup_decode_name(n3, out);
    CHECK(!strcmp(out, "A?C"), "decode replaces non-printable");
    CHECK(lineup_calc_avg(0x8E) == 292, "AVG 0x8E -> .292");
    CHECK(lineup_calc_avg(0) == 150, "AVG 0 -> .150");

    printf("lineup_test: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}
