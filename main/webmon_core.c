#include "webmon_core.h"

#include <stddef.h>

static wm_slot_t *find(wm_slot_t *s, int n, int fd) {
    for (int i = 0; i < n; i++)
        if (s[i].fd == fd) return &s[i];
    return NULL;
}

void wm_init(wm_slot_t *s, int n) {
    for (int i = 0; i < n; i++) s[i] = (wm_slot_t){.fd = -1};
}

bool wm_open(wm_slot_t *s, int n, int fd, int64_t now) {
    if (fd < 0) return false;
    wm_slot_t *m = find(s, n, -1);
    if (!m) return false;
    *m = (wm_slot_t){.fd = fd, .last_us = now};  // a reused socket number starts afresh: no FIN, not shut
    return true;
}

void wm_close(wm_slot_t *s, int n, int fd) {
    if (fd < 0) return;
    wm_slot_t *m = find(s, n, fd);
    if (m) m->fd = -1;
}

bool wm_begin(wm_slot_t *s, int n, int fd, int64_t now) {
    wm_slot_t *m = fd >= 0 ? find(s, n, fd) : NULL;
    if (!m) return true;
    if (m->fin_us) return false;
    m->busy = true;
    m->long_ok = false;
    m->last_us = m->busy_us = now;
    return true;
}

void wm_end(wm_slot_t *s, int n, int fd, int64_t now, bool body_left) {
    wm_slot_t *m = fd >= 0 ? find(s, n, fd) : NULL;
    if (!m) return;
    m->busy = false;  // long_ok only counts while busy: the next request's wm_begin() clears it
    // A body still coming is read and dropped by the server after this: a real client's is already here and goes
    // at once; a dripped one gets WM_PURGE_US before the FIN.
    m->last_us = body_left ? now - WM_STALL_US + WM_PURGE_US : now;
}

void wm_allow_long(wm_slot_t *s, int n, int fd) {
    wm_slot_t *m = fd >= 0 ? find(s, n, fd) : NULL;
    if (m) m->long_ok = true;
}

wm_action_t wm_tick(wm_slot_t *m, int64_t now) {
    if (m->fd < 0 || m->shut) return WM_NONE;
    if (m->busy) {
        if (now - m->busy_us <= (m->long_ok ? WM_BUSY_CAP_LONG_US : WM_BUSY_CAP_US)) return WM_NONE;
    } else if (m->fin_us) {
        if (now - m->fin_us <= WM_FIN_GRACE_US) return WM_NONE;
    } else {
        if (now - m->last_us <= WM_STALL_US) return WM_NONE;
        m->fin_us = now ? now : 1;  // 0 means "no FIN yet"
        return WM_FIN;
    }
    m->shut = true;
    return WM_CUT;
}
