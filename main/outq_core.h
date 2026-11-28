#pragma once
// A radio's bytes on their way to its TCP client (no ESP-IDF here, so test/host/test_outq.py checks it).
//
// The bridge used to send each chunk from the stick with a blocking send() and a 2 s timeout, and dropped the client
// when it ran out: a network or host stall of ~10 s (enough to fill lwIP's 5.7 KB send buffer at Zigbee rates, then
// 2 s) cost a full reconnect, and Zigbee2MQTT restarts on that. Now the bytes wait here (a ring in PSRAM) while the
// client isn't taking them, the stick keeps being read, and the client is only dropped when nothing has gone out for
// a long while (the caller's limit) or the ring is full.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *buf;
    size_t cap, head, len;     // ring: the oldest byte at head, len bytes waiting
    int64_t stall_since_us;    // first time a send couldn't take everything (0 = not stalled)
    int64_t last_progress_us;  // last time bytes went out (or the queue was reset)
    size_t peak;               // most bytes ever waiting
} oq_t;

void oq_init(oq_t *q, uint8_t *mem, size_t cap, int64_t now_us);
// Empty it (a new client, or the old one gone).
void oq_reset(oq_t *q, int64_t now_us);
// Adds n bytes, all or none: false when they don't fit (the caller drops the client).
bool oq_push(oq_t *q, const uint8_t *b, size_t n);
// The oldest waiting bytes that sit in one piece (*p, the count), 0 when empty.
size_t oq_peek(const oq_t *q, const uint8_t **p);
// n bytes went out.
void oq_consume(oq_t *q, size_t n, int64_t now_us);
// A send took less than offered: the client (or the path to it) is stalled.
void oq_blocked(oq_t *q, int64_t now_us);
// Stalled and caught up again: the queue emptied since oq_blocked. Returns how long the stall lasted (us), and
// forgets it; 0 when there was no stall to end.
int64_t oq_caught_up(oq_t *q, int64_t now_us);
// Bytes are waiting and none went out for more than limit_us: time to give up on this client.
bool oq_stuck(const oq_t *q, int64_t now_us, int64_t limit_us);
