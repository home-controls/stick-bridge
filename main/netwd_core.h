#pragma once
// When an unreachable network means the bridge should restart (no ESP-IDF here, so test/host/test_netwd.py checks it).
//
// watchdog.c pings the client's host and the gateway while no client is connected. Silence only counts once one of
// them has answered since the bridge started: a gateway that drops pings, or none set, looks exactly like a dead
// network, and restarting for it would loop every 10 minutes for as long as no client is connected (a bridge still
// being set up, Zigbee2MQTT stopped for maintenance). A network that worked and then went away gets its restart, and
// if that doesn't bring it back, no second one.

#include <stdbool.h>

typedef enum {
    NW_NONE = 0,
    NW_WARN,     // silent for warn_at checks in a row
    NW_BACK,     // answers again after a warning
    NW_RESTART,  // silent for limit checks in a row
} nw_action_t;

typedef struct {
    bool proved;  // something has answered since the bridge started
    int fails;    // silent checks in a row
} nw_t;

// Nothing to conclude right now: a client is connected (the network works), or there is no link or address.
void nw_idle(nw_t *s);
// One round of pings: did anything answer?
nw_action_t nw_check(nw_t *s, bool answered, int warn_at, int limit);
