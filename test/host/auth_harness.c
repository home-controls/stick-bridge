// Checks the firmware's own auth_core.c: the Host names the dashboard answers to (DNS rebinding), the wrong-password
// brake, and when a remembered browser has to sign in again (test_auth.py builds it with ASan/UBSan).
//
//   auth_harness selftest

#include <stdio.h>
#include <string.h>

#include "auth_core.h"

static int fails, checks;
#define CHECK(c, ...)                \
    do {                             \
        checks++;                    \
        if (!(c)) {                  \
            fails++;                 \
            printf("FAIL %s: ", #c); \
            printf(__VA_ARGS__);     \
            printf("\n");            \
        }                            \
    } while (0)

// An IPv4 client as the server sees it (IPv4-mapped IPv6), 192.168.1.<n>, or 10.0.<n/256>.<n%256> for many.
static void v4(uint8_t ip[16], int a, int b, int c, int d) {
    memset(ip, 0, 16);
    ip[10] = ip[11] = 0xff;
    ip[12] = (uint8_t)a;
    ip[13] = (uint8_t)b;
    ip[14] = (uint8_t)c;
    ip[15] = (uint8_t)d;
}

static void hosts(void) {
    const char *name = "zigbee-eth-bridge";
    struct {
        const char *host;
        int strict, lan;
    } cases[] = {
        // the bridge's own names and addresses: both modes
        {"192.168.1.50", 1, 1},
        {"192.168.1.50:80", 1, 1},
        {"[fe80::1]", 1, 1},
        {"[fe80::1]:80", 1, 1},
        {"zigbee-eth-bridge", 1, 1},
        {"ZIGBEE-ETH-BRIDGE.local", 1, 1},
        {"zigbee-eth-bridge.local:80", 1, 1},
        {"zigbee-eth-bridge.local.", 1, 1},
        // LAN names from a router or a local resolver: not for setup, fine otherwise
        {"bridge", 0, 1},
        {"bridge:8080", 0, 1},
        {"other.local", 0, 1},
        {"bridge.lan", 0, 1},
        {"bridge.home", 0, 1},
        {"bridge.home.arpa", 0, 1},
        {"stick.bridge.internal", 0, 1},
        {"bridge.localdomain", 0, 1},
        {"BRIDGE.LAN.", 0, 1},
        // names a public site can own: never
        {"evil.example.com", 0, 0},
        {"zigbee-eth-bridge.example.com", 0, 0},
        {"zigbee-eth-bridge.local.example.com", 0, 0},
        {"192.168.1.50.nip.io", 0, 0},
        {"lan.example.com", 0, 0},
        {"examplelan", 0, 1},  // a single label (fine), not a ".lan" name
        {"evil.notlan", 0, 0},
        {"evil.xhome", 0, 0},
        {"home.arpa.example.com", 0, 0},
        // not names at all
        {"", 0, 0},
        {":80", 0, 0},
        {".", 0, 0},
        {"[fe80::1", 0, 0},
        // numbers that only look like an address are names (and public ones)
        {"192.168.1", 0, 0},  // three numbers: a dotted name, and not a private one
        {"0x7f.0.0.1", 0, 0},
        {"256.1.1.1", 0, 0},
        {"1.2.3.4.5", 0, 0},
        {"01234.1.1.1", 0, 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK(ac_host_ok(cases[i].host, name, AC_HOST_STRICT) == (bool)cases[i].strict, "strict '%s'", cases[i].host);
        CHECK(ac_host_ok(cases[i].host, name, AC_HOST_LAN) == (bool)cases[i].lan, "lan '%s'", cases[i].host);
    }
    CHECK(!ac_host_ok(NULL, name, AC_HOST_LAN), "no Host header");
    CHECK(ac_host_ok("192.168.1.50", "", AC_HOST_STRICT), "no hostname set: addresses still work");
    CHECK(!ac_host_ok("", "", AC_HOST_STRICT), "no hostname set: an empty Host isn't it");
    CHECK(!ac_host_ok(".local", "", AC_HOST_STRICT), "no hostname set: '.local' isn't it");
    char longhost[400];
    memset(longhost, 'a', sizeof(longhost) - 1);
    longhost[sizeof(longhost) - 1] = 0;
    CHECK(!ac_host_ok(longhost, name, AC_HOST_LAN), "a 399-character Host");
}

static void brake(void) {
    static ac_login_t t;
    ac_login_init(&t);
    uint8_t admin[16], other[16];
    v4(admin, 192, 168, 1, 20);
    v4(other, 192, 168, 1, 99);
    uint32_t now = 1000, lock = 0;

    // 7 wrong passwords: not locked; the 8th locks that address for 5 minutes, not anyone else
    for (int i = 0; i < 7; i++) CHECK(ac_login_note(&t, other, false, now, &lock) == AC_NOTE_NONE, "wrong %d", i + 1);
    CHECK(!ac_login_locked(&t, other, now), "7 wrong: still allowed");
    CHECK(ac_login_note(&t, other, false, now, &lock) == AC_NOTE_HOST_LOCKED && lock == 300, "8th wrong locks 5 min (%u)", (unsigned)lock);
    CHECK(ac_login_locked(&t, other, now + 299), "locked for 5 minutes");
    CHECK(!ac_login_locked(&t, other, now + 300), "and then not");
    CHECK(!ac_login_locked(&t, admin, now), "another address isn't locked");

    // again: 10 minutes, then 20, ... up to 2 h
    uint32_t expect[] = {600, 1200, 2400, 4800, 7200, 7200};
    for (size_t k = 0; k < sizeof(expect) / sizeof(expect[0]); k++) {
        now += 8000;
        ac_note_t n = AC_NOTE_NONE;
        for (int i = 0; i < 8; i++) n = ac_login_note(&t, other, false, now, &lock);
        CHECK(n == AC_NOTE_HOST_LOCKED && lock == expect[k], "lockout %zu: %u s, want %u", k + 2, (unsigned)lock, (unsigned)expect[k]);
    }
    // a right password clears the count and the doubling
    now += 8000;
    ac_login_note(&t, other, true, now, NULL);
    for (int i = 0; i < 8; i++) ac_login_note(&t, other, false, now, &lock);
    CHECK(lock == 300, "after a good login the lockout starts at 5 minutes again (%u)", (unsigned)lock);

    // wrong passwords spread over more than 5 minutes don't add up
    ac_login_init(&t);
    now = 1000;
    bool locked = false;
    for (int i = 0; i < 40; i++)
        if (ac_login_note(&t, admin, false, now + (uint32_t)i * 60, &lock) != AC_NOTE_NONE) locked = true;
    CHECK(!locked, "one wrong password a minute never locks (6 at most fall in one 5-minute window; 8 are needed)");
}

// Until 2.3.1 a new address took the slot of the one heard from longest ago, locked or not: a host with 17 addresses
// could guess 7 passwords on each, forever. A locked address keeps its slot.
static void rotation(void) {
    static ac_login_t t;
    ac_login_init(&t);
    uint8_t ip[16];
    uint32_t now = 5000, lock = 0;
    v4(ip, 10, 0, 0, 1);
    for (int i = 0; i < 8; i++) ac_login_note(&t, ip, false, now, &lock);
    CHECK(ac_login_locked(&t, ip, now + 1), "the first address is locked");
    // 40 other addresses, one wrong password each, all later than the locked one's
    for (int k = 2; k < 42; k++) {
        uint8_t o[16];
        v4(o, 10, 0, 0, k);
        ac_login_note(&t, o, false, now + (uint32_t)k, &lock);
    }
    CHECK(ac_login_locked(&t, ip, now + 100), "still locked after 40 other addresses came and went");

    // every slot locked: the one whose lock ends first makes room, not the newest lock
    ac_login_init(&t);
    for (int k = 0; k < AC_HOSTS; k++) {
        v4(ip, 10, 1, 0, k);
        for (int i = 0; i < 8; i++) ac_login_note(&t, ip, false, now + (uint32_t)k, &lock);
    }
    // those 128 wrong passwords also tripped the global cap (global_cap() checks it); this part is about the slots
    t.glob_locked_until_s = 0;
    uint8_t late[16];
    v4(late, 10, 1, 1, 1);
    ac_login_note(&t, late, false, now + 20, &lock);
    v4(ip, 10, 1, 0, 0);
    CHECK(!ac_login_locked(&t, ip, now + 21), "the earliest lock made room");
    for (int k = 1; k < AC_HOSTS; k++) {
        v4(ip, 10, 1, 0, k);
        CHECK(ac_login_locked(&t, ip, now + 21), "slot %d kept its lock", k);
    }
}

static void global_cap(void) {
    static ac_login_t t;
    ac_login_init(&t);
    uint32_t now = 100000, lock = 0;
    uint8_t ip[16], admin[16];
    v4(admin, 192, 168, 1, 20);
    int fired = -1;
    // 101 wrong passwords from 101 addresses within the hour: every login waits 15 minutes
    for (int k = 0; k < 101; k++) {
        v4(ip, 10, 2, k / 256, k % 256);
        if (ac_login_note(&t, ip, false, now + (uint32_t)k, &lock) == AC_NOTE_ALL_LOCKED && fired < 0) fired = k;
    }
    CHECK(fired == 100 && lock == 900, "the 101st wrong password locks everyone (at %d, %u s)", fired, (unsigned)lock);
    CHECK(ac_login_locked(&t, admin, now + 101), "the admin waits too");
    CHECK(!ac_login_locked(&t, admin, now + 100 + 900), "for 15 minutes");
    // over two hours, 100 an hour never trips it
    ac_login_init(&t);
    bool tripped = false;
    for (int k = 0; k < 200; k++) {
        v4(ip, 10, 3, k / 256, k % 256);
        if (ac_login_note(&t, ip, false, now + (uint32_t)k * 37, &lock) == AC_NOTE_ALL_LOCKED) tripped = true;
    }
    CHECK(!tripped, "about 100 an hour (one every 37 s) never locks everyone");
}

static void sessions(void) {
    const int64_t day = 24 * 3600, year = 365 * day, t0 = 1800000000;
    CHECK(ac_session_check(t0, 0) == AC_SESSION_OK, "no clock: keep it");
    CHECK(ac_session_check(0, 0) == AC_SESSION_OK, "no clock, never stamped: keep it");
    CHECK(ac_session_check(0, t0) == AC_SESSION_OK_SAVE, "stamped once the clock is set");
    CHECK(ac_session_check(t0, t0 + 60) == AC_SESSION_OK, "a visit a minute later: nothing to save");
    CHECK(ac_session_check(t0, t0 + day - 1) == AC_SESSION_OK, "under a day: nothing to save");
    CHECK(ac_session_check(t0, t0 + day) == AC_SESSION_OK_SAVE, "a day later: save the new time");
    CHECK(ac_session_check(t0, t0 + year) == AC_SESSION_OK_SAVE, "a year to the second: still good");
    CHECK(ac_session_check(t0, t0 + year + 1) == AC_SESSION_EXPIRED, "a year and a second without a visit: gone");
    // Until 2.3.1 a browser was signed out a year after it logged in, however often it came back. Now one that visits
    // daily for three years stays in, saving at most once a day.
    int64_t seen = t0;
    int saves = 0;
    bool ok = true;
    for (int64_t t = t0; t < t0 + 3 * year; t += 6 * 3600) {
        ac_session_t s = ac_session_check(seen, t);
        if (s == AC_SESSION_EXPIRED) ok = false;
        if (s == AC_SESSION_OK_SAVE) {
            seen = t;
            saves++;
        }
    }
    CHECK(ok, "a daily visitor stays signed in for three years");
    CHECK(saves >= 3 * 365 - 2 && saves <= 3 * 365 + 2, "about one save a day (%d in 3 years)", saves);
    CHECK(ac_session_check(t0 - year, t0) == AC_SESSION_OK_SAVE, "a session restored with an old stamp but within the year is kept");
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "selftest") != 0) {
        fprintf(stderr, "usage: auth_harness selftest\n");
        return 2;
    }
    hosts();
    brake();
    rotation();
    global_cap();
    sessions();
    printf("auth: %d of %d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
