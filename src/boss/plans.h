// The plans every boss fight can use: run at him, charge a spindash at him, and press the capsule.
#ifndef PLANS_H
#define PLANS_H
#include "fight.h"

// ---- plans -------------------------------------------------------------------------------------
//
// A plan is one random idea for landing the next hit. Each plan_...() function makes one up, plays
// it, and returns 1 if it landed. In them, `t` counts the frames since the plan began.

// Another way to land the later hits, without a spindash: run on for a while (`coast`), then past a
// random point near him, then turn back (on frame `back`) to be where he will be when he can be
// hit.
static int plan_run(result_t *result) {
    mobj_t *egg = boss();
    if (!egg) return 0;
    move_t metal = movement();
    double angle = (random_bits() & 1)
                       ? atan2(metal.now.momy, metal.now.momx) + random_between(-1.2, 1.2)
                       : random_between(0, 2 * M_PI);
    double distance = random_between(0, 700), point_x = UNITS(egg->x) + distance * cos(angle),
           point_y = UNITS(egg->y) + distance * sin(angle);
    int safe = fight->safe, back = random_int(16, safe - 15), coast = random_int(0, 14),
        hit = random_int(safe, safe + 3), side = (random_bits() & 1) ? 1 : -1;
    int hold = random_bits() % 4 ? 0 : random_int(1, 12), jump_at = random_int(safe - 17, safe);
    double keep = random_between(0, 1), coast_push = random_bits() % 4 ? 50 : random_int(0, 50);
    double offset_x = random_between(-48, 48), offset_y = random_between(-48, 48);
    taps_t jumps = {0};
    if (hold) tap(&jumps, 0, hold);
    if (random_bits() % 4 == 0) tap(&jumps, random_int(hold + 1, 20), random_int(1, 10));
    tap(&jumps, jump_at, random_int(1, 12));
    if (random_bits() % 3 == 0)
        tap(&jumps, jump_at + jumps.hold[jumps.count - 1] + random_int(1, 3), random_int(1, 20));
    for (int t = 0; t < fight->plan_frames; t++) {
        if (!(egg = boss())) return 0;
        metal = movement();
        input_t input;
        if (t < coast)
            input =
                push(&metal, coast_push, steer(&metal, atan2(metal.now.momy, metal.now.momx), .5),
                     tapped(&jumps, t), 0);
        else if (t < back)
            input = push(&metal, 50,
                         steer(&metal, atan2(point_y - metal.now.y, point_x - metal.now.x), keep),
                         tapped(&jumps, t), 0);
        else { // be where he will stop, when he can be hit again
            double x, y;
            int left = hit - t < 1 ? 1 : hit - t;
            fight->where(egg, &metal, t, side, &x, &y);
            x += offset_x - metal.now.x, y += offset_y - metal.now.y;
            if (hypot(x, y) / left > 30)
                input = push(&metal, 50, steer(&metal, atan2(y, x), keep), tapped(&jumps, t), 0);
            else
                input = push_to(&metal, x / left, y / left, tapped(&jumps, t));
        }
        int landed = advance(result, input);
        if (landed) return landed > 0;
    }
    return 0;
}

