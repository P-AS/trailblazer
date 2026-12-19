// Boss search: the fastest way to land every hit on a boss, then press the button of the egg
// capsule. The setting `fight` says which boss; each has its own file in the folder boss.
//
//   boss <config> [key=value ...]
//
// It searches one hit at a time. Level 1 is the first hit, level 2 the second and so on; the last
// level is the capsule. Every level does the same:
//
//   1. Take the states kept after the hit before.
//   2. From each, try many random plans for the next hit, for `seconds` seconds.
//   3. Keep the states right after the fastest hits. They are called the beam, and the next level
//      starts from them.
//
// The fastest hit may leave Metal in a bad place for the next one. So hits that come up to `slack`
// frames later than the fastest are kept too.
//
// With `pin` (Greenflower 3), the search also tries to get the boss stuck. If a wall or a step in
// the floor stops him when he flies away, he stays there, and the next hit can come sooner. See
// "getting him stuck" below.
//
// With `any_seed`, it may also choose the game's random seed on the start frame. A movie cannot do
// that by itself, so this only shows what a fight could be with other luck, and with which seed. To
// use it, the stages before have to leave that seed behind.
//
// With `beat`, the frame of a capsule press you want to beat, states that are already too late for
// that are dropped. After every level the kept states are saved in `out`. `to` stops after a level,
// and a later search can go on from there with `from`.
//
// How a boss behaves and the numbers that go with it are in his file, such as boss/gfz3.h.
// boss/plans.h has the plans that every fight can use, and boss/fight.h what all of it needs.
#include <stddef.h>
#include <sys/wait.h>
#include "engine.h"
#include "m_random.h" // P_SetRandSeed()
#include "config.h"
#include "presence.h"
#include "boss/plans.h"
#include "boss/gfz3.h"
#include "boss/thz3.h"

static const fight_t *const FIGHTS[] = {&GFZ3, &THZ3};

// ---- getting him stuck -------------------------------------------------------------------------
//
// After a hit the boss flies about 300 map units away. When something blocks his way he loses all
// his speed and stays there until the next hit. Against a wall, he can be kept in one spot for the
// rest of the fight. An early hit in the open is often worth less than a later one that leaves him
// at a wall.
//
// So with `pin`, the states are divided into bands by how much room he has left, and every band has
// its own share of the beam. Early hits in the open then cannot push out the states where he is
// stuck.

#define BANDS 5
static const int BAND[BANDS] = {20, 80, 160, 280, ROOM_LIMIT}; // the most room in each band
// About how many frames later than the earliest possible the next hits come, by band. From fights
// that were searched before: none when something stops him within 160 units, 2 or more in the open.
// It is an estimate; the setting `open_cost` changes the 2.
static const int IN_OPEN[BANDS] = {0, 0, 0, 1, 1};

static int band_of(int room) {
    int band = 0;
    while (opt.pin && band < BANDS - 1 && room > BAND[band])
        band++;
    return band;
}

// ---- workers -----------------------------------------------------------------------------------

// The frame of a hit, one more if it was the slower kind. Hits are compared by this, because the
// next one can only come when the boss can be hit again.
static int counted(const result_t *result) {
    return result->frame + result->slow;
}

