/* throws_logic.h — pure-C rules for preventing unintended throw interceptions. */
#pragma once
#include <stdint.h>

#define THROW_KIND_THROWN 2u
#define THROW_OWNER_GRACE_FRAMES 15
#define THROW_BAG_RADIUS 0x50       /* distance from throw target point where a fielder is "at the bag" */
#define THROW_ROUTINE_TO_BASE 0x6BB6u
#define THROW_ROUTINE_PLAYER_MIN 0xF8D6u
#define THROW_ROUTINE_PLAYER_MAX 0x10500u

typedef struct {
    uint16_t ball_kind;         /* $1000BE: 1 batted, 2 thrown, 4 pitched */
    uint8_t  ball_passed;       /* $10009B bit 5: throw passed its target */
    uint8_t  ball_loose;        /* $10009A bit 7: ball is loose / down */
    int      target_base;       /* ball +$62: 0 home, 1 1B, 2 2B, 3 3B */
    int16_t  target_x, target_y;/* ball +$48/+$4A: throw destination */
    int16_t  fx, fy;            /* candidate fielder position */
    uint32_t fielder_ptr;       /* candidate fielder object pointer */
    uint32_t thrower_ptr;       /* thrower object pointer (0 if unknown) */
    long     throw_age;         /* frames since throw started (<0 if unknown) */
    uint32_t fielder_routine;   /* candidate fielder +0.l */
    uint8_t  fielder_on_base;   /* candidate fielder +$35 bit 0 */
    int      fielder_base_bit;  /* candidate fielder +$6A */
    int16_t  fielder_base_idx;  /* candidate fielder +$6C */
    uint8_t  human_defense;     /* 1 if defending side is player-controlled */
    uint8_t  is_jump_catch;     /* 1 if check came from jump/dive routine ($BEAE) */
    uint8_t  cutoff_pressed;    /* 1 if human defender is actively pressing A */
} throw_catch_ctx_t;

/* Returns 1 if the candidate fielder is allowed to catch the ball, 0 to block an interception. */
int throws_allow_catch(const throw_catch_ctx_t *c);
