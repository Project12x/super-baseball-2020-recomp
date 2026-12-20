/* throws_logic.c — pure-C rules for preventing unintended throw interceptions. */
#include "throws_logic.h"

int throws_allow_catch(const throw_catch_ctx_t *c) {
    if (!c) return 1;

    /* Only filter throws in flight. */
    if (c->ball_kind != THROW_KIND_THROWN) return 1;

    /* A fielder cannot immediately re-catch their own throw. */
    if (c->thrower_ptr != 0 && c->fielder_ptr == c->thrower_ptr &&
        c->throw_age >= 0 && c->throw_age < THROW_OWNER_GRACE_FRAMES) {
        return 0;
    }

    /* Once a throw has passed its target or come loose, anyone can recover it. */
    if (c->ball_passed || c->ball_loose) return 1;

    /* The intended receiver already planted on the target base. */
    if (c->fielder_on_base && c->fielder_base_bit == c->target_base) return 1;

    /* A fielder actively running to cover the target base. */
    if (c->fielder_routine == THROW_ROUTINE_TO_BASE &&
        c->fielder_base_idx == c->target_base) {
        return 1;
    }

    /* Any fielder already right at the throw's destination bag. */
    int32_t dx = (int32_t)c->fx - (int32_t)c->target_x;
    int32_t dy = (int32_t)c->fy - (int32_t)c->target_y;
    if (dx * dx + dy * dy <= (int32_t)THROW_BAG_RADIUS * (int32_t)THROW_BAG_RADIUS) {
        return 1;
    }

    /* Intentional human cutoff / jump catch with an actively controlled fielder. */
    if (c->human_defense && (c->is_jump_catch || c->cutoff_pressed) &&
        c->fielder_routine >= THROW_ROUTINE_PLAYER_MIN &&
        c->fielder_routine < THROW_ROUTINE_PLAYER_MAX) {
        return 1;
    }

    /* Block unintended interception by pitcher / bystander / other chaser. */
    return 0;
}