// Offers a state after a hit for the next level. The pool has MAX_BEAM groups of places. A group
// belongs to one parent, and the parent's fastest results stay there: 10, or with `pin` 4 for each
// band. With fewer parents than groups, each parent gets several, so that the next level still has
// many different states to start from.
static void keep(result_t *result, int parent) {
    player_state_t state = player_state();
    result->frame = g_frame;
    result->slow = slow_hit();
    result->parent = parent;
    result->key = hash_mix(hash_mix(hash_mix(7, quantize(state.x, opt.round_position)),
                                    quantize(state.y, opt.round_position)),
                           quantize(state.z, opt.round_position));
    result->key = hash_mix(hash_mix(hash_mix(result->key, quantize(state.momx, opt.round_momentum)),
                                    quantize(state.momy, opt.round_momentum)),
                           quantize(state.momz, opt.round_momentum));
    mobj_t *egg = boss();
    if (egg && (opt.pin || fight->look_ahead))
        // the same place for Metal means little if the boss is somewhere else
        result->key = hash_mix(hash_mix(result->key, quantize(UNITS(egg->x), 16)),
                               quantize(UNITS(egg->y), 16));
    if (opt.any_seed) result->key = hash_mix(result->key, result->seed & 7); // the luck differs
    if (opt.pin) {
        result->room =
            team->level < opt.hits ? fight->room() : 0; // after the last hit it is no use
    }
    int parents = team->level == 1 ? 1 : team->kept_states[team->level - 1];
    int group = parent + parents * (random_bits() % (MAX_BEAM / parents));
    int size = opt.pin ? PER_PARENT / BANDS : 10;
    result_t *places = &team->pool[group * PER_PARENT + band_of(result->room) * size];
    result_t *worst = NULL;
    // which place to use: that of the same result, else an empty one, else the slowest
    for (int i = 0; i < size; i++) {
        if (places[i].ok && places[i].key == result->key) {
            // the same result again: only a faster one counts
            if (counted(&places[i]) <= counted(result)) return;
            worst = &places[i];
            break;
        }
        if (worst && !worst->ok) continue;
        if (!worst || !places[i].ok || counted(&places[i]) > counted(worst) ||
            (counted(&places[i]) == counted(worst) && (random_bits() & 1)))
            worst = &places[i];
    }
    if (worst->ok && counted(worst) < counted(result)) return;
    worst->ok = 0;
    __sync_synchronize();
    memcpy(&worst->frame, &result->frame, offsetof(result_t, inputs) - offsetof(result_t, frame));
    memcpy(worst->inputs, result->inputs, result->count * sizeof *result->inputs);
    __sync_synchronize();
    worst->ok = 1;
}

// The frame of the hit, plus what it costs later if the boss is not stuck.
static int expected(const result_t *result) {
    return counted(result) + (opt.pin ? opt.open_cost * IN_OPEN[band_of(result->room)] : 0);
}

// Which of the kept states to go on from: any of them, or sometimes one that already led to a fast
// hit. With `pin`, half of the time the band is drawn first, because there are often only a few
// states in which the boss is stuck, and they need enough attempts too.
static int pick_parent(void) {
    if (team->level == 1) return 0;
    if (team->hits && chance(.2)) {
        result_t *fastest = NULL;
        for (int i = 0; i < 4; i++) {
            result_t *drawn = &team->pool[random_bits() % POOL];
            if (drawn->ok && (!fastest || expected(drawn) < expected(fastest))) fastest = drawn;
        }
        if (fastest) return fastest->parent;
    }
    int count = team->kept_states[team->level - 1], parent = random_bits() % count;
    if (opt.pin && chance(.5)) {
        int band = random_bits() % BANDS; // may be empty; then any state will do
        for (int tries = 0; tries < 2000; tries++) {
            int drawn = random_bits() % count;
            if (band_of(team->beam[team->level - 1][drawn].room) == band) return drawn;
        }
    }
    return parent;
}

