// Techno Hill 3: the Egg Slimer.
//
// After a hit he cannot be hit again for 59 frames. He stands still for 24 of them, turns around,
// and then flies along a circle around the middle of the arena, so where he will be does not depend
// on Metal. Each hit makes him faster. With 3 health left he starts jumping instead: away from
// Metal while he cannot be hit, in a partly random direction, and at Metal afterwards.
//
// The gap cannot be shorter than 59 frames. When he moves into Metal, and not Metal into him, that
// hit comes a frame later and the next one can come a frame earlier, so nothing is gained. The
// capsule can be pressed 158 frames after the last hit.
#ifndef THZ3_H
#define THZ3_H
#include "fight.h"

// Notes where he goes. In the last phase that is not known ahead, because Metal's position matters.
static void thz3_look_ahead(void) {
    mobj_t *egg = boss();
    path->known = egg && egg->health > egg->info->damage;
    for (int t = 0; path->known && t < AHEAD; t++) {
        if (!(egg = boss())) break;
        path->x[t] = UNITS(egg->x), path->y[t] = UNITS(egg->y);
        play_frame((input_t){0});
    }
}

// The first hit: charge a spindash for a few frames, then run and jump to where he will be.
static int thz3_open(result_t *result) {
    int charge = random_bits() % 4 ? random_int(0, 8) : random_int(0, 16),
        meet = random_int(14, 34);
    taps_t jumps = {0};
    tap(&jumps, random_int(0, charge + 14), random_int(1, 24));
    if (random_bits() % 3 == 0)
        tap(&jumps, jumps.at[0] + jumps.hold[0] + random_int(1, 8), random_int(1, 20));
    double offset_x = random_between(-60, 60), offset_y = random_between(-60, 60),
           keep = random_bits() & 1 ? 0 : random_between(0, 1);
    for (int t = 0; t < 45; t++) {
        move_t metal = movement();
        double dir =
            atan2(path->y[meet] + offset_y - metal.now.y, path->x[meet] + offset_x - metal.now.x);
        int landed = advance(
            result, t < charge ? push(&metal, 0, dir, tapped(&jumps, t), 1)
                               : push(&metal, 50, steer(&metal, dir, keep), tapped(&jumps, t), 0));
        if (landed) return landed > 0;
    }
    return 0;
}

// On the circle he is always at the same place 59 frames after a hit. In the last phase he keeps
// his speed until he lands, and what he does then is not known yet.
static void thz3_where(mobj_t *egg, const move_t *metal, int t, int side, double *x, double *y) {
    if (path->known) {
        int at = t < 59 ? 59 : t < AHEAD ? t : AHEAD - 1;
        *x = path->x[at], *y = path->y[at];
        return;
    }
    double height = UNITS(egg->z - egg->floorz), rise = UNITS(egg->momz);
    int fly = 59 - t < 0 ? 0 : 59 - t, land = rise + sqrt(rise * rise + 2 * .5 * height);
    land = (int)(land / .5); // gravity is 0.5 map units per frame, every frame
    if (fly > land) fly = land < 0 ? 0 : land;
    *x = UNITS(egg->x) + UNITS(egg->momx) * fly, *y = UNITS(egg->y) + UNITS(egg->momy) * fly;
    (void)metal, (void)side;
}

static const fight_t THZ3 = {
    .name = "thz3",
    .map = 6,
    .type = MT_EGGMOBILE2,
    .hits = 8,
    .safe = 59,
    .gap = 59,
    .plan_frames = 84,
    .capsule_wait = 158,
    .cap_x = 2176,
    .cap_y = 704,
    .slack = "6,6,5,5,4,4,3,2",
    .lowest = {[RELEASE] = 15,
               [AIR_TURN] = -3.2,
               [OFFSET_X] = -60,
               [OFFSET_Y] = -60,
               [KEEP] = 0,
               [AIR_TIME] = 0,
               [HOLD_FIRST] = 0,
               [JUMP] = 1,
               [HOLD] = 0,
               [AGAIN] = 1,
               [TURN_BACK] = 0,
               [HIT] = 57,
               [PUSH_OR_HOLD2] = 0,
               [NO_SPIN] = 0,
               [BRAKE_TURN] = -1,
               [SPARE3] = 0},
    .highest = {[RELEASE] = 58,
                [AIR_TURN] = 3.2,
                [OFFSET_X] = 60,
                [OFFSET_Y] = 60,
                [KEEP] = 1,
                [AIR_TIME] = 30,
                [HOLD_FIRST] = 20,
                [JUMP] = 30,
                [HOLD] = 20,
                [AGAIN] = 8,
                [TURN_BACK] = 44,
                [HIT] = 64,
                [PUSH_OR_HOLD2] = 50,
                [NO_SPIN] = 1,
                [BRAKE_TURN] = 1,
                [SPARE3] = 1},
    .open = thz3_open,
    .where = thz3_where,
    .look_ahead = thz3_look_ahead,
};

#endif
