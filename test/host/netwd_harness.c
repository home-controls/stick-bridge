// Checks the firmware's own netwd_core.c, the network watchdog's rules (test_netwd.py builds it with ASan/UBSan): when a
// network that doesn't answer pings means a restart, and when it can't be told from one that never answers them.
//
//   netwd_harness selftest

#include <stdio.h>

#include "netwd_core.h"

#define WARN 4
#define LIMIT 20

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

static nw_action_t silent(nw_t *s) { return nw_check(s, false, WARN, LIMIT); }
static nw_action_t answer(nw_t *s) { return nw_check(s, true, WARN, LIMIT); }

// A gateway that drops pings (or none set) and no client yet: never a restart, however long.
static void t_never_answered(void) {
    nw_t s = {0};
    for (int i = 0; i < 10 * LIMIT; i++) CHECK(silent(&s) == NW_NONE, "check %d", i);
}

// It worked, then went away: a warning at 2 minutes, the restart at 10.
static void t_went_away(void) {
    nw_t s = {0};
    CHECK(answer(&s) == NW_NONE, "first answer");
    for (int i = 1; i <= LIMIT; i++) {
        nw_action_t want = i == WARN ? NW_WARN : i == LIMIT ? NW_RESTART : NW_NONE, got = silent(&s);
        CHECK(got == want, "silent check %d: %d, want %d", i, got, want);
    }
}

static void t_comes_back(void) {
    nw_t s = {0};
    answer(&s);
    for (int i = 1; i < WARN; i++) silent(&s);
    CHECK(answer(&s) == NW_NONE, "a short gap isn't worth an event");
    for (int i = 1; i < LIMIT; i++) silent(&s);
    CHECK(answer(&s) == NW_BACK, "back after the warning");
    for (int i = 1; i < LIMIT; i++) CHECK(silent(&s) != NW_RESTART, "the count started over (%d)", i);
    CHECK(silent(&s) == NW_RESTART, "and runs to the limit again");
}

// A cable that is pulled starts the count over, but what is known stays known, and it proves nothing by itself.
static void t_idle(void) {
    nw_t s = {0};
    answer(&s);
    for (int i = 1; i < LIMIT; i++) silent(&s);
    nw_idle(&s);
    CHECK(silent(&s) == NW_NONE, "counted from zero after the cable");
    for (int i = 2; i < LIMIT; i++) silent(&s);
    CHECK(silent(&s) == NW_RESTART, "still a network that once answered");
    nw_t never = {0};
    nw_idle(&never);
    for (int i = 0; i < 2 * LIMIT; i++) CHECK(silent(&never) == NW_NONE, "no link proves nothing");
}

// A client connected before the first round of pings (the usual start) proves the network: when it goes away and
// nothing answers, the warning and the restart come as for a ping that once answered.
static void t_client(void) {
    nw_t s = {0};
    nw_client(&s);
    for (int i = 1; i <= LIMIT; i++) {
        nw_action_t want = i == WARN ? NW_WARN : i == LIMIT ? NW_RESTART : NW_NONE, got = silent(&s);
        CHECK(got == want, "silent check %d after the client: %d, want %d", i, got, want);
    }
    nw_t back = {0};
    nw_client(&back);
    for (int i = 1; i < LIMIT; i++) silent(&back);
    nw_client(&back);
    for (int i = 1; i < LIMIT; i++) CHECK(silent(&back) != NW_RESTART, "a client that comes back starts the count over (%d)", i);
    CHECK(silent(&back) == NW_RESTART, "and it runs to the limit again");
}

int main(void) {
    t_never_answered();
    t_went_away();
    t_comes_back();
    t_idle();
    t_client();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