// Gets to a kept state by playing all its inputs, takes a savestate there, and tries plan after
// plan from it. `from` is NULL on the first level, which starts from the start frame.
static void attempts(const result_t *from, int parent, result_t *result) {
    int level = team->level, inputs_before = from ? from->count : 0;
    result->seed = from ? from->seed : 0;
    if (from && opt.any_seed) P_SetRandSeed(from->seed);
    for (int i = 0; i < inputs_before; i++)
        play_frame(from->inputs[i]);
    if (from && g_frame != from->frame) _exit(3);
    if (inputs_before) memcpy(result->inputs, from->inputs, inputs_before * sizeof *result->inputs);
    snap_alloc();
    snap_take();
    if (fight->look_ahead && level < CAPSULE) {
        fight->look_ahead();
        snap_load();
    }
    for (int tries = level == 1 ? 100000 : 3000; tries && !team->stop; tries--) {
        result->count = inputs_before;
        if (!from && opt.any_seed) P_SetRandSeed(result->seed = (UINT32)random_bits());
        int hit = level == CAPSULE     ? plan_capsule(result)
                  : level == 1         ? fight->open(result)
                  : random_bits() % 12 ? plan_spindash(result)
                                       : plan_run(result);
        if (hit) {
            int frame = g_frame, best = team->best;
            __sync_fetch_and_add(&team->hits, 1);
            while (frame < best && !__sync_bool_compare_and_swap(&team->best, best, frame))
                best = team->best;
            if (!late()) keep(result, parent);
        }
        snap_load();
        __sync_fetch_and_add(&team->trials, 1);
    }
    _exit(0);
}

// Picks states and makes attempts from them until the level's time is up. There is one worker per
// processor thread. The attempts run in a child process, which starts as a copy of the game on the
// start frame.
static void worker(int id) {
    random_seed((unsigned long long)(now() * 1e6) ^ ((unsigned long long)(id + 1) << 40));
    result_t *result = shared_memory(sizeof *result);
    local_plans = shared_memory(sizeof *local_plans);
    path = shared_memory(sizeof *path);
    while (!team->stop) {
        int parent = pick_parent(), status;
        local_plans->count = 0;
        pid_t child = fork();
        if (!child)
            attempts(team->level > 1 ? &team->beam[team->level - 1][parent] : NULL, parent, result);
        waitpid(child, &status, 0);
        if (status) {
            __sync_fetch_and_add(&team->errors, 1);
            break;
        }
    }
    _exit(0);
}

// ---- levels ------------------------------------------------------------------------------------

// For sorting: the earliest hit first; with `pin`, what it costs later counts too.
static int by_expected(const void *a, const void *b) {
    return expected(*(result_t **)a) - expected(*(result_t **)b);
}

// The latest hit that is kept on a level: `slack` frames after `best`, the fastest of its band.
// With `beat`, it must also leave enough time for what is still to come: at least `gap` frames for
// every other hit, more if the boss is not stuck, and `capsule_wait` from the last hit to the
// capsule. Attempts may run longer than this, because a hit that is a little late still shows which
// plans work.
static int keep_until(int level, int band, int best) {
    int latest = best + team->slack[level];
    int needed =
        opt.beat - 1 - (level < CAPSULE ? opt.capsule_wait + opt.gap * (opt.hits - level) : 0);
    if (opt.pin && level < opt.hits) needed -= opt.open_cost * IN_OPEN[band];
    return opt.beat && needed < latest ? needed : latest;
}

// What select_beam() did, for the log.
typedef struct {
    int at_best; // results on the level's fastest frame
    int best[BANDS], kept[BANDS];
} selection_t;

