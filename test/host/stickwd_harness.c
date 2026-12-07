// Runs the firmware's own stickwd_core.c (test_stickwd.py builds it with ASan/UBSan): when a radio's stick gets a
// reset and which one, as dongle.c feeds it USB errors, writes to the stick and bytes from it.
//
//   stickwd_harness selftest

#include <stdio.h>
#include <string.h>

#include "stickwd_core.h"

static int g_fail;
#define CHECK(c, ...)                                   \
    do {                                                \
        if (!(c)) {                                     \
            printf("FAIL %s:%d: ", __func__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            g_fail++;                                   \
        }                                               \
    } while (0)

#define S (1000LL * 1000)
#define T0 (3600 * S)  // an hour after boot: no special case for small clocks

// A stick that has been working: it answered the client.
static sw_t working(void) {
    sw_t s;
    sw_init(&s);
    sw_tx(&s, T0);
    sw_rx(&s);
    return s;
}

// The night it happened: both sticks behind the hub report a failed transfer at once and nothing is read after that.
// Each one is reopened at the next check, and reading again ends it.
static void t_usb_error_reopens(void) {
    sw_t s = working();
    CHECK(sw_check(&s, T0 + S) == SW_NONE, "healthy: nothing to do");
    sw_usb_error(&s);
    CHECK(sw_check(&s, T0 + 2 * S) == SW_REOPEN, "a USB error: reopen at once");
    CHECK(sw_check(&s, T0 + 3 * S) == SW_NONE, "one error, one step");
    CHECK(sw_check(&s, T0 + 2 * S + SW_ERR_GAP_US) == SW_NONE, "the error that was acted on doesn't count again");
    sw_closed(&s);
    sw_tx(&s, T0 + 4 * S);
    sw_rx(&s);  // the client's next frame is answered
    CHECK(s.step == 0, "answering ends the episode");
    sw_usb_error(&s);
    CHECK(sw_check(&s, T0 + 30 * S) == SW_REOPEN, "a later error starts over with a reopen");
}

// The reopen didn't help: the next error escalates, but not within the same burst.
static void t_escalation_on_errors(void) {
    sw_t s = working();
    sw_usb_error(&s);
    CHECK(sw_check(&s, T0) == SW_REOPEN, "first: reopen");
    sw_closed(&s);
    sw_usb_error(&s);  // the reopened port fails too, right away
    CHECK(sw_check(&s, T0 + 1 * S) == SW_NONE, "within the gap: wait (one burst is one step)");
    CHECK(sw_check(&s, T0 + SW_ERR_GAP_US - 1) == SW_NONE, "just inside the gap: still wait");
    CHECK(sw_check(&s, T0 + SW_ERR_GAP_US) == SW_POWER_CYCLE, "the error is still there after the gap: power cycle");
    sw_closed(&s);
    sw_usb_error(&s);
    CHECK(sw_check(&s, T0 + SW_ERR_GAP_US + 1 * S) == SW_NONE, "gap again");
    CHECK(sw_check(&s, T0 + 2 * SW_ERR_GAP_US) == SW_REBOOT, "still failing: restart the bridge");
}

// An error the old port reported while it was being closed (the power-off window) doesn't count against the new one.
static void t_closed_forgets_old_errors(void) {
    sw_t s = working();
    sw_usb_error(&s);
    CHECK(sw_check(&s, T0) == SW_REOPEN, "reopen");
    sw_usb_error(&s);  // from the old port, before it was closed
    sw_closed(&s);
    CHECK(sw_check(&s, T0 + SW_ERR_GAP_US + 1) == SW_NONE, "the old port's error is forgotten");
    sw_tx(&s, T0 + SW_ERR_GAP_US + 1);
    CHECK(sw_check(&s, T0 + SW_ERR_GAP_US + 1 + SW_SILENT_US) == SW_POWER_CYCLE, "but silence after the reopen still escalates");
}

// No error from the driver, but a stick that answered before stops answering a client that keeps writing.
static void t_silence(void) {
    sw_t s = working();
    int64_t t = T0 + 10 * S;
    sw_tx(&s, t);
    sw_tx(&s, t + 5 * S);  // later writes don't move the start
    CHECK(sw_check(&s, t + SW_SILENT_US - 1) == SW_NONE, "silent, but not long enough");
    CHECK(sw_check(&s, t + SW_SILENT_US) == SW_REOPEN, "30 s without an answer: reopen");
    CHECK(sw_check(&s, t + 2 * SW_SILENT_US) == SW_NONE, "the silence that was acted on doesn't count again");
    sw_closed(&s);
    CHECK(sw_check(&s, t + 3 * SW_SILENT_US) == SW_NONE, "nobody writes after the reopen: nothing to judge");
    int64_t t2 = t + 3 * SW_SILENT_US;
    sw_tx(&s, t2);
    CHECK(sw_check(&s, t2 + SW_SILENT_US) == SW_POWER_CYCLE, "written to and still silent: power cycle");
    sw_closed(&s);
    sw_tx(&s, t2 + SW_SILENT_US + S);
    CHECK(sw_check(&s, t2 + 2 * SW_SILENT_US + S) == SW_REBOOT, "and again: restart");
}

// Writes that are answered, however late in a busy stretch, are fine; so is a stick nobody writes to.
static void t_answered_is_healthy(void) {
    sw_t s = working();
    for (int i = 0; i < 100; i++) {
        sw_tx(&s, T0 + i * 20 * S);
        if (i % 2 == 0) sw_rx(&s);  // every other write answered: never more than 20 s without an answer
        CHECK(sw_check(&s, T0 + i * 20 * S + 20 * S - 1) == SW_NONE, "answered within the limit (%d)", i);
    }
    sw_t idle = working();
    CHECK(sw_check(&idle, T0 + 100 * SW_SILENT_US) == SW_NONE, "an idle stick nobody writes to is never stuck");
}

// A stick that never answered since it was plugged in may only be set up wrongly: silence is no fault, and an error
// gets a reopen but never a power cycle or a restart that would disturb the other radios.
static void t_never_answered(void) {
    sw_t s;
    sw_init(&s);
    sw_tx(&s, T0);
    CHECK(sw_check(&s, T0 + 100 * SW_SILENT_US) == SW_NONE, "never answered: silence is no fault (wrong baud, wrong client)");
    sw_usb_error(&s);
    CHECK(sw_check(&s, T0 + 100 * SW_SILENT_US) == SW_REOPEN, "an error still gets a reopen");
    int64_t t = T0 + 100 * SW_SILENT_US;
    for (int i = 1; i < 20; i++) {
        sw_usb_error(&s);
        CHECK(sw_check(&s, t + i * SW_ERR_GAP_US) == SW_NONE, "no power cycle or restart for a stick that never answered (%d)", i);
    }
    sw_usb_error(&s);
    CHECK(sw_check(&s, t + SW_RETRY_US) == SW_REOPEN, "another reopen after the retry wait");
    sw_rx(&s);
    sw_usb_error(&s);
    CHECK(sw_check(&s, t + SW_RETRY_US + S) == SW_REOPEN && s.answered, "once it answers it is a working stick");
}

// After the restart step the radio does nothing more until the retry wait has passed (on the bridge the restart
// clears it all anyway; this covers a restart that didn't happen).
static void t_retry_after_last_step(void) {
    sw_t s = working();
    int64_t t = T0;
    for (int i = 0; i < 3; i++) {
        sw_usb_error(&s);
        t += SW_ERR_GAP_US;
        sw_check(&s, t);
        sw_closed(&s);
    }
    CHECK(s.step == 3, "all three steps taken");
    sw_usb_error(&s);
    CHECK(sw_check(&s, t + SW_RETRY_US - 1) == SW_NONE, "nothing during the retry wait");
    CHECK(sw_check(&s, t + SW_RETRY_US) == SW_REOPEN, "then it starts over");
}

// A different stick, or a new baud, starts from nothing known.
static void t_init(void) {
    sw_t s = working();
    sw_usb_error(&s);
    sw_check(&s, T0);
    sw_init(&s);
    CHECK(!s.answered && !s.err_pending && s.step == 0 && s.waiting_since_us == 0, "init forgets everything");
    CHECK(strcmp(sw_action_name(SW_REOPEN), "reopen") == 0 && strcmp(sw_action_name(SW_POWER_CYCLE), "USB power cycle") == 0 &&
              strcmp(sw_action_name(SW_REBOOT), "restart") == 0 && strcmp(sw_action_name(SW_NONE), "") == 0,
          "action names");
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "selftest") != 0) {
        fprintf(stderr, "usage: stickwd_harness selftest\n");
        return 2;
    }
    t_usb_error_reopens();
    t_escalation_on_errors();
    t_closed_forgets_old_errors();
    t_silence();
    t_answered_is_healthy();
    t_never_answered();
    t_retry_after_last_step();
    t_init();
    printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "all passed", g_fail);
    return g_fail ? 1 : 0;
}
