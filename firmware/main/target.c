/* The target: its serial port, reset, boot and power lines.
 *
 * One task owns UART1. Whatever the target prints is kept in a history buffer
 * (with the time it arrived), sent to every open web page, mirrored on USB and
 * forwarded line by line to the Pinscope dashboard log. Reset, boot and power
 * run on a second task, so a web request never waits for a pulse.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "bridge.h"
#include "pinscope.h"

static const char *TAG = "target";

#define UART      UART_NUM_1
#define HIST_SIZE (24 * 1024)
#define REC_HDR   6
#define OUT_LINE_MAX  240
#define FWD_BYTES_PER_S 4096

/* ---------------- history ring ---------------- */

static uint8_t *hist;
static size_t h_head, h_used; /* head = oldest byte */
static SemaphoreHandle_t lock;

static void ring_put(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        hist[(h_head + h_used + i) % HIST_SIZE] = p[i];
    }
    h_used += n;
}

static uint8_t ring_at(size_t i)
{
    return hist[(h_head + i) % HIST_SIZE];
}

/* Appends one record, dropping the oldest ones to make room. */
static void history_add(uint32_t ms, const uint8_t *data, size_t len, bool sent)
{
    if (len > 2048) {
        data += len - 2048;
        len = 2048;
    }
    size_t need = REC_HDR + len;
    xSemaphoreTake(lock, portMAX_DELAY);
    while (h_used + need > HIST_SIZE && h_used >= REC_HDR) {
        size_t old = (ring_at(4) | (ring_at(5) << 8)) & 0x7fff;
        size_t drop = REC_HDR + old;
        h_head = (h_head + drop) % HIST_SIZE;
        h_used -= drop;
    }
    uint16_t l = len | (sent ? 0x8000 : 0);
    uint8_t hdr[REC_HDR] = { ms, ms >> 8, ms >> 16, ms >> 24, l, l >> 8 };
    ring_put(hdr, REC_HDR);
    ring_put(data, len);
    xSemaphoreGive(lock);
}

uint8_t *history_copy(size_t *len)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    uint8_t *out = malloc(h_used ? h_used : 1);
    if (out) {
        for (size_t i = 0; i < h_used; i++) {
            out[i] = ring_at(i);
        }
        *len = h_used;
    }
    xSemaphoreGive(lock);
    return out;
}

/* ---------------- state ---------------- */

static target_stats_t st;
static uint32_t rate_acc;
static int64_t rate_t0;

void target_stats(target_stats_t *out)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = st;
    xSemaphoreGive(lock);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Sends records to the pages; one call per chunk read. */
static void publish(const uint8_t *data, size_t len, bool sent)
{
    uint32_t ms = now_ms();
    history_add(ms, data, len, sent);
    uint8_t *rec = malloc(REC_HDR + len);
    if (!rec) {
        return;
    }
    uint16_t l = len | (sent ? 0x8000 : 0);
    rec[0] = ms;
    rec[1] = ms >> 8;
    rec[2] = ms >> 16;
    rec[3] = ms >> 24;
    rec[4] = l;
    rec[5] = l >> 8;
    memcpy(rec + REC_HDR, data, len);
    web_push_serial(rec, REC_HDR + len);
    free(rec);
}

/* ---------------- lines to the Pinscope log ---------------- */

static char line[OUT_LINE_MAX + 2];
static size_t line_len;
static int esc; /* 0 none, 1 after ESC, 2 inside CSI */
static int64_t line_t, fwd_window_t;
static uint32_t fwd_window_bytes;

static void line_flush(void)
{
    if (line_len == 0) {
        return;
    }
    int64_t t = esp_timer_get_time();
    if (t - fwd_window_t > 1000000) {
        fwd_window_t = t;
        fwd_window_bytes = 0;
    }
    if (fwd_window_bytes + line_len + 1 > FWD_BYTES_PER_S) {
        st.forwarded_drop += line_len + 1;
    } else {
        fwd_window_bytes += line_len + 1;
        line[line_len++] = '\n';
        pinscope_log(line, line_len);
    }
    line_len = 0;
}