// Chooses the states the next level starts from, and returns how many. Every band gets the same
// share of the beam (without `pin` there is only one). In a band, every frame from its fastest hit
// to the latest allowed one gets the same number of places. Of states that round to the same, only
// one is kept. With `pin`, places that are left over go to the best of the rest.
static int select_beam(int level, selection_t *selected) {
    static result_t *sorted[POOL];
    static uint64_t seen[MAX_BEAM];
    int count = 0, kept = 0, bands = opt.pin ? BANDS : 1;
    memset(selected, 0, sizeof *selected);
    for (int band = 0; band < bands; band++)
        selected->best[band] = 1 << 29;
    for (int i = 0; i < POOL; i++) {
        if (!team->pool[i].ok) continue;
        int band = band_of(team->pool[i].room);
        if (counted(&team->pool[i]) < selected->best[band])
            selected->best[band] = counted(&team->pool[i]);
        selected->at_best += team->pool[i].frame == team->best;
        sorted[count++] = &team->pool[i];
    }
    // shuffle, so that chance decides between hits on the same frame
    for (int i = count - 1; i > 0; i--) {
        int j = random_bits() % (i + 1);
        result_t *swap = sorted[i];
        sorted[i] = sorted[j], sorted[j] = swap;
    }
    qsort(sorted, count, sizeof *sorted, by_expected);
    int on_frame[BANDS][64] = {0}; // how many are kept, by band and frames after its fastest hit
    for (int pass = 0; pass < (opt.pin ? 2 : 1); pass++)
        for (int i = 0; i < count && kept < opt.beam; i++) {
            if (!sorted[i]) continue;
            int band = band_of(sorted[i]->room), best = selected->best[band];
            int latest = keep_until(level, band, best), after = counted(sorted[i]) - best;
            if (counted(sorted[i]) > latest || after >= 64) continue;
            int quota = opt.beam / bands / (latest - best + 1);
            if (!pass && on_frame[band][after] >= (quota ? quota : 1)) continue;
            int duplicate = 0;
            for (int other = 0; other < kept && !duplicate; other++)
                duplicate = seen[other] == sorted[i]->key;
            if (!duplicate) {
                on_frame[band][after]++;
                selected->kept[band]++;
                seen[kept] = sorted[i]->key;
                team->beam[level][kept++] = *sorted[i];
            }
            sorted[i] = NULL;
        }
    return kept;
}

// Searches one level for its number of seconds. Returns how many states were kept.
static presence_t presence;    // the status in Discord; only the main process uses it
static const char *stage_name; // what the status calls the stage

// Updates the Discord status with the level being searched and the best frame found for it so far.
static void show_level(int level) {
    char details[160], what[48], state[128];
    snprintf(details, sizeof details, "boss: %s", stage_name);
    if (level == CAPSULE)
        snprintf(what, sizeof what, "capsule");
    else
        snprintf(what, sizeof what, "hit %d of %d", level, opt.hits);
    if (team->best >= 1 << 29)
        snprintf(state, sizeof state, "%s: nothing found yet", what);
    else
        snprintf(state, sizeof state, "%s: best at frame %d", what, team->best);
    presence_update(&presence, details, state);
}

static int run_level(int level) {
    double began = now();
    selection_t selected = {0};
    for (int i = 0; i < POOL; i++)
        team->pool[i].ok = 0;
    team->best = 1 << 29;
    team->trials = team->hits = 0;
    team->jump_best = 1 << 29;
    team->level = level;
    team->stop = 0;
    if (level > 2 && level < CAPSULE) { // start with some plans that worked for the hit before
        int known =
            team->plans_found[level - 1] < MAX_PLANS ? team->plans_found[level - 1] : MAX_PLANS;
        for (int i = 0; i < known / 4; i++)
            team->plan[level][i] = team->plan[level - 1][random_bits() % known];
        team->plans_found[level] = known / 4;
    }
    for (int i = 0; i < opt.workers; i++)
        if (!fork()) worker(i + level * 100);
    while (now() - began < opt.seconds[level] && !team->errors) {
        usleep(50000);
        show_level(level);
    }
    team->stop = 1;
    while (wait(NULL) > 0) {
    }
    if (team->errors) {
        printf("STOPPED: a state did not replay, or a worker crashed\n");
        exit(3);
    }
    team->kept_states[level] = team->hits ? select_beam(level, &selected) : 0;
    printf("level %d: best frame %d (%d there, %d kept), %ld trials, %ld hits, %.0fs", level,
           team->hits ? team->best : -1, selected.at_best, team->kept_states[level], team->trials,
           team->hits, now() - began);
    if (opt.jump > 0 && team->jump_best < 1 << 29)
        printf("; without a spindash: %d", team->jump_best);
    if (opt.pin && level < opt.hits) {
        printf("; by the boss's room");
        for (int band = 0; band < BANDS; band++)
            if (selected.best[band] && selected.best[band] < 1 << 29)
                printf(" <=%d: %d (%d kept)", BAND[band], selected.best[band], selected.kept[band]);
    }
    printf("\n");
    return team->kept_states[level];
}

