#include "http_cutoff.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

static const char *TAG = "http_cutoff";

// Runs in the esp_timer task. shutdown() hands lwIP's task a message and waits for it: brief. The socket is still
// open here: http_cutoff_unwatch() waits for done before its caller may close it.
static void cut(void *arg) {
    http_cutoff_t *co = arg;
    __atomic_store_n(&co->fired, true, __ATOMIC_RELEASE);
    shutdown(co->fd, SHUT_RDWR);
    __atomic_store_n(&co->done, true, __ATOMIC_RELEASE);
}

void http_cutoff_start(http_cutoff_t *co, int64_t in_us) {
    if (!co) return;
    memset(co, 0, sizeof(*co));
    co->fd = -1;
    co->deadline_us = esp_timer_get_time() + (in_us > 0 ? in_us : 0);
}

void http_cutoff_watch(http_cutoff_t *co, esp_http_client_handle_t c) {
    if (!co) return;
    http_cutoff_unwatch(co);
    int64_t left = co->deadline_us - esp_timer_get_time();
    co->fd = esp_http_client_get_socket(c);
    if (co->fd < 0 || left <= 0) return;  // nothing to cut, or late already (http_cutoff_late() says so)
    __atomic_store_n(&co->done, false, __ATOMIC_RELEASE);
    const esp_timer_create_args_t args = {.callback = cut, .arg = co, .name = "http_cutoff"};
    if (esp_timer_create(&args, &co->timer) != ESP_OK) {
        co->timer = NULL;
        ESP_LOGW(TAG, "no timer: the deadline is only checked between reads");
    } else if (esp_timer_start_once(co->timer, (uint64_t)left) != ESP_OK) {
        esp_timer_delete(co->timer);
        co->timer = NULL;
    }
}

void http_cutoff_unwatch(http_cutoff_t *co) {
    if (!co) return;
    if (co->timer) {
        // Not running any more: it fired, or its callback is being dispatched right now. Either way the callback
        // ends with done set, and the socket mustn't be closed (nor co dropped) before that.
        if (esp_timer_stop(co->timer) != ESP_OK)
            while (!__atomic_load_n(&co->done, __ATOMIC_ACQUIRE)) vTaskDelay(1);
        esp_timer_delete(co->timer);
        co->timer = NULL;
    }
    co->fd = -1;
}

bool http_cutoff_late(const http_cutoff_t *co) {
    return co && (__atomic_load_n(&co->fired, __ATOMIC_ACQUIRE) || esp_timer_get_time() >= co->deadline_us);
}
