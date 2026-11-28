#include "outq_core.h"

#include <string.h>

void oq_init(oq_t *q, uint8_t *mem, size_t cap, int64_t now_us) {
    memset(q, 0, sizeof(*q));
    q->buf = mem;
    q->cap = mem ? cap : 0;
    q->last_progress_us = now_us;
}

void oq_reset(oq_t *q, int64_t now_us) {
    q->head = q->len = 0;
    q->stall_since_us = 0;
    q->last_progress_us = now_us;
}

bool oq_push(oq_t *q, const uint8_t *b, size_t n) {
    if (n == 0) return true;
    if (!q->buf || n > q->cap - q->len) return false;
    size_t tail = (q->head + q->len) % q->cap;
    size_t first = q->cap - tail < n ? q->cap - tail : n;
    memcpy(q->buf + tail, b, first);
    memcpy(q->buf, b + first, n - first);
    q->len += n;
    if (q->len > q->peak) q->peak = q->len;
    return true;
}

size_t oq_peek(const oq_t *q, const uint8_t **p) {
    if (q->len == 0) {
        *p = NULL;
        return 0;
    }
    *p = q->buf + q->head;
    size_t run = q->cap - q->head;
    return run < q->len ? run : q->len;
}

void oq_consume(oq_t *q, size_t n, int64_t now_us) {
    if (n > q->len) n = q->len;
    if (n == 0) return;
    q->head = (q->head + n) % q->cap;
    q->len -= n;
    if (q->len == 0) q->head = 0;
    q->last_progress_us = now_us;
}

void oq_blocked(oq_t *q, int64_t now_us) {
    if (q->len && q->stall_since_us == 0) q->stall_since_us = now_us;
}

int64_t oq_caught_up(oq_t *q, int64_t now_us) {
    if (q->len || q->stall_since_us == 0) return 0;
    int64_t d = now_us - q->stall_since_us;
    q->stall_since_us = 0;
    return d > 0 ? d : 1;
}

bool oq_stuck(const oq_t *q, int64_t now_us, int64_t limit_us) {
    return q->len > 0 && now_us - q->last_progress_us > limit_us;
}
