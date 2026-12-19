// Greenflower 3: the Egg Mobile.
//
// After a hit he cannot be hit again for about 40 frames. He stands still for 24 of them, then
// flies about 300 map units, at 80 degrees to the left or right of Metal. The game's random numbers
// decide which side. What works best is to land, brake, charge a spindash until he has picked his
// side, and jump into him.
#ifndef GFZ3_H
#define GFZ3_H
#include "fight.h"

// The first hit: charge a spindash, run at him, jump. He is already moving, so it aims a little
// ahead of him (`lead`).
static int gfz3_open(result_t *result) {
    int charge = random_int(0, 14), bend = random_int(5, 40);
    taps_t jumps = {0};
    if (random_bits() % 5) {
        tap(&jumps, charge + random_int(0, 6), random_int(1, 12));
        if (random_bits() % 3)
            tap(&jumps, jumps.at[0] + jumps.hold[0] + random_int(1, 6), random_int(1, 40));
    }
    tap(&jumps, random_int(30, 52), random_int(1, 14));
    double bend_angle = random_between(-.15, .15), lead = random_between(0, 14),
           offset_x = random_between(-40, 40), offset_y = random_between(-40, 40);
    for (int t = 0; t < 56; t++) {
        mobj_t *egg = boss();
        if (!egg) return 0;
        move_t metal = movement();
        double dir = atan2(UNITS(egg->y) + offset_y + 2.8 * lead - metal.now.y,
                           UNITS(egg->x) + offset_x - 2.8 * lead - metal.now.x);
        if (t < bend) dir += bend_angle;
        int landed = advance(
            result, t < charge ? push(&metal, 0, dir, tapped(&jumps, t), 1)
                               : push(&metal, 50, steer(&metal, dir, .5), tapped(&jumps, t), 0));
        if (landed) return landed > 0;
    }
    return 0;
}

// Where he will stop. While he flies, his speed says it. Before that, with `side`, it is the
// direction he would take from where Metal is now.
static void gfz3_where(mobj_t *egg, const move_t *metal, int t, int side, double *x, double *y) {
    int fly = 40 - t < 0 ? 0 : 40 - t;
    *x = UNITS(egg->x), *y = UNITS(egg->y);
    if (egg->momx || egg->momy || !side)
        *x += UNITS(egg->momx) * fly, *y += UNITS(egg->momy) * fly;
    else if (t < 25) {
        double angle = atan2(metal->now.y - *y, metal->now.x - *x) + side * 80 * M_PI / 180;
        *x += 300 * cos(angle), *y += 300 * sin(angle);
    }
}

// How far can he fly before a wall or a step stops him? Tries 24 directions, 10 map units at a
// time, and returns the shortest distance. Metal's position decides which way he really flies, so
// this only says that he can be stopped, not that he will be. It disturbs the game: load the
// savestate afterwards.
static int gfz3_room(void) {
    mobj_t *egg = boss();
    if (!egg) return ROOM_LIMIT;
    egg->flags |= MF_NOCLIPTHING; // only the level counts, not Metal or other objects
    for (int distance = 10; distance < ROOM_LIMIT; distance += 10)
        for (int i = 0; i < 24; i++) {
            fixed_t x = egg->x + (fixed_t)(distance * cos(i * M_PI / 12) * 65536);
            fixed_t y = egg->y + (fixed_t)(distance * sin(i * M_PI / 12) * 65536);
            if (!P_CheckPosition(egg, x, y) || tmfloorz > egg->z ||
                tmceilingz - tmfloorz < egg->height)
                return distance;
        }
    return ROOM_LIMIT;
}

static const fight_t GFZ3 = {
    .name = "gfz3",
    .map = 3,
    .type = MT_EGGMOBILE,
    .hits = 8,
    .safe = 39,
    .gap = 39,
    .pain = 24,
    .plan_frames = 64,
    .capsule_wait = 172,
    .cap_x = 4480,
    .cap_y = 3712,
    .slack = "10,8,7,6,5,4,4,3",
    .lowest =
        {
            [RELEASE] = 22,
            [AIR_TURN] = -3.2,
            [OFFSET_X] = -50,
            [OFFSET_Y] = -50,
            [KEEP] = 0,
            [AIR_TIME] = 0,
            [HOLD_FIRST] = 0,
            [JUMP] = 1,
            [HOLD] = 1,
            [AGAIN] = 1,
            [TURN_BACK] = 0,
            [HIT] = 36,
            [PUSH_OR_HOLD2] = 0,
            [NO_SPIN] = 0,
            [BRAKE_TURN] = -1,
            [SPARE3] = 0,
        },
    .highest =
        {
            [RELEASE] = 42,
            [AIR_TURN] = 3.2,
            [OFFSET_X] = 50,
            [OFFSET_Y] = 50,
            [KEEP] = 1,
            [AIR_TIME] = 14,
            [HOLD_FIRST] = 9,
            [JUMP] = 14,
            [HOLD] = 12,
            [AGAIN] = 8,
            [TURN_BACK] = 24,
            [HIT] = 46,
            [PUSH_OR_HOLD2] = 50,
            [NO_SPIN] = 1,
            [BRAKE_TURN] = 1,
            [SPARE3] = 1,
        },
    .open = gfz3_open,
    .where = gfz3_where,
    .room = gfz3_room,
};

#endif
