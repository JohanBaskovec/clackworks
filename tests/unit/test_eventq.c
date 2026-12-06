/* Tests for the event queue (core/eventq.c). */
#include "eventq.h"
#include "rng.h"
#include "suites.h"
#include "testlib.h"

static void test_time_order_then_push_order(void)
{
    ClackEventQueue q;
    clack_eventq_init(&q);
    /* Pushed out of order; ties at t=5 must come out in push order. */
    CHECK(clack_eventq_push(&q, 9, 1, 0, 0, 0));
    CHECK(clack_eventq_push(&q, 5, 1, 1, 0, 0));
    CHECK(clack_eventq_push(&q, 5, 1, 2, 0, 0));
    CHECK(clack_eventq_push(&q, 1, 1, 3, 0, 0));
    CHECK(clack_eventq_push(&q, 5, 1, 4, 0, 0));
    static const uint32_t expect[] = {3, 1, 2, 4, 0};
    for (int i = 0; i < 5; i++) {
        ClackEvent ev;
        CHECK(!clack_eventq_empty(&q));
        clack_eventq_pop(&q, &ev);
        CHECK_INT_EQ(ev.index, expect[i]);
    }
    CHECK(clack_eventq_empty(&q));
    clack_eventq_free(&q);
}

static void test_many_random_events_sorted(void)
{
    ClackEventQueue q;
    clack_eventq_init(&q);
    ClackRng rng;
    clack_rng_seed(&rng, 42);
    for (uint32_t i = 0; i < 10000; i++)
        CHECK(clack_eventq_push(&q, clack_rng_below(&rng, 500), 1, i, 0, 0));
    uint64_t last_time = 0, last_seq = 0;
    for (uint32_t i = 0; i < 10000; i++) {
        ClackEvent ev;
        clack_eventq_pop(&q, &ev);
        CHECK(ev.time > last_time || (ev.time == last_time && (i == 0 || ev.seq > last_seq)));
        last_time = ev.time;
        last_seq = ev.seq;
    }
    CHECK(clack_eventq_empty(&q));
    clack_eventq_free(&q);
}

void suite_eventq(void)
{
    RUN_TEST(test_time_order_then_push_order);
    RUN_TEST(test_many_random_events_sorted);
}
