#pragma once
// A hard deadline for a whole HTTP request, redirects, headers and body (updater.c, fwcat.c).
//
// A deadline checked between esp_http_client_read() calls doesn't bound a download: one call keeps reading until
// it has all the bytes it asked for, and the client's timeout applies to each socket read inside it, so a server
// that sends a byte every 19 s (under the 20 s timeout) holds a single 4 KB read for about 21 hours
// (esp_http_client_fetch_headers() does the same with the headers). Here a one-shot timer shuts the watched
// connection's socket at the deadline instead, as web.c's monitor does to the web server's sockets: a read blocked
// in it returns at once with an error.
//
//   http_cutoff_t co;
//   http_cutoff_start(&co, 300 * 1000000LL);
//   ... open, then http_cutoff_watch(&co, client) for each connection (a redirect is a new one) ...
//   while (!http_cutoff_late(&co) && (r = esp_http_client_read(client, ...)) > 0) ...
//   http_cutoff_unwatch(&co);         // before esp_http_client_cleanup(): the socket must outlive the timer
//   esp_http_client_cleanup(client);
//
// Every function takes NULL (no deadline): late() is then false.

#include <stdbool.h>
#include <stdint.h>

#include "esp_http_client.h"
#include "esp_timer.h"

typedef struct {
    int64_t deadline_us;       // esp_timer_get_time() at which the request is cut off
    esp_timer_handle_t timer;  // while watching a connection (NULL otherwise, or when none could be made)
    int fd;                    // the watched connection's socket
    bool fired;                // the timer shut a socket (atomic access)
    bool done;                 // its callback has finished with fd (atomic access)
} http_cutoff_t;

// The deadline: in_us from now.
void http_cutoff_start(http_cutoff_t *co, int64_t in_us);
// Shuts c's socket at the deadline (c is open). One connection at a time: unwatch before watching the next.
void http_cutoff_watch(http_cutoff_t *co, esp_http_client_handle_t c);
// Stops watching, waiting for a timer callback already running, so the socket can be closed after it.
void http_cutoff_unwatch(http_cutoff_t *co);
// true once the deadline has passed: a read or an open that failed by then failed for that.
bool http_cutoff_late(const http_cutoff_t *co);
