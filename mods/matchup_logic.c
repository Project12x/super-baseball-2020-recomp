/* matchup_logic.c — allows picking any two of the 12 teams across both leagues
 * in 1P vs 2P exhibition games. */
#include "matchup_logic.h"

int matchup_team_id(matchup_pick_t p) {
    return (int)((p.league & 1u) * 6u + (p.slot % 6u));
}

/* Neo Geo pad edge bits matching r_015340:
 *   bit 0 (0x01): UP
 *   bit 1 (0x02): DOWN
 *   bit 2 (0x04): LEFT
 *   bit 3 (0x08): RIGHT
 * Returns 1 if selection changed, 0 otherwise. */
int matchup_step(matchup_pick_t cur, matchup_pick_t other, uint8_t input_edge, matchup_pick_t *out) {
    matchup_pick_t next;
    next.slot = (uint8_t)(cur.slot % 6u);
    next.league = (uint8_t)(cur.league & 1u);
    matchup_pick_t orig = next;
    other.slot = (uint8_t)(other.slot % 6u);
    other.league = (uint8_t)(other.league & 1u);

    if (input_edge & 0x08u) {
        next.slot = (uint8_t)((next.slot + 1u) % 6u);
        if (next.league == other.league && next.slot == other.slot) {
            next.slot = (uint8_t)((next.slot + 1u) % 6u);
        }
    } else if (input_edge & 0x04u) {
        next.slot = (uint8_t)((next.slot + 5u) % 6u);
        if (next.league == other.league && next.slot == other.slot) {
            next.slot = (uint8_t)((next.slot + 5u) % 6u);
        }
    } else if (input_edge & 0x03u) {
        next.league ^= 1u;
        if (next.league == other.league && next.slot == other.slot) {
            next.slot = (uint8_t)((next.slot + 1u) % 6u);
        }
    } else {
        if (out) *out = orig;
        return 0;
    }

    if (out) *out = next;
    return (next.slot != orig.slot || next.league != orig.league) ? 1 : 0;
}
