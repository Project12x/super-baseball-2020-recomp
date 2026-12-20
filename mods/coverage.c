/* coverage.c — infield coverage: the rules of coverage_logic.c put into the game, and a log
 * of its fielding (--cover-log).
 *
 * The fielding side takes orders from a queue of messages (eight words at $104364, read at
 * $104350, written at $104352), each handled by a routine from the table at $2E34. Message 2
 * ($2F16) is a batted ball: it deals each of the nine fielders a job. See
 * mods/infield-coverage.md for the whole of it. Work RAM is A5-relative (A5 = $108000).
 *
 * The fix: $2F16 picks one of ten fixed plays by the ball's direction and has $3306 store
 * each fielder's routine. At the instruction after that call ($2F60) the jobs are dealt
 * again by our rules, from the game's own table of routines, and $2F16 returns without its
 * own change to the catcher's job. A ball behind the plate keeps the game's play.
 *
 *   $10437C   nine object pointers: P C 1B 2B 3B SS LF CF RF; +0 the routine a fielder
 *             runs each frame, +$10/+$14 his place, +$20 a routine kept for later
 *   $104374   the ball: +$10/+$14/+$18 its place, +$24/+$28/+$2C its speed (16.16)
 *   $100066, $10006A  where the batted ball will first come down
 *   $1000B2   bits 2, 4, 6: a runner on first, second, third
 *   $10009B   bit 2: a bunt
 *   $3336, $338A  the routines by job number, for a player's side and the computer's
 *             (the fielding team's +$35 bit 7; the team is A4 in $2F16) */
#include "coverage.h"
#include "coverage_logic.h"
#include "switcher.h"
#include <neogeorecomp/bus.h>
#include <neogeorecomp/cpu.h>
#include <neogeorecomp/neogeo.h>
#include <stdio.h>
#include <string.h>

#define FIELDERS   0x10437Cu          /* nine object pointers: P C 1B 2B 3B SS LF CF RF */
#define BALL       0x104374u
#define LAND_X     0x100066u          /* where the batted ball will come down */
#define LAND_Y     0x10006Au
#define BASES      0x1000B2u
#define PLAY       0x10009Bu          /* bit 2 a bunt */
#define GAME_TASK  0x1043C8u
#define HOLDER     0x1043E8u          /* the fielder with the ball, or 0 */
#define LOOSE      0x10009Au          /* bit 7: the batted ball has come down */

#define JOBS_PLAYER   0x3336u
#define JOBS_COMPUTER 0x338Au
#define DEAL          0x2F16u         /* message 2: a batted ball */
#define DEALT         0x2F60u         /* in it, after the game's own play is given out */

#define BASES_HELD    0x1000A1u       /* a bit a base: a fielder is on it */
#define RETURN        0x6A5Cu         /* a fielder's "back to my base, or my place" */
#define TO_BASE       0x6BB6u         /* running to the base he covers */
#define ON_BASE       0x6C5Au         /* on it, waiting for a throw */
#define STANDING      0x6A34u

static int s_log, s_force, s_fix;
static uint32_t s_team;               /* the fielding side, from the last batted ball */
static int s_play;                    /* a batted ball is in play and no fielder has had it yet */
static cov_pt s_ball_was;
static uint32_t s_before[9];          /* the fielders' routines as the ball is hit */
static long s_frame;
static int s_live;                    /* a play is on: log the fielders' changes of routine */
static int s_far[9];                  /* in this play: the furthest each fielder got from home plate */
static uint32_t s_holder;             /* as last logged */
static int s_down;
static uint32_t s_state[9];

static const char *const k_pos[9] = { "P", "C", "1B", "2B", "3B", "SS", "LF", "CF", "RF" };

static uint32_t fielder(int i) { return ng_r32(FIELDERS + 4u * (uint32_t)i); }

static void log_fielders(const char *why) {
    fprintf(stderr, "[cover] f%ld %s:", s_frame, why);
    for (int i = 0; i < 9; i++) {
        uint32_t f = fielder(i);
        s_state[i] = ng_r32(f);
        fprintf(stderr, " %s(%X,%X)=%X", k_pos[i], ng_r16(f + 0x10), ng_r16(f + 0x14), (unsigned)s_state[i]);
    }
    fprintf(stderr, "\n");
}

