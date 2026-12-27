/* Pinscope Bridge: any device's serial port in the browser, on the local
 * network or from anywhere through Pinscope.
 *
 * Open source hardware and firmware: https://github.com/pinscope-dev/pinscope-bridge
 */
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bridge.h"
#include "pinscope.h"

static const char *TAG = "bridge";

/* The target in the dashboard's charts, every 30 s. */
static void metrics_task(void *arg)
{
    uint64_t last_rx = 0, last_lines = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        target_stats_t t;
        target_stats(&t);
        pinscope_metric("target_rx_bps", (double)(t.rx_bytes - last_rx) / 30.0);
        pinscope_metric("target_lines_per_min", (double)(t.lines - last_lines) * 2.0);
        pinscope_metric("target_power", t.power ? 1 : 0);
        pinscope_metric("target_silent_s",
                        t.last_rx_us ? (double)(esp_timer_get_time() - t.last_rx_us) / 1e6 : -1);
        last_rx = t.rx_bytes;
        last_lines = t.lines;
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "%s %s, firmware %s", BRIDGE_PRODUCT, BRIDGE_BOARD, esp_app_get_description()->version);
    settings_load();
    target_init(); /* first: the target's power comes up as set, its output is kept */
    net_init();
    web_start();
    led_init();
    xTaskCreate(metrics_task, "metrics", 3072, NULL, 2, NULL);
    web_event("bridge started", "");
}