static void forward(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (esc == 1) {
            esc = c == '[' ? 2 : 0;
            continue;
        }
        if (esc == 2) {
            if (c >= 0x40 && c <= 0x7e) {
                esc = 0;
            }
            continue;
        }
        if (c == 0x1b) {
            esc = 1;
        } else if (c == '\n') {
            st.lines++;
            line_flush();
        } else if (c == '\r' || c == 0) {
            /* dropped */
        } else {
            if (line_len == 0) {
                line_t = esp_timer_get_time();
            }
            line[line_len++] = (c >= 0x20 && c < 0x7f) || c >= 0x80 || c == '\t' ? (char)c : '.';
            if (line_len >= OUT_LINE_MAX) {
                line_flush();
            }
        }
    }
}

/* ---------------- UART ---------------- */

static volatile bool uart_reconfig, detect_req, detect_reset;
static char detect_who[48];

static void uart_configure(uint32_t baud)
{
    uart_config_t c = {
        .baud_rate = (int)baud,
        .data_bits = UART_DATA_5_BITS + (S.data_bits - 5),
        .parity = S.parity == 1 ? UART_PARITY_EVEN : S.parity == 2 ? UART_PARITY_ODD : UART_PARITY_DISABLE,
        .stop_bits = S.stop_bits == 2 ? UART_STOP_BITS_2 : UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_param_config(UART, &c);
}

void target_apply_uart(void)
{
    uart_reconfig = true;
}

size_t target_send(const uint8_t *data, size_t len, const char *who)
{
    if (len == 0) {
        return 0;
    }
    int n = uart_write_bytes(UART, data, len);
    if (n > 0) {
        xSemaphoreTake(lock, portMAX_DELAY);
        st.tx_bytes += n;
        xSemaphoreGive(lock);
        publish(data, n, true);
    }
    return n > 0 ? n : 0;
}

/* How much a chunk looks like text: printable ASCII, CR, LF, TAB, ESC. */
static int text_score(const uint8_t *p, int n, int *good)
{
    int g = 0;
    for (int i = 0; i < n; i++) {
        uint8_t c = p[i];
        if ((c >= 0x20 && c < 0x7f) || c == '\r' || c == '\n' || c == '\t' || c == 0x1b) {
            g++;
        }
    }
    *good = g;
    return n ? g * 100 / n : 0;
}

static void run_detect(void)
{
    static const uint32_t rates[] = { 115200, 9600, 74880, 57600, 230400, 460800, 921600,
                                      38400, 19200, 1000000, 1500000, 2000000, 250000, 4800 };
    const int count = sizeof(rates) / sizeof(rates[0]);
    uint8_t *buf = malloc(1024);
    if (!buf) {
        return;
    }
    uint32_t best = 0;
    int best_score = 0, best_bytes = 0;
    char msg[200];
    /* How often does it write? A device that logs a line a second is silent in most short
     * windows: then each rate waits for the next line. One that writes nothing at all goes
     * straight to the pass that restarts it. */
    int64_t t0 = esp_timer_get_time();
    uart_configure(rates[0]);
    uart_flush_input(UART);
    bool heard = uart_read_bytes(UART, buf, 1, pdMS_TO_TICKS(2500)) > 0;
    bool sparse = heard && esp_timer_get_time() - t0 > 250000;
    for (int64_t last = esp_timer_get_time(), from = last; heard && !sparse && last - from < 800000;) {
        /* The first byte may have come early by chance: look for a pause after it too. */
        sparse = uart_read_bytes(UART, buf, 64, pdMS_TO_TICKS(250)) <= 0;
        last = esp_timer_get_time();
    }
    for (int pass = heard || !detect_reset ? 0 : 1; pass < (detect_reset ? 2 : 1) && best == 0; pass++) {
        for (int i = 0; i < count; i++) {
            snprintf(msg, sizeof(msg), "{\"ev\":\"detect\",\"state\":\"try\",\"baud\":%lu,\"step\":%d,\"of\":%d,\"pass\":%d}",
                     (unsigned long)rates[i], i + 1, count, pass + 1);
            web_push_json(msg);
            uart_configure(rates[i]);
            uart_flush_input(UART);
            if (pass == 1) {
                /* Second pass: restart the target so it prints its boot text again. */
                LINE_SET(PIN_RST, 1);
                vTaskDelay(pdMS_TO_TICKS(S.rst_ms ? S.rst_ms : 100));
                LINE_SET(PIN_RST, 0);
            }
            int total = 0, good = 0;
            int64_t end = esp_timer_get_time() + (pass == 1 ? 700000 : sparse ? 2500000 : 350000);
            while (esp_timer_get_time() < end && total < 1024) {
                int n = uart_read_bytes(UART, buf + total, 1024 - total, pdMS_TO_TICKS(20));
                if (n > 0) {
                    total += n;
                    if (sparse && pass == 0) {
                        end = esp_timer_get_time() + 60000; /* the line, until it pauses */
                    }
                }
            }
            int score = text_score(buf, total, &good);
            ESP_LOGI(TAG, "detect %lu: %d bytes, %d%% text", (unsigned long)rates[i], total, score);
            if (total >= 8 && score >= 90 && (score > best_score || (score == best_score && good > best_bytes))) {
                best = rates[i];
                best_score = score;
                best_bytes = good;
                if (score == 100 && good >= (sparse ? 20 : 32)) {
                    break;
                }
            }
        }
    }
    free(buf);
    if (best) {
        S.baud = best;
        settings_save();
        snprintf(msg, sizeof(msg), "baud detected: %lu (%d%% text)", (unsigned long)best, best_score);
        web_event(msg, detect_who);
    } else {
        web_event("baud not detected: no readable output", detect_who);
    }
    uart_configure(S.baud);
    uart_flush_input(UART);
    snprintf(msg, sizeof(msg), "{\"ev\":\"detect\",\"state\":\"done\",\"baud\":%lu,\"found\":%s}",
             (unsigned long)(best ? best : S.baud), best ? "true" : "false");
    web_push_json(msg);
    web_push_json("{\"ev\":\"settings\"}");
}

bool target_detect_baud(bool with_reset, const char *who)
{
    if (st.detecting) {
        return false;
    }
    detect_reset = with_reset;
    strlcpy(detect_who, who ? who : "", sizeof(detect_who));
    st.detecting = true;
    detect_req = true;
    return true;
}

static QueueHandle_t uart_ev;

/* RX with nothing on it picks up the mains: about 50 long lows a second, each read as a break
 * with a few junk bytes. A device idles high and does not do that. While breaks keep coming
 * with hardly any data between them the wire is loose, until a second passes without one or
 * real data arrives. */
#define BRK_WINDOW 200000
static bool loose_wire(int n, int64_t t, bool *near_break)
{
    static bool loose;
    static int64_t last_brk = -1000000, win_t;
    static int brks, bytes;
    uart_event_t e;
    int b = 0;
    while (xQueueReceive(uart_ev, &e, 0) == pdTRUE) {
        b += e.type == UART_BREAK;
    }
    if (t - win_t > BRK_WINDOW) {
        win_t = t;
        brks = bytes = 0;
    }
    brks += b;
    bytes += n;
    if (b) {
        last_brk = t;
    }
    if (brks >= 3 && bytes < 12 * brks) {
        loose = true;
    } else if (t - last_brk > 1000000 || bytes > 24 * (brks + 1)) {
        loose = false;
    }
    *near_break = t - last_brk < 40000;
    return loose;
}

static void deliver(const uint8_t *buf, int n, int64_t t)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    st.rx_bytes += n;
    st.last_rx_us = t;
    rate_acc += n;
    xSemaphoreGive(lock);
    publish(buf, n, false);
    if (BRIDGE_USB_SERIAL && S.usb_mirror && usb_serial_jtag_is_connected()) {
        usb_write(buf, n, false);
    }
    if (S.forward) {
        forward(buf, n);
    }
}