// ---- saved levels ------------------------------------------------------------------------------

// Writes (`out`) or reads this many bytes. Returns 0 if that fails.
static int whole(int file, void *data, size_t bytes, int out) {
    for (size_t done = 0; done < bytes;) {
        ssize_t got = out ? write(file, (char *)data + done, bytes - done)
                          : read(file, (char *)data + done, bytes - done);
        if (got <= 0) return 0;
        done += got;
    }
    return 1;
}

// Writes a level's kept states and good plans to a file in the folder `out`, or reads them back.
// Only use such a file with the same build and the same movie: it checks the start frame and the
// sizes, but cannot notice a changed movie.
static int level_file(const char *out, int level, int save) {
    char path[4200];
    int expected[4] = {sizeof(result_t), opt.start, level, MAX_PLANS}, header[4];
    memcpy(header, expected, sizeof header);
    snprintf(path, sizeof path, "%s/level%d.bin", out, level);
    int file = open(path, save ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY, 0644);
    int ok = file >= 0 && whole(file, header, sizeof header, save) &&
             !memcmp(header, expected, sizeof header) &&
             whole(file, &team->kept_states[level], sizeof(int), save) &&
             team->kept_states[level] > 0 && team->kept_states[level] <= MAX_BEAM &&
             whole(file, (void *)&team->plans_found[level], sizeof(int), save) &&
             whole(file, team->plan[level], sizeof team->plan[level], save) &&
             whole(file, team->beam[level], team->kept_states[level] * sizeof(result_t), save);
    if (file >= 0) ok &= !close(file);
    if (!ok) printf("STOPPED: cannot %s %s\n", save ? "write" : "use", path);
    return ok;
}

