#pragma once
// The dashboard's sign-in rules (no ESP-IDF here, so test/host/test_auth.py checks them): which Host names the bridge
// answers to, the wrong-password brake, and when a remembered browser has to sign in again. web.c applies them.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- Host names
//
// A web page elsewhere can make a browser on the LAN talk to the bridge under the page's own name (DNS rebinding):
// the browser then treats the bridge as that page's own site and lets its scripts read the answers. The defence is to
// answer only to names a public site can't own:
//   AC_HOST_STRICT: an IP literal, the bridge's hostname or <hostname>.local (first-boot setup);
//   AC_HOST_LAN: also any single-label name and the names reserved for private networks (.local, .lan, .home,
//                .home.arpa, .internal, .localdomain), so a name from the router or Pi-hole keeps working.
// The Host header may carry a port and a trailing dot; case doesn't matter.
typedef enum { AC_HOST_STRICT, AC_HOST_LAN } ac_host_mode_t;
bool ac_host_ok(const char *host_hdr, const char *hostname, ac_host_mode_t mode);

// ---- The wrong-password brake
//
// Per client address: 8 wrong passwords in 5 minutes lock that address out for 5 minutes, doubling each time it happens
// again (up to 2 h), so another host on the LAN can't lock the admin out. Sixteen addresses are tracked; a locked one
// is only given up for a new address when every slot is locked (then the one whose lock ends first). Over 100 wrong
// passwords in an hour from all addresses together (someone rotating addresses) lock every login for 15 minutes.
// Times are seconds of uptime. Addresses are 16 bytes (IPv4 as IPv4-mapped IPv6).
#define AC_HOSTS 16
#define AC_HOST_FAILS 8
#define AC_HOST_WINDOW_S 300
#define AC_HOST_LOCK_S 300
#define AC_HOST_LOCK_MAX_S 7200
#define AC_GLOBAL_FAILS 100
#define AC_GLOBAL_WINDOW_S 3600
#define AC_GLOBAL_LOCK_S 900

typedef struct {
    uint8_t ip[16];
    uint32_t window_s, last_s, locked_until_s;
    uint8_t fails, lockouts;
    bool used;
} ac_host_t;

typedef struct {
    ac_host_t host[AC_HOSTS];
    uint32_t glob_window_s, glob_fails, glob_locked_until_s;
} ac_login_t;

typedef enum {
    AC_NOTE_NONE = 0,
    AC_NOTE_HOST_LOCKED,  // this address just got locked out for *lock_s
    AC_NOTE_ALL_LOCKED,   // every login just got locked for *lock_s
} ac_note_t;

void ac_login_init(ac_login_t *t);
// Is a password from this address refused right now (without checking it)?
bool ac_login_locked(const ac_login_t *t, const uint8_t ip[16], uint32_t now_s);
// A password from this address was checked: right (ok) or wrong. Says when that locked something out, and for how long.
ac_note_t ac_login_note(ac_login_t *t, const uint8_t ip[16], bool ok, uint32_t now_s, uint32_t *lock_s);

// ---- Remembered browsers
//
// A browser stays signed in while it keeps coming back: its session ends after a year without a visit. The time of the
// last visit is kept in flash, but only rewritten when it is a day old, so a browser polling every 2 s doesn't wear
// the flash. epoch_s is 0 while the clock isn't set (nothing expires then).
#define AC_SESSION_IDLE_MAX_S (365 * 24 * 3600)
#define AC_SESSION_REFRESH_S (24 * 3600)
typedef enum {
    AC_SESSION_OK = 0,
    AC_SESSION_OK_SAVE,  // still good; set last_seen to epoch_s and save it
    AC_SESSION_EXPIRED,
} ac_session_t;
ac_session_t ac_session_check(int64_t last_seen_s, int64_t epoch_s);
