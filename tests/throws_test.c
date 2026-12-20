/* throws_test.c — unit tests for mods/throws_logic.c */
#include "throws_logic.h"
#include <stdio.h>
#include <string.h>

static int g_checks, g_fails;

static void check(int cond, const char *name) {
    g_checks++;
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fails++;
    }
}

static throw_catch_ctx_t base_throw(void) {
    throw_catch_ctx_t c;
    memset(&c, 0, sizeof(c));
    c.ball_kind = 2;
    c.target_base = 1;       /* 1B */
    c.target_x = 0x900;
    c.target_y = 0xD00;
    c.fx = 0x700;
    c.fy = 0xCF0;
    c.fielder_ptr = 0x101000u;
    c.thrower_ptr = 0x102000u;
    c.throw_age = 10;
    c.fielder_routine = 0x6A34u;
    c.fielder_base_idx = -1;
    return c;
}

int main(void) {
    /* 1. Non-throw balls are never filtered. */
    {
        throw_catch_ctx_t c = base_throw();
        c.ball_kind = 1;
        check(throws_allow_catch(&c) == 1, "batted ball allowed");
        c.ball_kind = 4;
        check(throws_allow_catch(&c) == 1, "pitched ball allowed");
    }

    /* 2. Pitcher standing in the throw lane (not target bag) is blocked. */
    {
        throw_catch_ctx_t c = base_throw();
        check(throws_allow_catch(&c) == 0, "bystander pitcher blocked");
    }

    /* 3. Thrower cannot immediately re-catch their own throw, even if near target bag. */
    {
        throw_catch_ctx_t c = base_throw();
        c.fielder_ptr = c.thrower_ptr;
        c.fx = c.target_x;
        c.fy = c.target_y;
        c.fielder_on_base = 1;
        c.fielder_base_bit = 1;
        c.throw_age = 5;
        check(throws_allow_catch(&c) == 0, "thrower blocked during grace frames");
        c.throw_age = THROW_OWNER_GRACE_FRAMES;
        check(throws_allow_catch(&c) == 1, "thrower allowed after grace frames");
    }

    /* 4. Intended fielder planted on the target base is allowed; wrong base blocked. */
    {
        throw_catch_ctx_t c = base_throw();
        c.fielder_on_base = 1;
        c.fielder_base_bit = 1;
        check(throws_allow_catch(&c) == 1, "on target base allowed");
        c.fielder_base_bit = 2;
        check(throws_allow_catch(&c) == 0, "on different base blocked");
    }

    /* 5. Fielder running to cover target base ($6BB6) is allowed; different base blocked. */
    {
        throw_catch_ctx_t c = base_throw();
        c.fielder_routine = 0x6BB6u;
        c.fielder_base_idx = 1;
        check(throws_allow_catch(&c) == 1, "running to target base allowed");
        c.fielder_base_idx = 3;
        check(throws_allow_catch(&c) == 0, "running to wrong base blocked");
    }

    /* 6. Fielder standing close to target bag (<= 0x50) is allowed. */
    {
        throw_catch_ctx_t c = base_throw();
        c.fx = 0x900 + 0x40;
        c.fy = 0xD00 - 0x20;
        check(throws_allow_catch(&c) == 1, "within bag radius allowed");
        c.fx = 0x900 + 0x60;
        c.fy = 0xD00;
        check(throws_allow_catch(&c) == 0, "outside bag radius blocked");
    }

    /* 7. Overthrown / loose ball allows anyone (except thrower in grace window). */
    {
        throw_catch_ctx_t c = base_throw();
        c.ball_passed = 1;
        check(throws_allow_catch(&c) == 1, "passed throw recovery allowed");
        c.ball_passed = 0;
        c.ball_loose = 1;
        check(throws_allow_catch(&c) == 1, "loose throw recovery allowed");
    }

    /* 8. Human intentional cutoff / jump catch allowed only when controlled & active. */
    {
        throw_catch_ctx_t c = base_throw();
        c.human_defense = 1;
        c.fielder_routine = 0xF9B8u;
        check(throws_allow_catch(&c) == 0, "passive human runner blocked");
        c.cutoff_pressed = 1;
        check(throws_allow_catch(&c) == 1, "human pressing A cutoff allowed");
        c.cutoff_pressed = 0;
        c.is_jump_catch = 1;
        check(throws_allow_catch(&c) == 1, "human jump catch allowed");
        c.human_defense = 0;
        check(throws_allow_catch(&c) == 0, "cpu non-target jump catch blocked");
    }

    printf("[throws_test] %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
