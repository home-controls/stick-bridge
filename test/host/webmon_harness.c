// Checks the firmware's own webmon_core.c, the web server's connection monitor (test_webmon.py builds it with
// ASan/UBSan). Times are in seconds from an arbitrary start; each scenario names the rule it checks.
//
//   webmon_harness selftest

#include <stdio.h>

#include "webmon_core.h"

#define N 4
#define S(x) ((int64_t)((x) * 1000000.0 + 0.5))  // rounded: 7.1 s is 7100000 us, not 7099999
#define T0 S(1000)  // the bridge has been up a while: times are never near 0

static int fails, checks;

#define CHECK(c, ...)                                   \
    do {                                                \
        checks++;                                       \
        if (!(c)) {                                     \
            printf("FAIL %s:%d: ", __func__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            fails++;                                    \
        }                                               \
    } while (0)

static const char *act(wm_action_t a) { return a == WM_FIN ? "FIN" : a == WM_CUT ? "CUT" : "none"; }

static wm_slot_t *slot_of(wm_slot_t *s, int fd) {
    for (int i = 0; i < N; i++)
        if (s[i].fd == fd) return &s[i];
    return NULL;
}

// Every slot ticked at t, as the monitor does: what fd got (WM_NONE if nothing, or if fd has no slot).
static wm_action_t tick_all(wm_slot_t *s, int fd, int64_t t) {
    wm_action_t got = WM_NONE;
    for (int i = 0; i < N; i++) {
        int f = s[i].fd;
        wm_action_t a = wm_tick(&s[i], t);
        if (f == fd) got = a;
    }
    return got;
}

#define TICK(fd, t, want)                                                                                \
    do {                                                                                                 \
        wm_action_t _a = tick_all(s, fd, T0 + S(t));                                                     \
        CHECK(_a == (want), "fd %d at %.1f s: %s, want %s", fd, (double)(t), act(_a), act(want));        \
    } while (0)

// Idle keep-alive: FIN after 20 s, cut off 5 s later, nothing more after that.
static void t_idle(void) {
    wm_slot_t s[N];
    wm_init(s, N);
    CHECK(wm_open(s, N, 7, T0), "open");
    TICK(7, 19.9, WM_NONE);
    TICK(7, 20.0, WM_NONE);  // not past 20 s yet
    TICK(7, 20.1, WM_FIN);
    TICK(7, 21, WM_NONE);  // the FIN is asked for once
    TICK(7, 25.1, WM_NONE);  // grace: 5 s from the FIN (20.1), so until 25.1
    TICK(7, 25.2, WM_CUT);
    TICK(7, 40, WM_NONE);  // once
    CHECK(slot_of(s, 7)->shut, "shut recorded");
}

// The refusal: a request that arrives after the FIN doesn't run, and isn't marked busy (so the grace cut still
// comes); one that arrives before it runs.
static void t_refuse_after_fin(void) {
    wm_slot_t s[N];
    wm_init(s, N);
    wm_open(s, N, 5, T0);
    CHECK(wm_begin(s, N, 5, T0 + S(10)), "a request before the FIN runs");
    wm_end(s, N, 5, T0 + S(11), false);
    TICK(5, 31.5, WM_FIN);  // idle since 11 s
    wm_slot_t before = *slot_of(s, 5);
    CHECK(!wm_begin(s, N, 5, T0 + S(32)), "a request that crossed the FIN is refused");
    const wm_slot_t *after = slot_of(s, 5);
    CHECK(after->busy == before.busy && after->busy_us == before.busy_us && after->last_us == before.last_us &&
              after->fin_us == before.fin_us && after->long_ok == before.long_ok && after->shut == before.shut,
          "refusing changes nothing");
    CHECK(!wm_begin(s, N, 5, T0 + S(33)), "and so is the retry on the same socket");
    TICK(5, 36.6, WM_CUT);  // FIN at 31.5 + 5 s grace: refused requests don't hold the socket open
}

// A request in a handler never gets a FIN, however long it runs; it is cut off past its cap.
static void t_busy(void) {
    wm_slot_t s[N];
    wm_init(s, N);
    wm_open(s, N, 3, T0);
    CHECK(wm_begin(s, N, 3, T0 + S(1)), "begin");
    TICK(3, 25, WM_NONE);  // idle rule doesn't apply while busy
    TICK(3, 31, WM_NONE);  // 30 s cap from 1 s: until 31 s
    TICK(3, 31.1, WM_CUT);
    CHECK(slot_of(s, 3)->fin_us == 0, "no FIN for a busy socket");
}

// A long handler (upload): 900 s; the next request on the socket is back to 30 s.
static void t_long(void) {
    wm_slot_t s[N];
    wm_init(s, N);
    wm_open(s, N, 4, T0);
    wm_begin(s, N, 4, T0);
    wm_allow_long(s, N, 4);
    TICK(4, 31, WM_NONE);
    TICK(4, 900, WM_NONE);
    wm_end(s, N, 4, T0 + S(900), false);
    CHECK(wm_begin(s, N, 4, T0 + S(901)), "next request");
    TICK(4, 931, WM_NONE);
    TICK(4, 931.1, WM_CUT);  // long_ok didn't carry over
    wm_slot_t s2[N];
    wm_init(s2, N);
    wm_open(s2, N, 4, T0);
    wm_begin(s2, N, 4, T0);
    wm_allow_long(s2, N, 4);
    CHECK(wm_tick(&s2[0], T0 + S(900.1)) == WM_CUT, "long handler cut past 900 s");
}

// The end of a request restarts the idle clock; a body left unread gets 5 s, not 20.
static void t_end(void) {
    wm_slot_t s[N];
    wm_init(s, N);
    wm_open(s, N, 9, T0);
    wm_begin(s, N, 9, T0 + S(15));
    wm_end(s, N, 9, T0 + S(16), false);
    TICK(9, 30, WM_NONE);  // would be past 20 s since the accept
    TICK(9, 36, WM_NONE);
    TICK(9, 36.1, WM_FIN);
    wm_slot_t s2[N];
    wm_init(s2, N);
    wm_open(s2, N, 9, T0);
    wm_begin(s2, N, 9, T0 + S(1));
    wm_end(s2, N, 9, T0 + S(2), true);
    CHECK(wm_tick(&s2[0], T0 + S(7)) == WM_NONE, "unread body: 5 s to arrive");
    CHECK(wm_tick(&s2[0], T0 + S(7.1)) == WM_FIN, "unread body: FIN after 5 s");
}

// Slots: a closed socket's slot is free again; a reused socket number starts afresh (no stale FIN, which would
// refuse its first request); with every slot taken a socket goes unwatched and its requests still run.
static void t_slots(void) {
    wm_slot_t s[N];
    wm_init(s, N);
    for (int fd = 10; fd < 10 + N; fd++) CHECK(wm_open(s, N, fd, T0), "open %d", fd);
    CHECK(!wm_open(s, N, 99, T0), "no slot left");
    CHECK(wm_begin(s, N, 99, T0 + S(1)), "an unwatched socket's request runs");
    wm_end(s, N, 99, T0 + S(2), true);  // no slot: nothing to do, nothing touched
    TICK(10, 20.5, WM_FIN);
    CHECK(!wm_begin(s, N, 10, T0 + S(21)), "refused after its FIN");
    wm_close(s, N, 10);
    CHECK(slot_of(s, 10) == NULL, "closed: slot free");
    CHECK(wm_open(s, N, 10, T0 + S(22)), "the number comes back");
    CHECK(wm_begin(s, N, 10, T0 + S(22.5)), "a reused number's first request runs");
    wm_close(s, N, -1);  // ignored
    CHECK(!wm_open(s, N, -1, T0), "fd -1 never takes a slot (it marks a free one)");
    CHECK(wm_begin(s, N, -1, T0), "fd -1: nothing to refuse");
    wm_slot_t free_slot = {.fd = -1, .last_us = 0};
    CHECK(wm_tick(&free_slot, T0 + S(100)) == WM_NONE, "a free slot is left alone");
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    t_idle();
    t_refuse_after_fin();
    t_busy();
    t_long();
    t_end();
    t_slots();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
