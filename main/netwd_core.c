#include "netwd_core.h"

void nw_client(nw_t *s) {
    s->proved = true;
    s->fails = 0;
}

void nw_idle(nw_t *s) { s->fails = 0; }

nw_action_t nw_check(nw_t *s, bool answered, int warn_at, int limit) {
    if (answered) {
        bool warned = s->fails >= warn_at;
        s->proved = true;
        s->fails = 0;
        return warned ? NW_BACK : NW_NONE;
    }
    if (!s->proved) return NW_NONE;
    s->fails++;
    if (s->fails >= limit) return NW_RESTART;
    return s->fails == warn_at ? NW_WARN : NW_NONE;
}
