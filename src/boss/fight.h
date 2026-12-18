// What every boss fight shares: the states and plans a search keeps, finding the boss, steering
// Metal, and playing an input.
//
// What is special about one boss is in its own file, such as gfz3.h: it fills in a fight_t. To add
// a boss, write such a file and add its fight to FIGHTS in boss.c.
#ifndef FIGHT_H
#define FIGHT_H
#include "../engine.h"
#include "../dedup.h"

#define MAX_INPUTS 700 // longest fight, in frames
#define MAX_BEAM 600   // most states kept per level
#define MAX_LEVEL 16
#define PER_PARENT 20 // room in the pool for the results of one state; the fastest stay
#define POOL (MAX_BEAM * PER_PARENT)
#define PLAN_NUMBERS 16    // numbers in a spindash plan
#define MAX_PLANS 2000     // good plans remembered per level, for all workers
#define MAX_LOCAL_PLANS 24 // good plans remembered for the state a worker is on

// The state right after a hit, stored as all inputs from the start frame to there.
typedef struct {
    volatile int ok; // 1: in use and completely written
    int frame;       // the frame of the hit
    int count;       // number of inputs
    int parent;      // the state it came from: its number in the beam of the level before
    uint64_t key;    // states with the same key count as the same
    int room;        // how far the boss can fly before he is stopped, see boss_room()
    input_t inputs[MAX_INPUTS];
} result_t;

// A spindash plan that landed a hit. See "the spindash plan" below for its numbers.
typedef struct {
    double number[PLAN_NUMBERS];
    int gap; // frames it took; fewer is better
} plan_t;

typedef struct {
    int count;
    plan_t plan[MAX_LOCAL_PLANS];
} local_plans_t;

// What all workers share.
typedef struct {
    volatile int level;
    volatile int stop; // 1: the level's time is up
    volatile int best; // the frame of this level's fastest hit
    volatile int errors;
    volatile long trials, hits; // attempts on this level, and how many landed the hit
    volatile int jump_best;     // the fastest hit without a spindash on this level
    // good plans found, by level; can be more than are remembered
    volatile int plans_found[MAX_LEVEL];
    int kept_states[MAX_LEVEL]; // states kept, by level
    int slack[MAX_LEVEL];
    plan_t plan[MAX_LEVEL][MAX_PLANS];
    result_t beam[MAX_LEVEL][MAX_BEAM]; // the states kept, by level
    result_t pool[POOL];                // this level's results; select_beam() chooses from them
} team_t;

// The settings. README.md explains each of them.
static struct {
    int start, workers, beam, hits, from, to, beat, gap, capsule_wait, pin, ties;
    double seconds[MAX_LEVEL], cap_x, cap_y, round_position, round_momentum, reuse_local,
        reuse_global, jump, jump_speed;
} opt;
static team_t *team;
static local_plans_t *local_plans; // good plans for the state this worker is on
static int CAPSULE;                // the capsule's level

// How Metal can move on this frame.
typedef struct {
    player_state_t now;
    double top;    // his normal top speed, units per frame
    double thrust; // the speed that holding the stick all the way adds on this frame
    int speed;     // his speed as the game counts it, in whole units
} move_t;

// ---- what is special about one boss ------------------------------------------------------------

typedef struct {
    const char *name;    // the setting `fight`
    int map;             // the stage's map number
    mobjtype_t type;     // the boss, as an object of the game
    int hits;            // hits he takes
    int safe;            // frames after a hit until he can be hit again
    int gap;             // the fewest frames from one hit to the next, for `beat`
    int plan_frames;     // frames a plan has to land its hit
    int capsule_wait;    // frames from the last hit to the capsule, for `beat`
    double cap_x, cap_y; // where the capsule's button is, in map units
    const char *slack;   // the setting's default
    // The lowest and highest value of each number in a spindash plan, see plans.h.
    double lowest[PLAN_NUMBERS], highest[PLAN_NUMBERS];
    // Plays one plan for the first hit. Returns 1 if it landed.
    int (*open)(result_t *result);
    // Where will he be when he can be hit again? `t` is the number of frames since the last hit.
    // `side` is 1 or -1 to guess which way he will go when he has not decided yet, 0 not to guess.
    void (*where)(mobj_t *egg, const move_t *metal, int t, int side, double *x, double *y);
    // Looks ahead from the state the next plans start from. May play frames: the search loads the
    // savestate afterwards. NULL if the fight does not need it.
    void (*look_ahead)(void);
    // How far he can fly before he is stopped, for `pin`. NULL if he cannot get stuck.
    int (*room)(void);
} fight_t;

static const fight_t *fight;

// Where the boss will be, by frames after the state the plans start from. A fight's look_ahead()
// fills it in. It is shared memory, so that loading the savestate keeps it.
#define AHEAD 100 // frames
typedef struct {
    int known; // 0: it cannot be known ahead
    double x[AHEAD], y[AHEAD];
} path_t;
static path_t *path;

#define ROOM_LIMIT 500 // the most that room() returns, in map units; further than he flies

// The boss, found in the game's list of objects.
static mobj_t *boss(void) {
    for (thinker_t *th = thlist[THINK_MOBJ].next; th && th != &thlist[THINK_MOBJ]; th = th->next)
        if (!th->removing && ((mobj_t *)th)->type == fight->type) return (mobj_t *)th;
    return NULL;
}