int main(int argc, char **argv) {
    snap_reexec(argv);
    setvbuf(stdout, NULL, _IOLBF, 0);
    config_t config = {0};
    int ok = argc > 1 && cfg_file(&config, argv[1]), nmovie;
    for (int i = 2; i < argc; i++)
        ok &= cfg_line(&config, argv[i]);
    if (!ok) {
        fprintf(stderr, "usage: boss <config> [key=value ...]\n");
        return 1;
    }
    char *work = strdup(cfg_str(&config, "work", "work")), *out;
    input_t *movie = load_movie(cfg_str(&config, "movie", "movie.bin"), &nmovie);
    if (!(out = realpath(cfg_str(&config, "out", "."), NULL))) {
        perror("out");
        return 1;
    }
    team = shared_memory(sizeof *team);
    const char *name = cfg_str(&config, "fight", "gfz3");
    for (size_t i = 0; i < sizeof FIGHTS / sizeof *FIGHTS; i++)
        if (!strcmp(name, FIGHTS[i]->name)) fight = FIGHTS[i];
    if (!fight) {
        fprintf(stderr, "unknown fight: %s\n", name);
        return 1;
    }
    opt.start = cfg_num(&config, "start", 0);
    opt.hits = cfg_num(&config, "hits", fight->hits);
    opt.workers = cfg_num(&config, "workers", sysconf(_SC_NPROCESSORS_ONLN));
    opt.from = cfg_num(&config, "from", 1);
    opt.to = cfg_num(&config, "to", opt.hits + 1);
    opt.beat = cfg_num(&config, "beat", 0);
    opt.gap = cfg_num(&config, "gap", fight->gap);
    opt.pin = cfg_num(&config, "pin", 0);
    opt.open_cost = cfg_num(&config, "open_cost", 2);
    opt.ties = cfg_num(&config, "ties", 0);
    opt.any_seed = cfg_num(&config, "any_seed", 0);
    opt.jump = cfg_num(&config, "jump", 0);
    opt.jump_speed = cfg_num(&config, "jump_speed", 25);
    opt.capsule_wait = cfg_num(&config, "capsule_wait", fight->capsule_wait);
    opt.beam = cfg_num(&config, "beam", MAX_BEAM);
    opt.cap_x = cfg_num(&config, "capsule_x", fight->cap_x);
    opt.cap_y = cfg_num(&config, "capsule_y", fight->cap_y);
    opt.round_position = cfg_num(&config, "quantize_position", 8);
    opt.round_momentum = cfg_num(&config, "quantize_momentum", 1);
    opt.reuse_local = cfg_num(&config, "reuse_local", .2);
    opt.reuse_global = cfg_num(&config, "reuse_global", .2);
    const char *list = cfg_str(&config, "seconds", "150");
    for (int i = 1; i < MAX_LEVEL; i++) { // the last number counts for the levels after it too
        opt.seconds[i] = atof(list);
        if (strchr(list, ',')) list = strchr(list, ',') + 1;
    }
    list = cfg_str(&config, "slack", fight->slack);
    for (int i = 1; i < MAX_LEVEL; i++) {
        team->slack[i] = list ? atoi(list) : 2;
        if (list && (list = strchr(list, ','))) list++;
    }
    presence_start(&presence, cfg_str(&config, "discord", NULL));
    stage_name = cfg_str(&config, "discord_stage", presence_default_name(argv[1]));
    if (cfg_unknown(&config)) return 1;
    CAPSULE = opt.hits + 1;
    if (CAPSULE >= MAX_LEVEL || opt.beam < 1 || opt.beam > MAX_BEAM || opt.start >= nmovie ||
        opt.from < 1 || opt.to < opt.from || opt.to > CAPSULE || (opt.pin && !fight->room)) {
        fprintf(stderr, "a setting is out of range\n");
        return 1;
    }
    team->slack[CAPSULE] = 0;
    random_seed((unsigned long long)(now() * 1e6));
    if (opt.from > 1 && !level_file(out, opt.from - 1, 0)) return 1;
    // play the movie up to the start frame; all workers begin there
    start_game(work);
    while (g_frame < opt.start)
        play_frame(movie[g_frame]);
    if (gamemap != fight->map || !boss()) {
        dprintf(2, "fight %s is on map %d, but on frame %d the movie is on map %d%s\n", fight->name,
                fight->map, g_frame, gamemap, gamemap == fight->map ? ", without the boss" : "");
        return 1;
    }
    go_headless();
    long trials = 0;
    for (int level = opt.from; level <= opt.to; level++) {
        if (!run_level(level)) {
            printf(team->hits ? "nothing fast enough\n" : "nothing landed\n");
            return 2;
        }
        trials += team->trials;
        if (level < CAPSULE && !level_file(out, level, 1)) return 1;
    }
    if (opt.to < CAPSULE) {
        printf("result: stopped after level %d, %ld trials\n", opt.to, trials);
        fflush(stdout);
        _exit(0);
    }
    const result_t *best = &team->beam[CAPSULE][0];
    printf("result: frame %d (%d frames), %ld trials\n", best->frame, best->count, trials);
    if (opt.any_seed) printf("seed: %u on frame %d\n", best->seed, opt.start);
    if (!save_inputs(out, best->inputs, best->count)) return 1;
    // with `ties`: every other kept press on the same frame too, as tie2.bin, tie3.bin and so on
    for (int i = 1, n = 1; opt.ties && i < team->kept_states[CAPSULE]; i++) {
        const result_t *tie = &team->beam[CAPSULE][i];
        if (tie->frame != best->frame) continue;
        char name[32];
        snprintf(name, sizeof name, "tie%d.bin", ++n);
        if (!save_inputs_as(out, name, tie->inputs, tie->count)) return 1;
        if (opt.any_seed) printf("seed of %s: %u\n", name, tie->seed);
    }
    fflush(stdout);
    _exit(0);
}
