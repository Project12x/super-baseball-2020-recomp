/* lineup.c — reads/swaps live team batting order (+$6E) and field positions (+$77).
 * Uses 0 code hooks. */
#include "lineup.h"
#include <neogeorecomp/bus.h>
#include <stdio.h>
#include <string.h>

#define GAME_TASK          0x1043C8u
#define VISITORS           0x1043C0u
#define HOME               0x1043C4u
#define FIELDERS           0x10437Cu
#define VIEW_FLAGS         0x1000A2u   /* bit 0: demo */
#define BALL_KIND          0x1000BEu   /* 1 batted, 2 thrown, 4 pitched */
#define FIELDER_INIT_TABLE 0x002EF2u   /* 9 ROM longs: waiting handler per pos 0..8 */

#define TEAM_FLAGS         0x35u       /* bit 7: CPU */
#define TEAM_ROSTER_PTR    0x40u       /* -> 16 longs (player object ptrs) */
#define TEAM_CUR_SLOT      0x44u       /* u16 */
#define TEAM_PA            0x4Eu       /* u8 */
#define TEAM_BATTING       0x6Eu       /* 9 bytes: slot -> roster_idx */
#define TEAM_FIELDING      0x77u       /* 9 bytes: pos 0..8 -> roster_idx */

#define POBJ_BIO_PTR       0x58u
#define BIO_NAME_EN        8u
#define BIO_FLAGS          16u         /* bit 4: robot */
#define BIO_AVG            18u
#define BIO_HR             19u

static int s_log;
static struct { long frame; int side, a, b, is_pos, done; } s_cmds[16];
static int s_ncmds;

static int valid_ptr(uint32_t p) { return p >= 0x100000u && p < 0x10FE00u; }

static uint32_t team_ptr(int side) {
    if (side != 0 && side != 1) return 0;
    uint32_t p = ng_r32(side == 0 ? VISITORS : HOME);
    return valid_ptr(p) ? p : 0;
}

int lineup_available(void) {
    if (ng_r8(VIEW_FLAGS) & 0x01u) return 0;
    return valid_ptr(ng_r32(GAME_TASK)) && team_ptr(0) && team_ptr(1);
}

int lineup_ball_live(void) {
    uint16_t k = ng_r16(BALL_KIND);
    return k == 1u || k == 2u;
}

static void read_player_bio(uint32_t roster_arr, uint8_t idx, lineup_entry_t *e) {
    e->roster_idx = idx;
    e->name[0] = '?'; e->name[1] = 0;
    e->avg = 150; e->hr = 0; e->is_robot = 0;
    if (!valid_ptr(roster_arr) || idx >= 16u) return;
    uint32_t pobj = ng_r32(roster_arr + 4u * idx);
    if (!valid_ptr(pobj)) return;
    uint32_t bio = ng_r32(pobj + POBJ_BIO_PTR);
    if (bio == 0 || bio >= 0x200000u) return;
    uint8_t raw8[8];
    for (int k = 0; k < 8; k++) raw8[k] = ng_r8(bio + BIO_NAME_EN + (uint32_t)k);
    lineup_decode_name(raw8, e->name);
    e->is_robot = (ng_r8(bio + BIO_FLAGS) & 0x10u) != 0;
    e->avg = lineup_calc_avg(ng_r8(bio + BIO_AVG));
    e->hr = (int)ng_r8(bio + BIO_HR);
}

int lineup_read(int side, lineup_view_t *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    uint32_t team = team_ptr(side);
    if (!team) return 0;

    uint32_t roster = ng_r32(team + TEAM_ROSTER_PTR);
    if (!valid_ptr(roster)) return 0;

    uint8_t field[LINEUP_POS_COUNT];
    for (int i = 0; i < LINEUP_POS_COUNT; i++) field[i] = ng_r8(team + TEAM_FIELDING + (uint32_t)i);

    out->valid = 1;
    out->is_cpu = (ng_r8(team + TEAM_FLAGS) & 0x80u) != 0;
    out->cur_slot = (int)(ng_r16(team + TEAM_CUR_SLOT) % LINEUP_SLOTS);
    out->next_slot = (int)(ng_r8(team + TEAM_PA) % LINEUP_SLOTS);

    for (int i = 0; i < LINEUP_SLOTS; i++) {
        uint8_t r = ng_r8(team + TEAM_BATTING + (uint32_t)i);
        out->entries[i].field_pos = lineup_find_field_pos(field, r);
        read_player_bio(roster, r, &out->entries[i]);
    }
    return 1;
}

int lineup_swap_batting_live(int side, int slot_a, int slot_b) {
    uint32_t team = team_ptr(side);
    if (!team) return 0;
    uint8_t bat[LINEUP_SLOTS];
    for (int i = 0; i < LINEUP_SLOTS; i++) bat[i] = ng_r8(team + TEAM_BATTING + (uint32_t)i);
    if (!lineup_swap_batting(bat, slot_a, slot_b)) return 0;
    ng_w8(team + TEAM_BATTING + (uint32_t)slot_a, bat[slot_a]);
    ng_w8(team + TEAM_BATTING + (uint32_t)slot_b, bat[slot_b]);
    if (s_log) {
        fprintf(stderr, "[lineup] side=%d swap batting slots %d<->%d (roster %u<->%u)\n",
                side, slot_a, slot_b, bat[slot_b], bat[slot_a]);
    }
    return 1;
}