// Too late to be kept on this level, so the attempt can stop.
static int late(void) {
    return g_frame > team->best + team->slack[team->level];
}

// ---- steering ----------------------------------------------------------------------------------

// The same calculation as in the game's P_3dMovement(): pushing does less while spinning and in the
// air.
static move_t movement(void) {
    move_t m = {.now = player_state()};
    player_t *player = &players[consoleplayer];
    m.speed = player->speed >> 16;
    m.top = UNITS(player->normalspeed);
    m.now.ground = player->mo->z <= player->mo->floorz;
    // Metal's thrustfactor 5, accelstart 96 and acceleration 40, from his S_SKIN
    int thrust = 50 * 5 * (96 + m.speed * 40);
    if (m.now.flags & PF_SPINNING)
        thrust = m.now.ground ? thrust >> 4 : thrust >> 3;
    else if (!m.now.ground)
        thrust >>= 2;
    m.thrust = thrust / 65536.0;
    return m;
}

// Which way to push to get the most speed toward `dir` on the next frame? Tries 72 directions. With
// `keep` above 0, speed in any other direction is worth something too. Angles are in radians.
static double steer(const move_t *metal, double dir, double keep) {
    double best = -1e9, push = dir;
    for (int i = 0; i < 72; i++) {
        double angle = dir + i * M_PI / 36;
        double x = metal->now.momx + metal->thrust * cos(angle),
               y = metal->now.momy + metal->thrust * sin(angle), speed = hypot(x, y);
        double limit = metal->now.speed > metal->top ? metal->now.speed : metal->top;
        if (speed > metal->top && speed > limit) x *= limit / speed, y *= limit / speed;
        double value = x * cos(dir) + y * sin(dir) + keep * hypot(x, y);
        if (value > best) best = value, push = angle;
    }
    return push;
}

// The turn that makes him face `dir` on this frame.
static short turn_to(const move_t *metal, double dir) {
    int angle = (int)floor(dir / (2 * M_PI) * 65536 + .5) & 65535;
    return (short)(metal->now.angle - angle);
}

// The input that pushes toward `dir`. `forward` is how hard, 0 to 50.
//
// Curled up in the air, as after a jump out of a spindash, the game ignores forward while he moves
// within 45 degrees of where he faces. So he normally cannot get faster there. He can if he faces
// a little more than 45 degrees beside his way and pushes diagonally: forward then counts for 1/8
// and sideways for 1/16 of the push on the ground, about 0.3 map units per frame more every frame.
static input_t push(const move_t *metal, double forward, double dir, int jump, int spin) {
    double hard = forward < 0 ? 0 : forward > 50 ? 50 : forward;
    input_t input = {(int)(hard + .5), 0, turn_to(metal, dir), 0,
                     (jump ? B_JUMP : 0) | (spin ? B_SPIN : 0)};
    double way = atan2(metal->now.momy, metal->now.momx), beside = remainder(dir - way, 2 * M_PI);
    const double EDGE = 45.5 * M_PI / 180;
    if ((metal->now.flags & (PF_SPINNING | PF_THOKKED | PF_STARTDASH)) == PF_SPINNING &&
        !metal->now.ground && metal->now.speed > 1 && fabs(beside) < EDGE) {
        // face to the left of his way when `dir` is there, otherwise to the right
        int left = beside >= 0 ? 1 : -1;
        double off = EDGE - fabs(beside); // from where he faces to `dir`
        double ahead = cos(off) / 8, across = sin(off) / 16, length = hypot(ahead, across);
        input.forward = (int)(hard * ahead / length);
        input.side = left * (int)(hard * across / length);
        input.turn = turn_to(metal, way + left * EDGE);
    }
    return input;
}

// The input that brings the momentum as close as possible to (vx, vy).
static input_t push_to(const move_t *metal, double vx, double vy, int jump) {
    double dx = vx - metal->now.momx, dy = vy - metal->now.momy;
    return push(metal, 50 * hypot(dx, dy) / (metal->thrust + 1e-6), atan2(dy, dx), jump, 0);
}

// Plays one input and adds it to the result. Returns 1 if it landed a hit, 0 to go on, -1 to give
// up.
static int advance(result_t *result, input_t input) {
    if (result->count >= MAX_INPUTS || !boss()) return -1;
    int health = boss()->health;
    play_frame(input);
    result->inputs[result->count++] = input;
    mobj_t *egg = boss();
    if (!egg || !players[consoleplayer].mo) return -1;
    if (egg->health < health) return 1;
    if (late() || (team->level > 1 && players[consoleplayer].powers[pw_flashing])) return -1;
    return 0;
}

// ---- jumps -------------------------------------------------------------------------------------

// When to press Jump: up to four presses, each with its first frame and how long it is held.
typedef struct {
    int count, at[4], hold[4];
} taps_t;
// Adds a press.
static void tap(taps_t *taps, int at, int hold) {
    if (taps->count < 4) taps->at[taps->count] = at, taps->hold[taps->count++] = hold;
}
// Is Jump pressed on frame k?
static int tapped(const taps_t *taps, int k) {
    for (int i = 0; i < taps->count; i++)
        if (k >= taps->at[i] && k < taps->at[i] + taps->hold[i]) return 1;
    return 0;
}

#endif
