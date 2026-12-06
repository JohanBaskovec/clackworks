#include "eventq.h"

#include <stdlib.h>

static bool before(const ClackEvent *x, const ClackEvent *y)
{
    return x->time != y->time ? x->time < y->time : x->seq < y->seq;
}

void clack_eventq_init(ClackEventQueue *q)
{
    q->heap = NULL;
    q->len = q->cap = 0;
    q->next_seq = 0;
}

void clack_eventq_free(ClackEventQueue *q)
{
    free(q->heap);
    clack_eventq_init(q);
}

void clack_eventq_clear(ClackEventQueue *q)
{
    q->len = 0;
}

bool clack_eventq_push(ClackEventQueue *q, uint64_t time, uint8_t kind, uint32_t index,
                       uint8_t value, uint32_t gen)
{
    if (q->len == q->cap) {
        size_t cap = q->cap ? q->cap * 2 : 256;
        ClackEvent *p = realloc(q->heap, cap * sizeof *p);
        if (!p)
            return false;
        q->heap = p;
        q->cap = cap;
    }
    ClackEvent ev = {time, q->next_seq++, index, gen, kind, value};

    /* Sift up. */
    size_t i = q->len++;
    while (i > 0) {
        size_t parent = (i - 1) / 2;
        if (!before(&ev, &q->heap[parent]))
            break;
        q->heap[i] = q->heap[parent];
        i = parent;
    }
    q->heap[i] = ev;
    return true;
}

void clack_eventq_pop(ClackEventQueue *q, ClackEvent *out)
{
    *out = q->heap[0];
    ClackEvent last = q->heap[--q->len];
    if (q->len == 0)
        return;

    /* Sift the last event down from the root. */
    size_t i = 0;
    for (;;) {
        size_t child = 2 * i + 1;
        if (child >= q->len)
            break;
        if (child + 1 < q->len && before(&q->heap[child + 1], &q->heap[child]))
            child++;
        if (!before(&q->heap[child], &last))
            break;
        q->heap[i] = q->heap[child];
        i = child;
    }
    q->heap[i] = last;
}
