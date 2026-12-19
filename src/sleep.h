// Makes a search faster in stages with thousands of objects: objects that cannot change how the
// player moves stop acting. They stay where they are, and the player still runs into them.
#ifndef SLEEP_H
#define SLEEP_H
#include "line.h"

// Is it more than `distance` map units from the whole line, seen from above?
static int far_from_line(const mobj_t *object, double distance) {
    for (int i = 0; i < guide->length; i++) {
        const player_state_t *at = &guide->line[i].state;
        double dx = UNITS(object->x) - at->x, dy = UNITS(object->y) - at->y;
        if (dx * dx + dy * dy <= distance * distance) return 0;
    }
    return 1;
}

// Seaweed, bubbles and the like, and rings and spikes that do not move.
static int is_scenery(const mobj_t *object) {
    if (object->momx || object->momy || object->momz) return 0;
    if (object->type == MT_RING || object->type == MT_COIN) return 1;
    if (object->type == MT_SPIKE || object->type == MT_WALLSPIKE)
        return object->state && object->state->tics == -1;
    return (object->flags & (MF_SCENERY | MF_NOBLOCKMAP)) &&
           !(object->flags &
             (MF_SOLID | MF_SPECIAL | MF_SHOOTABLE | MF_PUSHABLE | MF_SPRING | MF_ENEMY | MF_BOSS));
}

// Takes the scenery, and everything further than `distance` from the line, out of the game's list
// of objects that act on every frame. Returns how many. Call it before the first savestate.
static int put_to_sleep(double distance, int *total) {
    int asleep = 0;
    *total = 0;
    for (thinker_t *t = thlist[THINK_MOBJ].next, *next; t != &thlist[THINK_MOBJ]; t = next) {
        next = t->next;
        ++*total;
        const mobj_t *object = (const mobj_t *)t;
        if (object->player || (!is_scenery(object) && !far_from_line(object, distance))) continue;
        next->prev = t->prev;
        t->prev->next = next;
        asleep++;
    }
    return asleep;
}
#endif
