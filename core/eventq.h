/*
 * The event queue: pending changes ordered by time.
 *
 * Events at the same tick come out in the order they were pushed (a sequence
 * number breaks ties), so a simulation is deterministic.
 *
 * This is a binary heap. M2 replaces it with a hierarchical timing wheel
 * (design.md §5.3), keeping this interface.
 */
#ifndef CLACK_EVENTQ_H
#define CLACK_EVENTQ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t time;
    uint64_t seq;
    uint32_t index; /* node or relay, depending on kind */
    uint32_t gen;   /* generation, to recognise superseded events */
    uint8_t kind;
    uint8_t value;
} ClackEvent;

typedef struct {
    ClackEvent *heap;
    size_t len, cap;
    uint64_t next_seq;
} ClackEventQueue;

void clack_eventq_init(ClackEventQueue *q);
void clack_eventq_free(ClackEventQueue *q);
void clack_eventq_clear(ClackEventQueue *q);

/* Returns false when out of memory. */
bool clack_eventq_push(ClackEventQueue *q, uint64_t time, uint8_t kind, uint32_t index,
                       uint8_t value, uint32_t gen);

static inline bool clack_eventq_empty(const ClackEventQueue *q)
{
    return q->len == 0;
}

/* The earliest event; the queue must not be empty. */
static inline const ClackEvent *clack_eventq_peek(const ClackEventQueue *q)
{
    return &q->heap[0];
}

/* Removes the earliest event into *out; the queue must not be empty. */
void clack_eventq_pop(ClackEventQueue *q, ClackEvent *out);

#endif