// ---- the spindash plan -------------------------------------------------------------------------
//
// Most hits come from this plan: land, brake, charge a spindash until he has picked his side, then
// release it and jump into him. 16 numbers describe one such plan. Frames count from the hit
// before.
enum {
    RELEASE,  // frame to release the spindash
    AIR_TURN, // until AIR_TIME: push this far off straight back, in radians
    OFFSET_X, // aim this far beside his middle, in map units
    OFFSET_Y,
    KEEP,          // how much speed in other directions is worth, see steer()
    AIR_TIME,      // frame to start braking
    HOLD_FIRST,    // keep Jump held this long after the hit before
    JUMP,          // frames from the release to the jump
    HOLD,          // how long that jump is held
    AGAIN,         // frames until Jump is pressed a second time
    TURN_BACK,     // without a spindash: frame to stop braking and head for him
    HIT,           // frame to reach him on
    PUSH_OR_HOLD2, // how hard to push until AIR_TIME, and also how long the second Jump is held
    NO_SPIN,       // above 0.5: only jump, without a spindash, see jump_only()
    BRAKE_TURN,    // brake this far off straight back; 1 is 0.8 radians
    SPARE3         // not used
};
// A completely new plan. Some numbers get a simple value more often, because that often works.
static void random_plan(double *plan) {
    for (int i = 0; i < PLAN_NUMBERS; i++)
        plan[i] = random_between(fight->lowest[i], fight->highest[i]);
    if (random_bits() % 3) plan[AIR_TURN] = random_between(-.6, .6);
    if (random_bits() % 3) plan[HOLD_FIRST] = 0;
    if (random_bits() % 2) plan[PUSH_OR_HOLD2] = 0;
    if (random_bits() % 2) plan[PUSH_OR_HOLD2] = 50;
    if (random_bits() % 2) plan[BRAKE_TURN] = 0;
    if (opt.jump > 0) plan[NO_SPIN] = chance(opt.jump);
}

// Changes one to three numbers of a plan, mostly by a little.
static void change_plan(double *plan) {
    double size = random_bits() % 3 == 0 ? .3 : (random_bits() & 1) ? .08 : .02;
    for (int changes = 1 + random_bits() % 3; changes; changes--) {
        int i = random_bits() % PLAN_NUMBERS;
        plan[i] = random_bits() % 8 ? plan[i] + random_between(-size, size) *
                                                    (fight->highest[i] - fight->lowest[i])
                                    : random_between(fight->lowest[i], fight->highest[i]);
        plan[i] = plan[i] < fight->lowest[i]    ? fight->lowest[i]
                  : plan[i] > fight->highest[i] ? fight->highest[i]
                                                : plan[i];
    }
}

// Chooses the plan to try: a changed copy of one that worked from this state (`reuse_local`) or
// from any state on this level (`reuse_global`), otherwise a new one. Most should be new: changing
// good ones too often fills the beam with copies of one fight.
static void pick_plan(double *plan) {
    int known =
        team->plans_found[team->level] < MAX_PLANS ? team->plans_found[team->level] : MAX_PLANS;
    double choice = random_between(0, 1);
    if (local_plans->count && choice < opt.reuse_local)
        memcpy(plan, local_plans->plan[random_bits() % local_plans->count].number,
               PLAN_NUMBERS * sizeof *plan);
    else if (known > 50 && choice < opt.reuse_local + opt.reuse_global)
        memcpy(plan, team->plan[team->level][random_bits() % known].number,
               PLAN_NUMBERS * sizeof *plan);
    else {
        random_plan(plan);
        return;
    }
    change_plan(plan);
}

// Remembers a plan that landed its hit after `gap` frames, for all workers and for this state.
static void remember_plan(const double *plan, int gap) {
    int number = __sync_fetch_and_add(&team->plans_found[team->level], 1), worst = 0;
    plan_t *slot =
        &team->plan[team->level][number < MAX_PLANS ? number : (int)(random_bits() % MAX_PLANS)];
    memcpy(slot->number, plan, PLAN_NUMBERS * sizeof *plan);
    slot->gap = gap;
    if (local_plans->count < MAX_LOCAL_PLANS)
        worst = local_plans->count++;
    else {
        for (int k = 1; k < MAX_LOCAL_PLANS; k++)
            if (local_plans->plan[k].gap > local_plans->plan[worst].gap) worst = k;
        if (local_plans->plan[worst].gap < gap) return;
        if (local_plans->plan[worst].gap == gap) worst = random_bits() % MAX_LOCAL_PLANS;
    }
    memcpy(local_plans->plan[worst].number, plan, PLAN_NUMBERS * sizeof *plan);
    local_plans->plan[worst].gap = gap;
}

