// Checks the firmware's own outq_core.c (test_outq.py builds it with ASan/UBSan): the ring keeps every byte in
// order through any mix of pushes and partial sends, refuses what doesn't fit, and times stalls the way bridge.c
// uses it (a simulated client that takes nothing for a while, then everything).
//
//   outq_harness selftest

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "outq_core.h"

static int fails, checks;
#define CHECK(c, ...)                \
    do {                             \
        checks++;                    \
        if (!(c)) {                  \
            fails++;                 \
            printf("FAIL %s: ", #c); \
            printf(__VA_ARGS__);     \
            printf("\n");            \
        }                            \
    } while (0)

static uint32_t rng = 12345;
static uint32_t rnd(void) { return rng = rng * 1103515245u + 12345u; }

int main(void) {
    static uint8_t mem[257], src[100000], out[100000];
    oq_t q;
    // ---- basics
    oq_init(&q, mem, sizeof mem, 0);
    const uint8_t *p;
    CHECK(oq_peek(&q, &p) == 0 && p == NULL, "empty peek");
    CHECK(oq_push(&q, (const uint8_t *)"hello", 5) && q.len == 5, "push");
    CHECK(!oq_push(&q, src, sizeof mem - 4), "refuses what doesn't fit (all or none)");
    CHECK(q.len == 5, "a refused push changes nothing");
    CHECK(oq_push(&q, src, sizeof mem - 5) && q.len == sizeof mem, "fills exactly");
    CHECK(!oq_push(&q, src, 1), "full");
    CHECK(oq_push(&q, src, 0), "zero bytes always fit");
    oq_reset(&q, 0);
    CHECK(q.len == 0 && q.head == 0, "reset");
    oq_t none;
    oq_init(&none, NULL, 64, 0);
    CHECK(!oq_push(&none, src, 1), "no memory: nothing fits (the caller drops the client)");

    // ---- random pushes and partial sends keep every byte, in order, across the wrap
    for (size_t i = 0; i < sizeof src; i++) src[i] = (uint8_t)rnd();
    oq_init(&q, mem, sizeof mem, 0);
    size_t in = 0, got = 0;
    int64_t t = 0;
    while (got < sizeof src) {
        size_t n = rnd() % 90;
        if (in + n > sizeof src) n = sizeof src - in;
        if (n && oq_push(&q, src + in, n)) in += n;
        size_t want = rnd() % 70;  // what the "socket" takes this time (may be 0: blocked)
        while (want) {
            size_t run = oq_peek(&q, &p);
            if (!run) break;
            size_t take = run < want ? run : want;
            memcpy(out + got, p, take);
            got += take;
            want -= take;
            oq_consume(&q, take, ++t);
        }
        if (in == sizeof src && q.len == 0) break;
    }
    CHECK(got == sizeof src && memcmp(src, out, sizeof src) == 0, "%zu of %zu bytes, in order", got, sizeof src);
    CHECK(q.peak <= sizeof mem && q.peak > 0, "peak %zu", q.peak);

    // ---- a stall: the client takes nothing for 15 s, then everything (the bridge's 20 s limit: kept)
    const int64_t S = 1000000, LIMIT = 20 * S;
    oq_init(&q, mem, sizeof mem, 0);
    CHECK(!oq_stuck(&q, 100 * S, LIMIT), "empty is never stuck");
    oq_push(&q, src, 50);
    oq_blocked(&q, 1 * S);
    CHECK(q.stall_since_us == 1 * S, "stall starts at the first blocked send");
    oq_blocked(&q, 5 * S);
    CHECK(q.stall_since_us == 1 * S, "later blocked sends keep the start");
    CHECK(!oq_stuck(&q, 15 * S, LIMIT), "15 s without progress isn't stuck yet");
    CHECK(oq_caught_up(&q, 15 * S) == 0, "not caught up while bytes wait");
    size_t run = oq_peek(&q, &p);
    oq_consume(&q, run, 16 * S);
    CHECK(q.len == 0, "drained");
    CHECK(oq_caught_up(&q, 16 * S) == 15 * S, "caught up after 15 s");
    CHECK(oq_caught_up(&q, 17 * S) == 0, "reported once");

    // ---- slow progress isn't stuck; no progress past the limit is
    oq_init(&q, mem, sizeof mem, 0);
    oq_push(&q, src, 200);
    oq_blocked(&q, 0);
    for (int s = 1; s <= 40; s++) {  // one byte out every second: slow, but moving
        oq_consume(&q, 1, s * S);
        CHECK(!oq_stuck(&q, s * S + S / 2, LIMIT), "moving at %d s", s);
    }
    CHECK(oq_stuck(&q, 40 * S + LIMIT + 1, LIMIT), "nothing out for over 20 s: stuck");
    CHECK(!oq_stuck(&q, 40 * S + LIMIT, LIMIT), "exactly the limit: not yet");
    oq_reset(&q, 100 * S);
    CHECK(!oq_stuck(&q, 100 * S + LIMIT, LIMIT) && q.stall_since_us == 0, "a reset forgets the stall");

    // ---- blocked on an empty queue isn't a stall
    oq_init(&q, mem, sizeof mem, 0);
    oq_blocked(&q, 3 * S);
    CHECK(q.stall_since_us == 0, "nothing waiting, no stall");

    printf("%d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
