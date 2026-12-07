#include "stickwd_core.h"

#include <string.h>

// The steps a stick may get: all three once it has answered, only a reopen before that (see the header).
static uint8_t last_step(const sw_t *s) { return s->answered ? 3 : 1; }

void sw_init(sw_t *s) { memset(s, 0, sizeof(*s)); }

void sw_rx(sw_t *s) {
    // Bytes arriving prove the stick is being read. After an error on its notification endpoint (CDC sticks) the data
    // keeps coming, and that isn't worth a reset.
    s->answered = true;
    s->err_pending = false;
    s->waiting_since_us = 0;
    s->step = 0;
}

void sw_tx(sw_t *s, int64_t now_us) {
    if (s->waiting_since_us == 0) s->waiting_since_us = now_us;
}

void sw_usb_error(sw_t *s) { s->err_pending = true; }

sw_action_t sw_check(sw_t *s, int64_t now_us) {
    if (s->step >= last_step(s)) {  // did all it may: wait, then start over
        if (now_us - s->step_us < SW_RETRY_US) return SW_NONE;
        s->step = 0;
    }
    bool silent = s->answered && s->waiting_since_us && now_us - s->waiting_since_us >= SW_SILENT_US;
    bool err = s->err_pending && (s->step == 0 || now_us - s->step_us >= SW_ERR_GAP_US);
    if (!silent && !err) return SW_NONE;
    s->step++;
    s->step_us = now_us;
    s->err_pending = false;
    s->waiting_since_us = 0;
    return s->step == 1 ? SW_REOPEN : s->step == 2 ? SW_POWER_CYCLE : SW_REBOOT;
}

void sw_closed(sw_t *s) {
    s->err_pending = false;
    s->waiting_since_us = 0;
}

const char *sw_action_name(sw_action_t a) {
    switch (a) {
        case SW_REOPEN: return "reopen";
        case SW_POWER_CYCLE: return "USB power cycle";
        case SW_REBOOT: return "restart";
        default: return "";
    }
}