/* The play by our rules, in place of the game's */
static void deal(uint32_t team) {
    uint32_t ball = ng_r32(BALL);
    cov_play_t p;
    memset(&p, 0, sizeof(p));
    p.land.x = (int16_t)ng_r16(LAND_X);       /* signed: a long ball comes down past the top of the field */
    p.land.y = (int16_t)ng_r16(LAND_Y);
    p.vx = (int32_t)ng_r32(ball + 0x24) >> 8;
    p.vy = (int32_t)ng_r32(ball + 0x28) >> 8;
    p.vz = (int32_t)ng_r32(ball + 0x2C) >> 8;
    for (int i = 0; i < 9; i++) {
        p.at[i].x = (int16_t)ng_r16(fielder(i) + 0x10);
        p.at[i].y = (int16_t)ng_r16(fielder(i) + 0x14);
    }
    uint8_t bases = ng_r8(BASES);
    p.runners = ((bases >> 2) & 1) | ((bases >> 3) & 2) | ((bases >> 4) & 4);
    p.outs = ng_r8(ng_r32(GAME_TASK) + 0x42);
    p.bunt = (ng_r8(PLAY) >> 2) & 1;

    uint8_t jobs[COV_FIELDERS];
    if (!coverage_assign(&p, jobs)) return;
    uint32_t table = (ng_r8(team + 0x35) & 0x80) ? JOBS_COMPUTER : JOBS_PLAYER;
    for (int i = 0; i < 9; i++) {
        uint32_t f = fielder(i);
        if (jobs[i] == COV_KEEP) { ng_w32(f, s_before[i]); continue; }
        if (jobs[i] == COV_CHASE_LATE) ng_w32(f + 0x20, ng_r32(table + 4u * COV_HOME));   /* as $32DC keeps it */
        ng_w32(f, ng_r32(table + 4u * jobs[i]));
    }
    CPU.pc = ng_pop32();              /* rts: the catcher's job is ours too */
}

static void hook(uint32_t addr, void *user) {
    (void)user;
    uint32_t ball = ng_r32(BALL), a4 = CPU.a[4];
    if (addr == DEAL) {
        for (int i = 0; i < 9; i++) s_before[i] = ng_r32(fielder(i));
        s_team = a4;
        s_play = 1;
        s_ball_was.x = (int16_t)ng_r16(ball + 0x10);
        s_ball_was.y = (int16_t)ng_r16(ball + 0x14);
    } else if (addr != DEALT && addr != 0x3096) {
        s_play = 0;                   /* any other order: the play is over, or was never a batted ball */
    }
    if (!s_log) {
        if (addr == DEALT && s_fix) deal(a4);
        return;
    }
    switch (addr) {
    case 0x2F16:
        s_live = 1;
        memset(s_far, 0, sizeof(s_far));
        fprintf(stderr, "[cover] f%ld HIT land=(%X,%X) ball=(%X,%X,%X) v=(%d,%d,%d) bases=%02X outs=%d bunt=%d\n", s_frame,
                ng_r16(LAND_X), ng_r16(LAND_Y), ng_r16(ball + 0x10), ng_r16(ball + 0x14), ng_r16(ball + 0x18),
                (int32_t)ng_r32(ball + 0x24) >> 8, (int32_t)ng_r32(ball + 0x28) >> 8, (int32_t)ng_r32(ball + 0x2C) >> 8,
                ng_r8(BASES), ng_r8(ng_r32(GAME_TASK) + 0x42), (ng_r8(PLAY) >> 2) & 1);
        log_fielders("before");
        break;
    case 0x2F60:
        fprintf(stderr, "[cover] f%ld dealt: distance %X direction %02X (sector %d)\n", s_frame, ng_r16(a4 + 0x56),
                ng_r16(a4 + 0x30) & 0xFF, (ng_r16(a4 + 0x30) & 0xF8) >> 3);
        log_fielders(s_fix ? "the game's jobs" : "jobs");
        if (s_fix) {
            deal(a4);
            log_fielders("jobs");
        }
        break;
    case 0x3034:
        if (s_live) fprintf(stderr, "[cover] f%ld END (back to their places); furthest from the plate: P %X 1B %X 3B %X\n", s_frame,
                            s_far[0], s_far[2], s_far[4]);
        s_live = 0;
        break;
    default:
        fprintf(stderr, "[cover] f%ld message %X ball=(%X,%X,%X)\n", s_frame, (unsigned)addr, ng_r16(ball + 0x10),
                ng_r16(ball + 0x14), ng_r16(ball + 0x18));
        break;
    }
}

