#include "auth_core.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>

// ---------------------------------------------------------------- Host names

// Four decimal numbers 0-255 separated by dots, nothing else (no octal, hex or short forms: a name that only looks
// like an address is still a name).
static bool is_ipv4(const char *s) {
    int parts = 0;
    while (*s) {
        int v = 0, digits = 0;
        while (isdigit((unsigned char)*s)) {
            v = v * 10 + (*s++ - '0');
            if (++digits > 3) return false;
        }
        if (digits == 0 || v > 255) return false;
        parts++;
        if (*s == '.') {
            s++;
            if (!*s) return false;
        } else if (*s) {
            return false;
        }
    }
    return parts == 4;
}

static bool ends_with(const char *s, size_t n, const char *suffix) {
    size_t m = strlen(suffix);
    return n > m && s[n - m - 1] == '.' && strncasecmp(s + n - m, suffix, m) == 0;
}

bool ac_host_ok(const char *host_hdr, const char *hostname, ac_host_mode_t mode) {
    if (!host_hdr || !host_hdr[0]) return false;
    if (host_hdr[0] == '[') return strchr(host_hdr, ']') != NULL;  // an IPv6 literal, [addr] or [addr]:port
    char host[256];
    size_t n = strcspn(host_hdr, ":");  // the name, without a port
    if (n == 0 || n >= sizeof(host)) return false;
    memcpy(host, host_hdr, n);
    host[n] = 0;
    if (host[n - 1] == '.') host[--n] = 0;  // "bridge.local." is "bridge.local"
    if (n == 0) return false;
    if (is_ipv4(host)) return true;
    size_t hl = hostname ? strlen(hostname) : 0;
    if (hl && strcasecmp(host, hostname) == 0) return true;
    if (hl && n == hl + 6 && strncasecmp(host, hostname, hl) == 0 && strcasecmp(host + hl, ".local") == 0) return true;
    if (mode == AC_HOST_STRICT) return false;
    if (!strchr(host, '.')) return true;  // a single label: only a local resolver gives one out
    static const char *const PRIVATE[] = {"local", "lan", "home", "home.arpa", "internal", "localdomain"};
    for (size_t i = 0; i < sizeof(PRIVATE) / sizeof(PRIVATE[0]); i++)
        if (ends_with(host, n, PRIVATE[i])) return true;
    return false;
}

// ---------------------------------------------------------------- the wrong-password brake

void ac_login_init(ac_login_t *t) { memset(t, 0, sizeof(*t)); }

static ac_host_t *find(ac_login_t *t, const uint8_t ip[16]) {
    for (int i = 0; i < AC_HOSTS; i++)
        if (t->host[i].used && memcmp(t->host[i].ip, ip, 16) == 0) return &t->host[i];
    return NULL;
}

// A slot for a new address: a free one, else the one heard from longest ago that isn't locked out, else (every slot
// locked) the one whose lock ends first. Giving up a locked address would let a host with 17 addresses start over.
static ac_host_t *make_room(ac_login_t *t, uint32_t now_s) {
    ac_host_t *idle = NULL, *soonest = NULL;
    for (int i = 0; i < AC_HOSTS; i++) {
        ac_host_t *h = &t->host[i];
        if (!h->used) return h;
        if (now_s >= h->locked_until_s) {
            if (!idle || h->last_s < idle->last_s) idle = h;
        } else if (!soonest || h->locked_until_s < soonest->locked_until_s) {
            soonest = h;
        }
    }
    return idle ? idle : soonest;
}

bool ac_login_locked(const ac_login_t *t, const uint8_t ip[16], uint32_t now_s) {
    if (now_s < t->glob_locked_until_s) return true;
    for (int i = 0; i < AC_HOSTS; i++) {
        const ac_host_t *h = &t->host[i];
        if (h->used && memcmp(h->ip, ip, 16) == 0) return now_s < h->locked_until_s;
    }
    return false;
}

ac_note_t ac_login_note(ac_login_t *t, const uint8_t ip[16], bool ok, uint32_t now_s, uint32_t *lock_s) {
    ac_host_t *h = find(t, ip);
    if (ok) {
        if (h) {
            h->last_s = now_s;
            h->fails = 0;
            h->lockouts = 0;
        }
        return AC_NOTE_NONE;
    }
    if (!h) {
        h = make_room(t, now_s);
        memset(h, 0, sizeof(*h));
        memcpy(h->ip, ip, 16);
        h->used = true;
        h->window_s = now_s;
    }
    h->last_s = now_s;
    ac_note_t note = AC_NOTE_NONE;
    if (now_s - t->glob_window_s > AC_GLOBAL_WINDOW_S) {
        t->glob_window_s = now_s;
        t->glob_fails = 0;
    }
    if (++t->glob_fails > AC_GLOBAL_FAILS && now_s >= t->glob_locked_until_s) {
        t->glob_locked_until_s = now_s + AC_GLOBAL_LOCK_S;
        t->glob_fails = 0;
        note = AC_NOTE_ALL_LOCKED;
        if (lock_s) *lock_s = AC_GLOBAL_LOCK_S;
    }
    if (now_s - h->window_s > AC_HOST_WINDOW_S) {
        h->window_s = now_s;
        h->fails = 0;
    }
    if (++h->fails >= AC_HOST_FAILS) {
        uint32_t s = (uint32_t)AC_HOST_LOCK_S << (h->lockouts < 5 ? h->lockouts : 5);
        if (s > AC_HOST_LOCK_MAX_S) s = AC_HOST_LOCK_MAX_S;
        h->locked_until_s = now_s + s;
        h->fails = 0;
        if (h->lockouts < 255) h->lockouts++;
        if (note == AC_NOTE_NONE) {
            note = AC_NOTE_HOST_LOCKED;
            if (lock_s) *lock_s = s;
        }
    }
    return note;
}

// ---------------------------------------------------------------- remembered browsers

ac_session_t ac_session_check(int64_t last_seen_s, int64_t epoch_s) {
    if (!epoch_s) return AC_SESSION_OK;                       // no clock yet: can't tell, keep it
    if (!last_seen_s) return AC_SESSION_OK_SAVE;              // signed in before the clock was set: start counting now
    if (epoch_s - last_seen_s > AC_SESSION_IDLE_MAX_S) return AC_SESSION_EXPIRED;
    if (epoch_s - last_seen_s >= AC_SESSION_REFRESH_S) return AC_SESSION_OK_SAVE;
    return AC_SESSION_OK;
}