// Should this plan skip the spindash and only jump? A hit throws Metal back. If that was slow
// enough
// (`jump_speed`), he may be able to turn around in time without stopping to charge.
static int jump_only(const double *plan, const move_t *metal) {
    return opt.jump > 0 && plan[NO_SPIN] > .5 && metal->now.speed <= opt.jump_speed;
}

// Makes up a spindash plan, as described above, and plays it. Without the spindash, it brakes until
// TURN_BACK, then heads for the boss, and jumps 18 frames earlier than it otherwise would.
static int plan_spindash(result_t *result) {
    double plan[PLAN_NUMBERS];
    pick_plan(plan);
    int release = plan[RELEASE], air_time = plan[AIR_TIME], hold_first = plan[HOLD_FIRST],
        hit = plan[HIT], began = g_frame;
    int charging = 0;
    taps_t jumps = {0};
    move_t metal = movement();
    int no_spin = jump_only(plan, &metal), jump_at = release + (int)plan[JUMP];
    if (no_spin) jump_at -= 18, release = plan[TURN_BACK];
    tap(&jumps, jump_at, plan[HOLD]);
    tap(&jumps, jumps.at[0] + jumps.hold[0] + (int)plan[AGAIN], plan[PUSH_OR_HOLD2]);
    double back = atan2(-metal.now.momy, -metal.now.momx);
    for (int t = 0; t < fight->plan_frames; t++) {
        mobj_t *egg = boss();
        if (!egg) return 0;
        metal = movement();
        int jump = t < hold_first;
        double x, y;
        fight->where(egg, &metal, t, 0, &x, &y);
        x += plan[OFFSET_X] - metal.now.x, y += plan[OFFSET_Y] - metal.now.y;
        double toward = atan2(y, x);
        input_t input;
        if (no_spin) jump |= tapped(&jumps, t); // it may jump before it turns back
        if (t < release) {
            if (!no_spin && (charging || (metal.now.ground && metal.speed < 5))) {
                charging = 1;
                input = push(&metal, 0, toward, jump, 1);
            } else if (t < air_time)
                input = push(&metal, plan[PUSH_OR_HOLD2], back + plan[AIR_TURN], jump, 0);
            else
                input = push(
                    &metal, metal.now.ground && metal.now.speed < 6 ? 50 * metal.now.speed / 6 : 50,
                    atan2(-metal.now.momy, -metal.now.momx) + plan[BRAKE_TURN] * .8, jump, 0);
        } else {
            int left = hit - t < 1 ? 1 : hit - t;
            jump |= tapped(&jumps, t);
            if (hypot(x, y) / left > metal.now.speed * .9)
                input = push(&metal, 50, steer(&metal, toward, plan[KEEP]), jump, 0);
            else
                input = push_to(&metal, x / left, y / left, jump);
        }
        int landed = advance(result, input);
        if (landed > 0) remember_plan(plan, g_frame - began);
        if (landed > 0 && no_spin && g_frame < team->jump_best) team->jump_best = g_frame;
        if (landed) return landed > 0;
    }
    return 0;
}

// After the last hit: stand on the capsule's button while the capsule rises. The button works from
// the first frame after it has stopped.
static int plan_capsule(result_t *result) {
    double slow = random_between(4, 20);
    taps_t jumps = {0};
    if (random_bits() & 1) tap(&jumps, random_int(0, 60), random_int(1, 12));
    for (int t = 0; t < 240 && result->count < MAX_INPUTS; t++) {
        move_t metal = movement();
        double x = opt.cap_x - metal.now.x, y = opt.cap_y - metal.now.y,
               distance = hypot(x, y) + 1e-9;
        double speed = distance / slow > 30 ? 30 : distance / slow;
        input_t input =
            push_to(&metal, x / distance * speed, y / distance * speed, tapped(&jumps, t));
        if (distance < 3 && metal.now.speed < 1) input.forward = 0;
        play_frame(input);
        result->inputs[result->count++] = input;
        if (players[consoleplayer].exiting) return 1;
        if (late()) return 0;
    }
    return 0;
}

#endif