static cov_pt place(uint32_t obj) {
    cov_pt p = { (int16_t)ng_r16(obj + 0x10), (int16_t)ng_r16(obj + 0x14) };
    return p;
}

/* The routines of a fielder going for the ball: a player's side $F700-$104FF, the computer's
 * $10698-$10CFF */
static int going(uint32_t st) { return st >= 0xF700 && st < 0x10D00; }

/* Stage 2: once the batted ball is down and until a fielder has it, jobs change with the play */
static void replay(void) {
    if (ng_r32(HOLDER)) { s_play = 0; return; }     /* from here on it is throws */
    uint32_t ball = ng_r32(BALL);
    cov_pt b = place(ball);
    long speed = coverage_dist(b, s_ball_was) << 8;
    s_ball_was = b;
    if (!(ng_r8(LOOSE) & 0x80)) return;             /* still in the air */
    int computer = ng_r8(s_team + 0x35) & 0x80;
    uint32_t table = computer ? JOBS_COMPUTER : JOBS_PLAYER;

    long nearest = -1;
    for (int i = 0; i < 9; i++) {
        uint32_t f = fielder(i);
        if (!going(ng_r32(f))) continue;
        long d = coverage_dist(place(f), b);
        if (nearest < 0 || d < nearest) nearest = d;
    }

    /* the pitcher gives up a ball that is out of the infield or past him */
    uint32_t p = fielder(COV_P), pst = ng_r32(p);
    if (switcher_selected() != COV_P &&
        (pst == 0xF7E2 || pst == 0xF7F0 || pst == 0x10876 || pst == 0x10888 || pst == 0xF73A || pst == 0x106EC) &&
        coverage_pitcher_back(b, place(p))) {
        int first = 0;                              /* is anyone covering first? */
        for (int i = 0; i < 9; i++) {
            uint32_t st = ng_r32(fielder(i));
            if ((st == TO_BASE || st == ON_BASE) && ng_r16(fielder(i) + 0x6C) == 1) first = 1;
        }
        ng_w32(p, first ? RETURN : ng_r32(table + 4u * COV_FIRST));
        if (s_log) fprintf(stderr, "[cover] f%ld   stage 2: the pitcher gives the ball up at (%X,%X)%s\n", s_frame,
                           ng_r16(p + 0x10), ng_r16(p + 0x14), first ? "" : " and covers first");
    }

    /* a fielder on his base goes for a slow ball beside him */
    for (int i = COV_P; i <= COV_SS; i++) {
        uint32_t f = fielder(i), st = ng_r32(f);
        if (st != TO_BASE && st != ON_BASE) continue;
        if (i == COV_C && (ng_r8(BASES) & 0x40)) continue;      /* a runner on third: the catcher stays home */
        if (!coverage_leave_base(b, speed, place(f), nearest)) continue;
        int base = ng_r16(f + 0x6C) & 3;
        if (ng_r8(f + 0x35) & 1) {                  /* as $3096 does it */
            ng_w8(f + 0x35, ng_r8(f + 0x35) & ~1);
            ng_w8(BASES_HELD, ng_r8(BASES_HELD) & ~(1 << (ng_r16(f + 0x6A) & 7)));
        }
        ng_w32(f, ng_r32(table + 4u * 0x13));       /* job $13: at the ball */
        /* his base: to the nearest fielder standing with nothing to do */
        int sub = -1;
        static const cov_pt k_base[4] = { { 0x700, 0xF00 }, { 0x900, 0xD00 }, { 0x700, 0xB00 }, { 0x500, 0xD00 } };
        for (int j = COV_P; j <= COV_SS; j++) {
            if (j == i || ng_r32(fielder(j)) != STANDING) continue;
            if (sub < 0 || coverage_dist(place(fielder(j)), k_base[base]) < coverage_dist(place(fielder(sub)), k_base[base])) sub = j;
        }
        if (sub >= 0) ng_w32(fielder(sub), ng_r32(table + 4u * (base ? base + 1 : COV_HOME)));
        if (s_log) fprintf(stderr, "[cover] f%ld   stage 2: %s leaves base %d for the ball at (%X,%X), speed %ld; %s covers\n",
                           s_frame, k_pos[i], base, ng_r16(ball + 0x10), ng_r16(ball + 0x14), speed >> 8,
                           sub >= 0 ? k_pos[sub] : "nobody");
        break;                                      /* one a frame: the next sees him going */
    }
}