static void uart_task(void *arg)
{
    static uint8_t buf[512], held[256]; /* held: next to a break, waits 100 ms for the verdict */
    int held_n = 0;
    int64_t held_t = 0;
    for (;;) {
        if (uart_reconfig) {
            uart_reconfig = false;
            uart_configure(S.baud);
        }
        if (detect_req) {
            detect_req = false;
            line_flush();
            run_detect();
            st.detecting = false;
        }
        int n = uart_read_bytes(UART, buf, sizeof(buf), pdMS_TO_TICKS(15));
        int64_t t = esp_timer_get_time();
        n = n < 0 ? 0 : n;
        bool near_break;
        st.loose = loose_wire(n, t, &near_break);
        if (st.loose) {
            n = held_n = 0;
        } else if (n && (near_break || held_n) && held_n + n <= (int)sizeof(held)) {
            held_t = held_n ? held_t : t;
            memcpy(held + held_n, buf, n);
            held_n += n;
            n = 0;
        }
        if (held_n && (n || t - held_t > 100000)) {
            deliver(held, held_n, t);
            held_n = 0;
        }
        if (n > 0) {
            deliver(buf, n, t);
        } else if (line_len && t - line_t > 500000) {
            line_flush(); /* a prompt without a newline */
        }
        if (t - rate_t0 >= 1000000) {
            xSemaphoreTake(lock, portMAX_DELAY);
            st.rx_rate = rate_acc * 1000000LL / (t - rate_t0);
            rate_acc = 0;
            rate_t0 = t;
            xSemaphoreGive(lock);
        }
    }
}

