#pragma once
// The web server's connection monitor, the rules with no ESP-IDF in them (web.c holds the locks, calls these and
// does the shutdown(); test/host/test_webmon.py checks the rules on the host).
//
// esp_http_server reads a request's headers in one go on its only task, so a client dripping header bytes, or an
// idle keep-alive, would hold every other page. Every socket gets a slot from accept to close:
//   - outside a handler for more than WM_STALL_US: it is sent a FIN (SHUT_WR); a browser closes its end
//   - still there WM_FIN_GRACE_US after the FIN: cut off (SHUT_RDWR)
//   - inside a handler: never a FIN (it would cut the reply short), but cut off after WM_BUSY_CAP_US, or
//     WM_BUSY_CAP_LONG_US for a handler that asked for it (uploads, log downloads, formatting a card)
//   - a request that arrives after the FIN is refused: its reply can't reach the client, and a browser retries a
//     keep-alive request that got none on a new connection, so running it could run a POST twice
//   - a handler that left its request's body unread: the server drops the rest after it; a dripped body gets
//     WM_PURGE_US, then the FIN

#include <stdbool.h>
#include <stdint.h>

#define WM_STALL_US (20 * 1000 * 1000LL)
#define WM_FIN_GRACE_US (5 * 1000 * 1000LL)
#define WM_BUSY_CAP_US (30 * 1000 * 1000LL)
#define WM_BUSY_CAP_LONG_US (900 * 1000 * 1000LL)
#define WM_PURGE_US (5 * 1000 * 1000LL)

typedef struct {
    int fd;           // -1 = free
    int64_t last_us;  // accept, or the end of its last request
    int64_t busy_us;  // when its current handler started
    int64_t fin_us;   // when it was sent a FIN for sitting idle (0 = not yet)
    bool busy;        // inside a handler
    bool long_ok;     // this handler may run up to WM_BUSY_CAP_LONG_US
    bool shut;        // cut off (SHUT_RDWR)
} wm_slot_t;

typedef enum { WM_NONE = 0, WM_FIN, WM_CUT } wm_action_t;

// All n slots free.
void wm_init(wm_slot_t *s, int n);
// A new socket. false when every slot is taken: that socket goes unwatched (its requests still run).
bool wm_open(wm_slot_t *s, int n, int fd, int64_t now);
// The socket is closed: its slot is free again.
void wm_close(wm_slot_t *s, int n, int fd);
// A request on fd is about to run. false, with nothing changed, when fd was already sent a FIN: refuse it.
// true (and the slot busy) otherwise, also for an unwatched fd.
bool wm_begin(wm_slot_t *s, int n, int fd, int64_t now);
// The request's handler returned. body_left: it didn't read the request's body.
void wm_end(wm_slot_t *s, int n, int fd, int64_t now, bool body_left);
// The running handler may take up to WM_BUSY_CAP_LONG_US.
void wm_allow_long(wm_slot_t *s, int n, int fd);
// One slot at the monitor's tick: what to do to its socket now (WM_FIN: shutdown(SHUT_WR), WM_CUT:
// shutdown(SHUT_RDWR)). The slot records it, so each is asked for once.
wm_action_t wm_tick(wm_slot_t *slot, int64_t now);