void coverage_frame(long frame) {
    s_frame = frame;
    if (s_fix && s_play) replay();
    if (!s_log || !s_live) return;
    uint32_t holder = ng_r32(HOLDER);
    int down = ng_r8(LOOSE) >> 7;
    if (holder != s_holder || down != s_down) {
        uint32_t ball = ng_r32(BALL);
        int who = -1;
        for (int i = 0; i < 9; i++) if (fielder(i) == holder) who = i;
        fprintf(stderr, "[cover] f%ld   ball %s, held by %s; at (%X,%X,%X)\n", frame, down ? "down" : "not down",
                holder ? (who >= 0 ? k_pos[who] : "someone") : "nobody", ng_r16(ball + 0x10), ng_r16(ball + 0x14), ng_r16(ball + 0x18));
        s_holder = holder; s_down = down;
    }
    for (int i = 0; i < 9; i++) {
        uint32_t f = fielder(i), st = ng_r32(f);
        int dx = (int16_t)ng_r16(f + 0x10) - 0x700, dy = (int16_t)ng_r16(f + 0x14) - 0xF00;
        int d = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
        if (d > s_far[i]) s_far[i] = d;
        if (st == s_state[i]) continue;
        uint32_t ball = ng_r32(BALL);
        fprintf(stderr, "[cover] f%ld   %s %X -> %X at (%X,%X) ball=(%X,%X,%X)\n", frame, k_pos[i], (unsigned)s_state[i],
                (unsigned)st, ng_r16(f + 0x10), ng_r16(f + 0x14), ng_r16(ball + 0x10), ng_r16(ball + 0x14), ng_r16(ball + 0x18));
        s_state[i] = st;
    }
}

int coverage_args(int *argc, char **argv) {
    int n = 1;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--cover-log")) { s_log = 1; continue; }
        if (!strcmp(argv[i], "--cover-fix")) { s_force = 1; continue; }
        argv[n++] = argv[i];
    }
    *argc = n;
    return s_log || s_force;
}

void coverage_set(int fix) {
    if (s_fix != !!fix) fprintf(stderr, "[cover] infield coverage: %s\n", fix ? "our rules" : "the game's own");
    s_fix = !!fix;
}

int coverage_on(void) { return s_fix; }

void coverage_init(int fix, int switchable) {
    s_fix = fix || s_force;
    if (!s_log && !s_fix && !switchable) return;
    /* the batted ball, and every other order to the fielding side (the play's end, for stage 2) */
    static const uint32_t addrs[] = { DEAL, DEALT, 0x2EC4, 0x3000, 0x3016, 0x3034, 0x3040, 0x3088, 0x305A, 0x306A, 0x3096, 0x30EE };
    if (s_fix) fprintf(stderr, "[cover] infield coverage: our rules\n");
    for (size_t i = 0; i < sizeof(addrs) / sizeof(addrs[0]); i++)
        if (!ng_add_code_hook(addrs[i], hook, NULL)) fprintf(stderr, "[cover] cannot hook $%X\n", (unsigned)addrs[i]);
}