int lineup_swap_pos_live(int side, int pos_a, int pos_b) {
    if (lineup_ball_live()) return 0;
    uint32_t task = ng_r32(GAME_TASK);
    uint32_t team = team_ptr(side);
    if (!valid_ptr(task) || !team) return 0;

    uint8_t field[LINEUP_POS_COUNT];
    for (int i = 0; i < LINEUP_POS_COUNT; i++) field[i] = ng_r8(team + TEAM_FIELDING + (uint32_t)i);
    if (!lineup_swap_positions(field, pos_a, pos_b)) return 0;

    ng_w8(team + TEAM_FIELDING + (uint32_t)pos_a, field[pos_a]);
    ng_w8(team + TEAM_FIELDING + (uint32_t)pos_b, field[pos_b]);

    /* If this team is currently defending and no ball is live, update active fielders now. */
    int half = ng_r8(task + 0x43u) & 1;
    int side_defending = (side == 0) ? (half == 1) : (half == 0);
    if (side_defending && ng_r16(BALL_KIND) == 0u) {
        uint32_t roster = ng_r32(team + TEAM_ROSTER_PTR);
        if (valid_ptr(roster)) {
            uint32_t pa = ng_r32(roster + 4u * field[pos_a]);
            uint32_t pb = ng_r32(roster + 4u * field[pos_b]);
            if (valid_ptr(pa) && valid_ptr(pb)) {
                ng_w32(FIELDERS + 4u * (uint32_t)pos_a, pa);
                ng_w32(FIELDERS + 4u * (uint32_t)pos_b, pb);
                ng_w32(pa, ng_r32(FIELDER_INIT_TABLE + 4u * (uint32_t)pos_a));
                ng_w32(pb, ng_r32(FIELDER_INIT_TABLE + 4u * (uint32_t)pos_b));
            }
        }
    }
    if (s_log) {
        fprintf(stderr, "[lineup] side=%d swap pos %s<->%s (roster %u<->%u, live_def=%d)\n",
                side, lineup_pos_name(pos_a), lineup_pos_name(pos_b),
                field[pos_b], field[pos_a], side_defending);
    }
    return 1;
}

static void log_dump(int side) {
    lineup_view_t v;
    if (!lineup_read(side, &v)) return;
    fprintf(stderr, "[lineup] side=%d cpu=%d next_slot=%d cur_slot=%d\n",
            side, v.is_cpu, v.next_slot, v.cur_slot);
    for (int i = 0; i < LINEUP_SLOTS; i++) {
        const lineup_entry_t *e = &v.entries[i];
        fprintf(stderr, "  #%d r=%2u %-2s %-8s .%03d %2dHR%s\n",
                i + 1, e->roster_idx, lineup_pos_name(e->field_pos),
                e->name, e->avg, e->hr, e->is_robot ? " [R]" : "");
    }
}

int lineup_args(int *argc, char **argv) {
    int n = 1, on = 0;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--lineup-log")) { s_log = on = 1; continue; }
        if ((!strcmp(argv[i], "--lineup-bat") || !strcmp(argv[i], "--lineup-pos")) && i + 1 < *argc) {
            int is_pos = !strcmp(argv[i], "--lineup-pos");
            long fr; int side, a, b;
            if (sscanf(argv[++i], "%ld:%d:%d:%d", &fr, &side, &a, &b) == 4 && s_ncmds < 16) {
                s_cmds[s_ncmds].frame = fr;
                s_cmds[s_ncmds].side = side;
                s_cmds[s_ncmds].a = a;
                s_cmds[s_ncmds].b = b;
                s_cmds[s_ncmds].is_pos = is_pos;
                s_cmds[s_ncmds].done = 0;
                s_ncmds++;
                on = 1;
            }
            continue;
        }
        argv[n++] = argv[i];
    }
    *argc = n;
    return on;
}

void lineup_frame(long frame) {
    for (int i = 0; i < s_ncmds; i++) {
        if (s_cmds[i].done || s_cmds[i].frame != frame) continue;
        s_cmds[i].done = 1;
        if (s_log) {
            fprintf(stderr, "[lineup] f%ld BEFORE:\n", frame);
            log_dump(s_cmds[i].side);
        }
        int ok = s_cmds[i].is_pos
            ? lineup_swap_pos_live(s_cmds[i].side, s_cmds[i].a, s_cmds[i].b)
            : lineup_swap_batting_live(s_cmds[i].side, s_cmds[i].a, s_cmds[i].b);
        if (s_log) {
            fprintf(stderr, "[lineup] f%ld %s ok=%d\n", frame,
                    s_cmds[i].is_pos ? "POS_SWAP" : "BAT_SWAP", ok);
            log_dump(s_cmds[i].side);
        }
    }
}