/* One writer at a time on USB, so a setup reply is never cut by the target's output. */
static SemaphoreHandle_t usb_tx;

void usb_write(const void *data, size_t len, bool all)
{
    if (!usb_tx) {
        usb_tx = xSemaphoreCreateMutex();
    }
    if (xSemaphoreTake(usb_tx, all ? pdMS_TO_TICKS(500) : pdMS_TO_TICKS(5)) != pdTRUE) {
        return;
    }
    const uint8_t *p = data;
    while (len) {
        int n = usb_serial_jtag_write_bytes(p, len, all ? pdMS_TO_TICKS(300) : 0);
        if (n <= 0) {
            break;
        }
        p += n;
        len -= n;
        if (!all) {
            break;
        }
    }
    xSemaphoreGive(usb_tx);
}

/* A computer on USB talks to the target as through any USB serial adapter. A line that
 * starts with ESC "PSB:" is a setup command for the bridge itself (pinscope.dev uses it
 * to set Wi-Fi and the project key) and does not reach the target. */
static void __attribute__((unused)) usb_task(void *arg)
{
    static const char prefix[] = USB_CMD_PREFIX;
    const int plen = sizeof(prefix) - 1;
    uint8_t buf[256], out[256 + sizeof(prefix)];
    static char cmd[768];
    int matched = 0, clen = -1; /* clen >= 0: inside a command line */
    bool line_start = true;
    for (;;) {
        int n = usb_serial_jtag_read_bytes(buf, sizeof(buf), pdMS_TO_TICKS(50));
        int o = 0;
        for (int i = 0; i < n; i++) {
            uint8_t c = buf[i];
            if (clen >= 0) {
                if (c == '\n' || c == '\r') {
                    cmd[clen] = 0;
                    if (clen) {
                        usb_command(cmd);
                    }
                    clen = -1;
                    line_start = true;
                } else if (clen < (int)sizeof(cmd) - 1) {
                    cmd[clen++] = c;
                }
                continue;
            }
            if ((line_start || matched) && c == (uint8_t)prefix[matched]) {
                if (++matched == plen) {
                    matched = 0;
                    clen = 0;
                }
                line_start = false;
                continue;
            }
            if (matched) { /* not a command after all: pass on what was held back */
                memcpy(out + o, prefix, matched);
                o += matched;
                matched = 0;
            }
            out[o++] = c;
            line_start = c == '\n' || c == '\r';
        }
        if (o > 0 && S.usb_mirror) {
            target_send(out, o, "usb");
        }
    }
}

/* ---------------- reset, boot, power ---------------- */

typedef enum { A_RESET, A_BOOT, A_CYCLE } action_t;
typedef struct {
    action_t a;
    char who[48];
} job_t;
static QueueHandle_t jobs;

static void set_power(bool on)
{
    gpio_set_level(PIN_PWR, on == S.pwr_active_high ? 1 : 0);
    st.power = on;
    if (S.pwr_boot == PWR_BOOT_LAST && S.pwr_last != on) {
        S.pwr_last = on;
        settings_save();
    }
}

void target_apply_power_level(void)
{
    gpio_set_level(PIN_PWR, st.power == S.pwr_active_high ? 1 : 0);
}

void target_power(bool on, const char *who)
{
    set_power(on);
    web_event(on ? "power on" : "power off", who);
}

static void queue_job(action_t a, const char *who)
{
    job_t j = { .a = a };
    strlcpy(j.who, who ? who : "", sizeof(j.who));
    xQueueSend(jobs, &j, 0);
}

void target_power_cycle(const char *who)
{
    queue_job(A_CYCLE, who);
}

void target_reset(const char *who)
{
    queue_job(A_RESET, who);
}

void target_bootloader(const char *who)
{
    queue_job(A_BOOT, who);
}

