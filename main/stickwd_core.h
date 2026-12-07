#pragma once
// When a radio's stick needs a reset, and which one (no ESP-IDF here, so test/host/test_stickwd.py checks it).
//
// Why it exists: one failed USB transfer (a glitch on the hub, say) makes the CDC driver stop reading that stick: its
// IN transfer isn't submitted again, so nothing the stick sends is read from then on, while writes still go through.
// Up to 2.3.1 the bridge only logged "USB error" and carried on: the TCP port kept taking connections, the stick
// looked present, no watchdog fired, and Zigbee2MQTT failed to start until someone rebooted the bridge.
//
// Two things start a recovery:
//   - a USB error: the driver said a transfer failed, so reading has stopped (sw_usb_error)
//   - silence: a stick that has answered before is being written to, and nothing came back for SW_SILENT_US. Every
//     protocol the bridge carries (ASH, ZNP, deCONZ, Spinel, Z-Wave) answers a host that talks to it, so this means
//     the link is stuck even if the driver said nothing.
//
// The steps get bigger each time the last one didn't help (the stick still errors or stays silent):
//   1. reopen the stick's port (the stick stays powered; only this radio's client is dropped)
//   2. power-cycle J3 (the hub and every stick behind it start over)
//   3. restart the bridge
// A stick that has never answered since it was plugged in only gets step 1: it may simply be set up wrongly (the
// wrong baud, a client for another protocol), and that's no reason to disturb the other radios. Anything the stick
// sends ends the episode. After the last step the radio waits SW_RETRY_US and starts over.

#include <stdbool.h>
#include <stdint.h>

#define SW_SILENT_US (30LL * 1000 * 1000)    // written to, nothing back for this long: stuck
#define SW_ERR_GAP_US (5LL * 1000 * 1000)    // a USB error within this long of a step waits (one burst, one step)
#define SW_RETRY_US (10LL * 60 * 1000 * 1000)  // after the last step, start over this long after it

typedef enum {
    SW_NONE = 0,
    SW_REOPEN,       // close the stick's port and open it again
    SW_POWER_CYCLE,  // power J3 off and on
    SW_REBOOT,       // restart the bridge
} sw_action_t;

typedef struct {
    bool answered;             // the stick sent something since it was plugged in (or its settings changed)
    bool err_pending;          // a USB transfer failed: the driver stopped reading this stick
    int64_t waiting_since_us;  // first write since the stick last sent anything (0 = nothing waiting for it)
    uint8_t step;              // steps taken in this episode (0 = healthy)
    int64_t step_us;           // when the last step was taken
} sw_t;

// A different stick, or its baud or firmware changed: nothing is known about it.
void sw_init(sw_t *s);
// The stick sent bytes: it works, and any episode is over.
void sw_rx(sw_t *s);
// Bytes went to the stick.
void sw_tx(sw_t *s, int64_t now_us);
// The USB driver reported a failed transfer.
void sw_usb_error(sw_t *s);
// What to do now. Anything but SW_NONE counts as taken: the caller does it, then calls sw_closed.
sw_action_t sw_check(sw_t *s, int64_t now_us);
// The stick's old port is closed: errors it reported and writes it never answered no longer count.
void sw_closed(sw_t *s);
// "reopen", "USB power cycle", "restart", "" for SW_NONE.
const char *sw_action_name(sw_action_t a);