void target_hold_reset(bool hold, const char *who)
{
    LINE_SET(PIN_RST, hold);
    st.holding_reset = hold;
    web_event(hold ? "reset held" : "reset released", who);
}

static void action_task(void *arg)
{
    job_t j;
    for (;;) {
        if (xQueueReceive(jobs, &j, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (j.a) {
        case A_RESET:
            web_event("reset", j.who);
            LINE_SET(PIN_RST, 1);
            vTaskDelay(pdMS_TO_TICKS(S.rst_ms));
            LINE_SET(PIN_RST, st.holding_reset);
            break;
        case A_BOOT:
            /* BOOT low while reset is released: ESP32 (IO0/IO9) and others that
             * enter their ROM loader on a low boot pin. */
            web_event("reset into bootloader", j.who);
            LINE_SET(PIN_BOOT, 1);
            LINE_SET(PIN_RST, 1);
            vTaskDelay(pdMS_TO_TICKS(S.rst_ms));
            LINE_SET(PIN_RST, 0);
            st.holding_reset = false;
            vTaskDelay(pdMS_TO_TICKS(150));
            LINE_SET(PIN_BOOT, 0);
            break;
        case A_CYCLE:
            web_event("power cycle", j.who);
            set_power(false);
            vTaskDelay(pdMS_TO_TICKS(S.cycle_ms));
            set_power(true);
            break;
        }
        web_push_json("{\"ev\":\"tick\"}");
    }
}

/* ---------------- spare GPIO on J3 ---------------- */

void target_gpio_apply(void)
{
    const int pins[2] = { PIN_GPIO0, PIN_GPIO1 };
    for (int i = 0; i < 2; i++) {
        if (S.gpio_mode[i] == GPIO_MODE_OUT) {
            gpio_set_direction(pins[i], GPIO_MODE_INPUT_OUTPUT);
            gpio_set_level(pins[i], S.gpio_out[i]);
        } else {
            gpio_set_direction(pins[i], GPIO_MODE_INPUT);
            gpio_set_pull_mode(pins[i], GPIO_PULLUP_ONLY);
        }
    }
}

int target_gpio_level(int i)
{
    return gpio_get_level(i == 0 ? PIN_GPIO0 : PIN_GPIO1);
}

/* ---------------- start ---------------- */

void target_init(void)
{
    lock = xSemaphoreCreateMutex();
    hist = malloc(HIST_SIZE);
    jobs = xQueueCreate(8, sizeof(job_t));

    gpio_config_t lines = { .pin_bit_mask = (1ULL << PIN_RST) | (1ULL << PIN_BOOT), .mode = LINE_MODE };
    LINE_SET(PIN_RST, 0);
    LINE_SET(PIN_BOOT, 0);
    gpio_config(&lines);
    gpio_config_t out = { .pin_bit_mask = 1ULL << PIN_PWR, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&out);
    bool on = S.pwr_boot == PWR_BOOT_ON || (S.pwr_boot == PWR_BOOT_LAST && S.pwr_last);
    set_power(on);
    target_gpio_apply();

    /* 8 KB is 90 ms at 921600 baud: Wi-Fi can keep the CPU for longer than the 45 ms of 4 KB. */
    uart_driver_install(UART, 8192, 2048, 32, &uart_ev, 0);
    uart_configure(S.baud);
    uart_set_pin(UART, PIN_TX, PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    /* A disconnected RX floats through the translator; the pull-up helps only
     * behind it, so loose_wire() sorts out the mains hum an open pin picks up. */
    gpio_set_pull_mode(PIN_RX, GPIO_PULLUP_ONLY);

#if BRIDGE_USB_SERIAL
    usb_serial_jtag_driver_config_t usb = { .tx_buffer_size = 2048, .rx_buffer_size = 512 };
    if (usb_serial_jtag_driver_install(&usb) == ESP_OK) {
        usb_write(NULL, 0, false); /* creates the lock before two tasks race for it */
        xTaskCreate(usb_task, "usb", 6144, NULL, 5, NULL);
    }
#endif
    rate_t0 = esp_timer_get_time();
    xTaskCreate(uart_task, "uart", 4096, NULL, 7, NULL);
    xTaskCreate(action_task, "action", 3072, NULL, 6, NULL);
    ESP_LOGI(TAG, "UART1 %lu baud, power %s", (unsigned long)S.baud, on ? "on" : "off");
}
