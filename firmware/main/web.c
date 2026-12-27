/* The web page and its API.
 *
 *   GET  /                 the page (gzipped, embedded)
 *   GET  /api/state        settings, status, recent events
 *   POST /api/settings     JSON with any of the settings fields
 *   POST /api/action       {"do": "reset" | "boot" | "power_on" | "power_off" | "power_cycle"
 *                                 | "hold" | "release" | "detect" | "restart" | "hotspot"}
 *   POST /api/send         raw bytes to the target
 *   GET  /api/scan         Wi-Fi networks nearby
 *   POST /api/wifi         {"ssid","pass","key","name"}: saved, then a restart
 *   GET/POST /api/macros   the shared macro buttons
 *   WS   /ws               binary: serial records out, bytes in; text: JSON events
 *
 * Through Pinscope the page is behind the owner's login or a share link. The
 * optional PIN guards control (sending, reset, power, settings) on top of that,
 * so a share link or the local network can watch without being able to act.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "bridge.h"
#include "pinscope.h"

static const char *TAG = "web";

extern const uint8_t page_start[] asm("_binary_index_html_gz_start");
extern const uint8_t page_end[] asm("_binary_index_html_gz_end");
extern const uint8_t sans400_start[] asm("_binary_plex_sans_400_woff2_start");
extern const uint8_t sans400_end[] asm("_binary_plex_sans_400_woff2_end");
extern const uint8_t sans600_start[] asm("_binary_plex_sans_600_woff2_start");
extern const uint8_t sans600_end[] asm("_binary_plex_sans_600_woff2_end");
extern const uint8_t mono400_start[] asm("_binary_plex_mono_400_woff2_start");
extern const uint8_t mono400_end[] asm("_binary_plex_mono_400_woff2_end");

static httpd_handle_t server;

/* ---------------- WebSocket clients ---------------- */

#define MAX_CLIENTS 8
typedef struct {
    int fd;
    bool authed;
} client_t;
static client_t clients[MAX_CLIENTS]; /* touched only on the server task */
static volatile int client_count;
static _Atomic size_t queued_bytes; /* written by several tasks */

/* Serial output waits here for the server task, which sends all there is in one frame. A
 * frame per chunk read from the UART would not keep up with a target that writes without a
 * pause at 460800 baud and more. */
#define SER_BUF (8 * 1024)
static uint8_t *ser[2]; /* one fills while the other is being sent */
static size_t ser_len;
static int ser_fill;
static bool ser_queued;
static int64_t ser_sent; /* when the last frame went out */
static esp_timer_handle_t ser_timer;
#define SER_PACE 30000 /* us between frames: a few large ones instead of many small */
static uint32_t ser_skipped; /* bytes the pages did not get: Wi-Fi was slower than the target */
static SemaphoreHandle_t ser_lock;

/* ---------------- events ---------------- */

#define MAX_EVENTS 24
typedef struct {
    uint32_t ms;
    char what[64];
    char who[40];
} event_t;
static event_t events[MAX_EVENTS];
static int ev_next, ev_count;
static SemaphoreHandle_t ev_lock;

/* ---------------- PIN ---------------- */

static int bad_pins;
static int64_t locked_until;

static bool pin_ok(const char *given)
{
    if (!S.pin[0]) {
        return true;
    }
    if (!given || esp_timer_get_time() < locked_until) {
        return false;
    }
    size_t a = strlen(S.pin), b = strlen(given);
    unsigned diff = a ^ b;
    for (size_t i = 0; i < a; i++) {
        diff |= (uint8_t)S.pin[i] ^ (uint8_t)(i < b ? given[i] : 0);
    }
    if (diff) {
        if (++bad_pins >= 5) {
            bad_pins = 0;
            locked_until = esp_timer_get_time() + 30000000LL;
        }
        return false;
    }
    bad_pins = 0;
    return true;
}

static bool req_authed(httpd_req_t *req)
{
    char pin[24] = "";
    httpd_req_get_hdr_value_str(req, "X-Bridge-Pin", pin, sizeof(pin));
    return pin_ok(pin);
}

/* Who did it: the address Pinscope forwards, or the socket's peer. */
static void req_who(httpd_req_t *req, char *out, size_t size)
{
    char xff[64];
    if (httpd_req_get_hdr_value_str(req, "X-Forwarded-For", xff, sizeof(xff)) == ESP_OK) {
        char *comma = strchr(xff, ',');
        if (comma) {
            *comma = 0;
        }
        snprintf(out, size, "%.24s via Pinscope", xff);
        return;
    }
    struct sockaddr_in6 a;
    socklen_t l = sizeof(a);
    int fd = httpd_req_to_sockfd(req);
    if (getpeername(fd, (struct sockaddr *)&a, &l) == 0) {
        char ip[48] = "";
        if (a.sin6_family == AF_INET) {
            inet_ntop(AF_INET, &((struct sockaddr_in *)&a)->sin_addr, ip, sizeof(ip));
        } else {
            inet_ntop(AF_INET6, &a.sin6_addr, ip, sizeof(ip));
            if (!strncmp(ip, "::FFFF:", 7) || !strncmp(ip, "::ffff:", 7)) {
                memmove(ip, ip + 7, strlen(ip + 7) + 1);
            }
        }
        snprintf(out, size, "%.40s", ip);
        if (!strcmp(ip, "127.0.0.1")) {
            snprintf(out, size, "via Pinscope");
        }
        return;
    }
    snprintf(out, size, "?");
}

static esp_err_t deny(httpd_req_t *req)
{
    httpd_resp_set_status(req, "403 Forbidden");
    httpd_resp_set_type(req, "application/json");
    bool locked = esp_timer_get_time() < locked_until;
    return httpd_resp_sendstr(req, locked ? "{\"error\":\"locked\"}" : "{\"error\":\"pin\"}");
}

static esp_err_t send_json(httpd_req_t *req, cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return r;
}

static char *read_body(httpd_req_t *req, size_t max)
{
    if (req->content_len > max) {
        return NULL;
    }
    char *b = malloc(req->content_len + 1);
    if (!b) {
        return NULL;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, b + got, req->content_len - got);
        if (n <= 0) {
            free(b);
            return NULL;
        }
        got += n;
    }
    b[got] = 0;
    return b;
}

/* ---------------- push to pages ---------------- */

typedef struct {
    httpd_ws_type_t type;
    int only_fd; /* -1 = everyone */
    size_t len;
    uint8_t data[];
} push_t;

/* Data on its way to the pages is held in memory until they confirm it. With several slow pages
 * that can take all of it, and Wi-Fi does not come back from running out. So below this much the
 * next frame waits for the earlier ones to get through. */
#define SEND_MIN_HEAP (60 * 1024)
static bool room_to_send(void)
{
    for (int i = 0; i < 30; i++) {
        if (esp_get_free_heap_size() > SEND_MIN_HEAP) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

/* To one page, or to all (only_fd = -1). On the server task. */
static void send_frame(httpd_ws_type_t type, uint8_t *data, size_t len, int only_fd)
{
    httpd_ws_frame_t f = { .type = type, .payload = data, .len = len, .final = true };
    for (int i = 0; i < MAX_CLIENTS; i++) {
        int fd = clients[i].fd;
        if (fd <= 0 || (only_fd >= 0 && fd != only_fd)) {
            continue;
        }
        if (httpd_ws_get_fd_info(server, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            clients[i].fd = 0;
            client_count--;
            continue;
        }
        if (!room_to_send()) {
            ser_skipped += type == HTTPD_WS_TYPE_BINARY ? len : 0;
            continue; /* this page misses a frame; the network stays up */
        }
        httpd_ws_send_frame_async(server, fd, &f);
    }
}

static void push_work(void *arg)
{
    push_t *p = arg;
    send_frame(p->type, p->data, p->len, p->only_fd);
    queued_bytes -= p->len;
    free(p);
}

static void push(httpd_ws_type_t type, const void *data, size_t len, int only_fd)
{
    if (!server || (client_count <= 0 && only_fd < 0)) {
        return;
    }
    if (queued_bytes + len > 48 * 1024) {
        return; /* a slow page; it catches up from the next chunk */
    }
    push_t *p = malloc(sizeof(push_t) + len);
    if (!p) {
        return;
    }
    p->type = type;
    p->only_fd = only_fd;
    p->len = len;
    memcpy(p->data, data, len);
    queued_bytes += len;
    if (httpd_queue_work(server, push_work, p) != ESP_OK) {
        queued_bytes -= len;
        free(p);
    }
}

static void serial_work(void *arg)
{
    xSemaphoreTake(ser_lock, portMAX_DELAY);
    ser_sent = esp_timer_get_time();
    uint8_t *data = ser[ser_fill];
    size_t len = ser_len;
    ser_fill ^= 1;
    ser_len = 0;
    ser_queued = false;
    xSemaphoreGive(ser_lock);
    if (len) {
        send_frame(HTTPD_WS_TYPE_BINARY, data, len, -1);
    }
}

static void serial_due(void *arg)
{
    if (httpd_queue_work(server, serial_work, NULL) != ESP_OK) {
        ser_queued = false; /* the next chunk tries again */
    }
}

/* Whole records only. The next frame is queued while the last one is being sent, and takes
 * everything that came meanwhile. Work items run one at a time, so two never share a buffer. */
void web_push_serial(const uint8_t *records, size_t len)
{
    if (!server || client_count <= 0) {
        return;
    }
    xSemaphoreTake(ser_lock, portMAX_DELAY);
    if (ser_len + len > SER_BUF) {
        ser_skipped += len;
    } else {
        memcpy(ser[ser_fill] + ser_len, records, len);
        ser_len += len;
    }
    if (!ser_queued) {
        int64_t wait = ser_sent + SER_PACE - esp_timer_get_time();
        ser_queued = wait > 0 ? esp_timer_start_once(ser_timer, wait) == ESP_OK
                              : httpd_queue_work(server, serial_work, NULL) == ESP_OK;
    }
    xSemaphoreGive(ser_lock);
}

void web_push_json(const char *json)
{
    push(HTTPD_WS_TYPE_TEXT, json, strlen(json), -1);
}

void web_event(const char *what, const char *who)
{
    uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (!ev_lock) {
        return; /* before web_start */
    }
    xSemaphoreTake(ev_lock, portMAX_DELAY);
    event_t *e = &events[ev_next];
    e->ms = ms;
    strlcpy(e->what, what, sizeof(e->what));
    strlcpy(e->who, who ? who : "", sizeof(e->who));
    ev_next = (ev_next + 1) % MAX_EVENTS;
    if (ev_count < MAX_EVENTS) {
        ev_count++;
    }
    xSemaphoreGive(ev_lock);

    char line[128];
    int n = snprintf(line, sizeof(line), "[bridge] %s%s%s\n", what, who && *who ? " by " : "", who ? who : "");
    pinscope_log(line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
    ESP_LOGI(TAG, "%.*s", n - 1, line);

    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "ev", "event");
    cJSON_AddNumberToObject(o, "t", ms);
    cJSON_AddStringToObject(o, "what", what);
    cJSON_AddStringToObject(o, "who", who ? who : "");
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) {
        web_push_json(s);
        free(s);
    }
}

char *web_events_json(void)
{
    cJSON *arr = cJSON_CreateArray();
    xSemaphoreTake(ev_lock, portMAX_DELAY);
    for (int i = 0; i < ev_count; i++) {
        event_t *e = &events[(ev_next - ev_count + i + MAX_EVENTS) % MAX_EVENTS];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "t", e->ms);
        cJSON_AddStringToObject(o, "what", e->what);
        cJSON_AddStringToObject(o, "who", e->who);
        cJSON_AddItemToArray(arr, o);
    }
    xSemaphoreGive(ev_lock);
    char *s = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    return s;
}

/* ---------------- state ---------------- */

static const char *pinscope_state_name(void)
{
    switch (pinscope_state()) {
    case PINSCOPE_ONLINE: return "online";
    case PINSCOPE_CONNECTING: return "connecting";
    case PINSCOPE_REJECTED: return "rejected";
    default: return S.key[0] ? "stopped" : "off";
    }
}

static cJSON *status_json(void)
{
    target_stats_t t;
    net_status_t n;
    target_stats(&t);
    net_status(&n);
    int64_t now = esp_timer_get_time();
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "now", (double)(now / 1000));
    cJSON_AddNumberToObject(o, "rx", (double)t.rx_bytes);
    cJSON_AddNumberToObject(o, "tx", (double)t.tx_bytes);
    cJSON_AddNumberToObject(o, "lines", (double)t.lines);
    cJSON_AddNumberToObject(o, "rate", t.rx_rate);
    cJSON_AddNumberToObject(o, "silent", t.last_rx_us ? (double)((now - t.last_rx_us) / 1000) : -1);
    cJSON_AddBoolToObject(o, "power", t.power);
    cJSON_AddBoolToObject(o, "holding", t.holding_reset);
    cJSON_AddBoolToObject(o, "detecting", t.detecting);
    cJSON_AddBoolToObject(o, "loose", t.loose);
    cJSON_AddNumberToObject(o, "dropped", t.forwarded_drop);
    cJSON_AddNumberToObject(o, "skipped", ser_skipped);
    cJSON_AddNumberToObject(o, "baud", S.baud);
    cJSON *g = cJSON_AddArrayToObject(o, "gpio");
    for (int i = 0; i < 2; i++) {
        cJSON_AddItemToArray(g, cJSON_CreateNumber(target_gpio_level(i)));
    }
    cJSON_AddBoolToObject(o, "wifi", n.sta_connected);
    cJSON_AddNumberToObject(o, "rssi", n.rssi);
    cJSON_AddStringToObject(o, "ip", n.ip);
    cJSON_AddStringToObject(o, "host", n.host);
    cJSON_AddBoolToObject(o, "trying", n.trying);
    /* 15, 202, 204: the handshake failed, nearly always a wrong password; 201: not in range. */
    const char *we = !n.last_reason || n.sta_connected ? "" :
                     n.last_reason == 201 ? "not found" :
                     (n.last_reason == 15 || n.last_reason == 202 || n.last_reason == 204 || n.last_reason == 2) ? "password" : "other";
    cJSON_AddStringToObject(o, "wifi_err", we);
    cJSON_AddBoolToObject(o, "hotspot", n.ap_on);
    cJSON_AddStringToObject(o, "pinscope", pinscope_state_name());
    cJSON_AddStringToObject(o, "url", pinscope_url());
    cJSON_AddNumberToObject(o, "heap", esp_get_free_heap_size());
    cJSON_AddNumberToObject(o, "heap_min", esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(o, "viewers", client_count);
    return o;
}

static esp_err_t state_get(httpd_req_t *req)
{
    net_status_t n;
    net_status(&n);
    cJSON *o = cJSON_CreateObject();
    cJSON *s = cJSON_AddObjectToObject(o, "settings");
    cJSON_AddStringToObject(s, "ssid", S.ssid);
    cJSON_AddStringToObject(s, "name", S.name);
    cJSON_AddBoolToObject(s, "has_key", S.key[0] != 0);
    cJSON_AddBoolToObject(s, "has_pin", S.pin[0] != 0);
    cJSON_AddNumberToObject(s, "baud", S.baud);
    cJSON_AddNumberToObject(s, "data_bits", S.data_bits);
    cJSON_AddNumberToObject(s, "parity", S.parity);
    cJSON_AddNumberToObject(s, "stop_bits", S.stop_bits);
    cJSON_AddNumberToObject(s, "line_end", S.line_end);
    cJSON_AddBoolToObject(s, "pwr_active_high", S.pwr_active_high);
    cJSON_AddNumberToObject(s, "pwr_boot", S.pwr_boot);
    cJSON_AddNumberToObject(s, "kind", S.kind);
    cJSON_AddBoolToObject(s, "rst_wired", S.rst_wired);
    cJSON_AddBoolToObject(s, "pwr_wired", S.pwr_wired);
    cJSON_AddNumberToObject(s, "rst_ms", S.rst_ms);
    cJSON_AddNumberToObject(s, "cycle_ms", S.cycle_ms);
    cJSON_AddBoolToObject(s, "usb_mirror", S.usb_mirror);
    cJSON_AddBoolToObject(s, "forward", S.forward);
    cJSON_AddNumberToObject(s, "brightness", S.brightness);
    cJSON *gm = cJSON_AddArrayToObject(s, "gpio_mode");
    cJSON *go = cJSON_AddArrayToObject(s, "gpio_out");
    for (int i = 0; i < 2; i++) {
        cJSON_AddItemToArray(gm, cJSON_CreateNumber(S.gpio_mode[i]));
        cJSON_AddItemToArray(go, cJSON_CreateNumber(S.gpio_out[i]));
    }
    cJSON_AddItemToObject(o, "status", status_json());
    cJSON *d = cJSON_AddObjectToObject(o, "device");
    const esp_app_desc_t *app = esp_app_get_description();
    cJSON_AddStringToObject(d, "product", BRIDGE_PRODUCT);
    cJSON_AddStringToObject(d, "board", BRIDGE_BOARD);
    cJSON_AddStringToObject(d, "firmware", app->version);
    cJSON_AddStringToObject(d, "idf", app->idf_ver);
    cJSON_AddStringToObject(d, "sdk", PINSCOPE_VERSION);
    cJSON_AddStringToObject(d, "host", n.host);
    cJSON_AddStringToObject(d, "hotspot_name", n.ap_ssid);
    cJSON_AddBoolToObject(d, "setup", S.ssid[0] == 0);
    cJSON_AddBoolToObject(o, "authed", req_authed(req));
    char *ev = web_events_json();
    cJSON_AddItemToObject(o, "events", cJSON_Parse(ev ? ev : "[]"));
    free(ev);
    return send_json(req, o);
}

/* ---------------- settings ---------------- */

static bool get_num(cJSON *o, const char *k, double lo, double hi, double *out)
{
    cJSON *v = cJSON_GetObjectItem(o, k);
    if (!cJSON_IsNumber(v) || v->valuedouble < lo || v->valuedouble > hi) {
        return false;
    }
    *out = v->valuedouble;
    return true;
}

static bool get_bool(cJSON *o, const char *k, bool *out)
{
    cJSON *v = cJSON_GetObjectItem(o, k);
    if (!cJSON_IsBool(v)) {
        return false;
    }
    *out = cJSON_IsTrue(v);
    return true;
}

static esp_err_t settings_post(httpd_req_t *req)
{
    if (!req_authed(req)) {
        return deny(req);
    }
    char *b = read_body(req, 1024);
    cJSON *o = b ? cJSON_Parse(b) : NULL;
    free(b);
    if (!o) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
    }
    double v;
    bool f, uart = false;
    char changes[160] = "";
    if (get_num(o, "baud", 300, 5000000, &v) && (uint32_t)v != S.baud) {
        S.baud = v;
        uart = true;
        snprintf(changes, sizeof(changes), "baud %lu", (unsigned long)S.baud);
    }
    if (get_num(o, "data_bits", 5, 8, &v)) {
        uart |= S.data_bits != (uint8_t)v;
        S.data_bits = v;
    }
    if (get_num(o, "parity", 0, 2, &v)) {
        uart |= S.parity != (uint8_t)v;
        S.parity = v;
    }
    if (get_num(o, "stop_bits", 1, 2, &v)) {
        uart |= S.stop_bits != (uint8_t)v;
        S.stop_bits = v;
    }
    if (get_num(o, "line_end", 0, 3, &v)) {
        S.line_end = v;
    }
    if (get_bool(o, "pwr_active_high", &f)) {
        S.pwr_active_high = f;
        target_apply_power_level();
    }
    if (get_num(o, "pwr_boot", 0, 2, &v)) {
        S.pwr_boot = v;
    }
    if (get_num(o, "kind", 0, 6, &v)) {
        S.kind = v;
    }
    if (get_bool(o, "rst_wired", &f)) {
        S.rst_wired = f;
    }
    if (get_bool(o, "pwr_wired", &f)) {
        S.pwr_wired = f;
    }
    if (get_num(o, "rst_ms", 10, 5000, &v)) {
        S.rst_ms = v;
    }
    if (get_num(o, "cycle_ms", 100, 60000, &v)) {
        S.cycle_ms = v;
    }
    if (get_bool(o, "usb_mirror", &f)) {
        S.usb_mirror = f;
    }
    if (get_bool(o, "forward", &f)) {
        S.forward = f;
    }
    if (get_num(o, "brightness", 0, 100, &v)) {
        S.brightness = v;
    }
    cJSON *gm = cJSON_GetObjectItem(o, "gpio_mode"), *go = cJSON_GetObjectItem(o, "gpio_out");
    if (cJSON_IsArray(gm) || cJSON_IsArray(go)) {
        for (int i = 0; i < 2; i++) {
            cJSON *m = cJSON_GetArrayItem(gm, i), *x = cJSON_GetArrayItem(go, i);
            if (cJSON_IsNumber(m)) {
                S.gpio_mode[i] = m->valueint ? GPIO_MODE_OUT : GPIO_MODE_IN;
            }
            if (cJSON_IsNumber(x)) {
                S.gpio_out[i] = x->valueint ? 1 : 0;
            }
        }
        target_gpio_apply();
    }
    cJSON *name = cJSON_GetObjectItem(o, "name");
    if (cJSON_IsString(name) && name->valuestring[0]) {
        strlcpy(S.name, name->valuestring, sizeof(S.name));
    }
    cJSON *pin = cJSON_GetObjectItem(o, "pin");
    if (cJSON_IsString(pin)) {
        strlcpy(S.pin, pin->valuestring, sizeof(S.pin));
        strlcpy(changes, S.pin[0] ? "control PIN set" : "control PIN removed", sizeof(changes));
    }
    cJSON_Delete(o);
    settings_save();
    if (uart) {
        target_apply_uart();
        if (!changes[0]) {
            snprintf(changes, sizeof(changes), "serial format %u%c%u", S.data_bits, "NEO"[S.parity], S.stop_bits);
        }
    }
    char who[48];
    req_who(req, who, sizeof(who));
    web_event(changes[0] ? changes : "settings changed", who);
    web_push_json("{\"ev\":\"settings\"}");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* ---------------- actions ---------------- */

static esp_err_t action_post(httpd_req_t *req)
{
    if (!req_authed(req)) {
        return deny(req);
    }
    char *b = read_body(req, 256);
    cJSON *o = b ? cJSON_Parse(b) : NULL;
    free(b);
    cJSON *d = o ? cJSON_GetObjectItem(o, "do") : NULL;
    if (!cJSON_IsString(d)) {
        cJSON_Delete(o);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing do");
    }
    char who[48];
    req_who(req, who, sizeof(who));
    const char *a = d->valuestring;
    bool ok = true;
    if (!strcmp(a, "reset")) {
        target_reset(who);
    } else if (!strcmp(a, "boot")) {
        target_bootloader(who);
    } else if (!strcmp(a, "power_on")) {
        target_power(true, who);
    } else if (!strcmp(a, "power_off")) {
        target_power(false, who);
    } else if (!strcmp(a, "power_cycle")) {
        target_power_cycle(who);
    } else if (!strcmp(a, "hold")) {
        target_hold_reset(true, who);
    } else if (!strcmp(a, "release")) {
        target_hold_reset(false, who);
    } else if (!strcmp(a, "detect")) {
        bool rst = false;
        get_bool(o, "reset", &rst);
        ok = target_detect_baud(rst, who);
    } else if (!strcmp(a, "restart")) {
        web_event("bridge restart", who);
        net_restart_soon(800);
    } else if (!strcmp(a, "hotspot")) {
        net_ap_start(15);
    } else {
        ok = false;
    }
    cJSON_Delete(o);
    web_push_json("{\"ev\":\"tick\"}");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t send_post(httpd_req_t *req)
{
    if (!req_authed(req)) {
        return deny(req);
    }
    char *b = read_body(req, 4096);
    if (!b) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "too long");
    }
    char who[48];
    req_who(req, who, sizeof(who));
    size_t n = target_send((uint8_t *)b, req->content_len, who);
    free(b);
    char r[40];
    snprintf(r, sizeof(r), "{\"sent\":%u}", (unsigned)n);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, r);
}

/* ---------------- Wi-Fi setup ---------------- */

static esp_err_t scan_get(httpd_req_t *req)
{
    if (!req_authed(req)) {
        return deny(req);
    }
    char *s = net_scan_json();
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, s ? s : "[]");
    free(s);
    return r;
}

static esp_err_t wifi_post(httpd_req_t *req)
{
    if (!req_authed(req)) {
        return deny(req);
    }
    char *b = read_body(req, 512);
    cJSON *o = b ? cJSON_Parse(b) : NULL;
    free(b);
    if (!o) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
    }
    cJSON *ssid = cJSON_GetObjectItem(o, "ssid"), *pass = cJSON_GetObjectItem(o, "pass");
    cJSON *key = cJSON_GetObjectItem(o, "key"), *name = cJSON_GetObjectItem(o, "name");
    if (cJSON_IsString(ssid)) {
        strlcpy(S.ssid, ssid->valuestring, sizeof(S.ssid));
        if (cJSON_IsString(pass)) {
            strlcpy(S.pass, pass->valuestring, sizeof(S.pass));
        }
    }
    if (cJSON_IsString(key)) {
        strlcpy(S.key, key->valuestring, sizeof(S.key));
    }
    if (cJSON_IsString(name) && name->valuestring[0]) {
        strlcpy(S.name, name->valuestring, sizeof(S.name));
    }
    bool test = false;
    get_bool(o, "test", &test);
    cJSON_Delete(o);
    settings_save();
    char who[48];
    req_who(req, who, sizeof(who));
    net_status_t n;
    net_status(&n);
    if (test && n.ap_on) {
        /* From the setup wizard over the hotspot: join now and show the address. */
        web_event("network saved, joining", who);
        net_try_sta(true);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":true,\"testing\":true}");
    }
    web_event("network settings saved, restarting", who);
    net_restart_soon(1500);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* ---------------- macros ---------------- */

static esp_err_t macros_get_h(httpd_req_t *req)
{
    char *m = macros_get();
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, m);
    free(m);
    return r;
}

static esp_err_t macros_post(httpd_req_t *req)
{
    if (!req_authed(req)) {
        return deny(req);
    }
    char *b = read_body(req, 2048);
    cJSON *o = b ? cJSON_Parse(b) : NULL;
    bool ok = o && cJSON_IsArray(o) && macros_set(b, req->content_len);
    cJSON_Delete(o);
    free(b);
    if (ok) {
        web_push_json("{\"ev\":\"macros\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

/* ---------------- WebSocket ---------------- */

static client_t *client_of(int fd)
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd == fd) {
            return &clients[i];
        }
    }
    return NULL;
}

static void send_history(void *arg)
{
    int fd = (int)(intptr_t)arg;
    size_t len = 0;
    uint8_t *h = history_copy(&len);
    if (h) {
        /* First text frame tells the page a history follows (and the clock). */
        char hello[96];
        snprintf(hello, sizeof(hello), "{\"ev\":\"hello\",\"now\":%lld,\"history\":%u}",
                 (long long)(esp_timer_get_time() / 1000), (unsigned)len);
        httpd_ws_frame_t t = { .type = HTTPD_WS_TYPE_TEXT, .payload = (uint8_t *)hello, .len = strlen(hello), .final = true };
        httpd_ws_send_frame_async(server, fd, &t);
        if (len) {
            httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_BINARY, .payload = h, .len = len, .final = true };
            httpd_ws_send_frame_async(server, fd, &f);
        }
        free(h);
    }
}

/* A page has connected: remember it and send what the target wrote so far. */
static esp_err_t ws_open(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    client_t *c = client_of(0);
    if (!c) {
        return ESP_FAIL; /* full */
    }
    c->fd = fd;
    c->authed = S.pin[0] == 0;
    client_count++;
    httpd_queue_work(server, send_history, (void *)(intptr_t)fd);
    return ESP_OK;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
#if !CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
    /* ESP-IDF 5 calls the handler once for the handshake; ESP-IDF 6 has a callback for it. */
    if (req->method == HTTP_GET) {
        return ws_open(req);
    }
#endif
    httpd_ws_frame_t f = { 0 };
    if (httpd_ws_recv_frame(req, &f, 0) != ESP_OK || f.len > 4096) {
        return ESP_FAIL;
    }
    uint8_t *buf = malloc(f.len + 1);
    if (!buf) {
        return ESP_ERR_NO_MEM;
    }
    f.payload = buf;
    if (httpd_ws_recv_frame(req, &f, f.len) != ESP_OK) {
        free(buf);
        return ESP_FAIL;
    }
    buf[f.len] = 0;
    client_t *c = client_of(fd);
    if (f.type == HTTPD_WS_TYPE_BINARY) {
        if (c && (c->authed || !S.pin[0])) {
            char who[48];
            req_who(req, who, sizeof(who));
            target_send(buf, f.len, who);
        } else {
            push(HTTPD_WS_TYPE_TEXT, "{\"ev\":\"auth\",\"ok\":false}", 25, fd);
        }
    } else if (f.type == HTTPD_WS_TYPE_TEXT) {
        cJSON *o = cJSON_Parse((char *)buf);
        cJSON *pin = o ? cJSON_GetObjectItem(o, "auth") : NULL;
        if (cJSON_IsString(pin) && c) {
            c->authed = pin_ok(pin->valuestring);
            const char *r = c->authed ? "{\"ev\":\"auth\",\"ok\":true}" : "{\"ev\":\"auth\",\"ok\":false}";
            push(HTTPD_WS_TYPE_TEXT, r, strlen(r), fd);
        }
        cJSON_Delete(o);
    }
    free(buf);
    return ESP_OK;
}

/* ---------------- page, captive portal ---------------- */

static esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, (const char *)page_start, page_end - page_start);
}

/* The page's fonts, from flash: the setup hotspot has no internet. Kept by the browser. */
static esp_err_t font_get(httpd_req_t *req)
{
    static const struct {
        const char *uri;
        const uint8_t *start, *end;
    } fonts[] = {
        { "/fonts/plex-sans-400.woff2", sans400_start, sans400_end },
        { "/fonts/plex-sans-600.woff2", sans600_start, sans600_end },
        { "/fonts/plex-mono-400.woff2", mono400_start, mono400_end },
    };
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        if (strcmp(req->uri, fonts[i].uri) == 0) {
            httpd_resp_set_type(req, "font/woff2");
            httpd_resp_set_hdr(req, "Cache-Control", "public, max-age=31536000, immutable");
            return httpd_resp_send(req, (const char *)fonts[i].start, fonts[i].end - fonts[i].start);
        }
    }
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    return ESP_FAIL;
}

/* On the hotspot every unknown address leads to the page (phones then open it). */
static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t err)
{
    net_status_t n;
    net_status(&n);
    char host[64] = "";
    httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
    if (n.ap_on && strcmp(host, "192.168.4.1") != 0 && strncmp(req->uri, "/api/", 5) != 0) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    return ESP_FAIL;
}

/* esp_http_server sends headers and body separately; without TCP_NODELAY the
 * body waits for a delayed ACK, on the LAN and through the tunnel. */
static esp_err_t on_open(httpd_handle_t hd, int fd)
{
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return ESP_OK;
}

static void on_close(httpd_handle_t hd, int fd)
{
    client_t *c = client_of(fd);
    if (c) {
        c->fd = 0;
        client_count--;
    }
    close(fd);
}

/* Once a second, while a page is open: counters and connection state. */
static void status_task(void *arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (client_count <= 0) {
            continue;
        }
        cJSON *o = status_json();
        cJSON_AddStringToObject(o, "ev", "status");
        char *s = cJSON_PrintUnformatted(o);
        cJSON_Delete(o);
        if (s) {
            web_push_json(s);
            free(s);
        }
    }
}

void web_start(void)
{
    ev_lock = xSemaphoreCreateMutex();
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets = 11;
    cfg.max_uri_handlers = 16;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 6144;
    cfg.open_fn = on_open;
    cfg.close_fn = on_close;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    ser_lock = xSemaphoreCreateMutex();
    const esp_timer_create_args_t due = { .callback = serial_due, .name = "console" };
    esp_timer_create(&due, &ser_timer);
    ser[0] = malloc(SER_BUF);
    ser[1] = malloc(SER_BUF);
    if (!ser[0] || !ser[1]) {
        ESP_LOGE(TAG, "no memory for the console");
        return;
    }
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "http server failed");
        return;
    }
    const httpd_uri_t uris[] = {
        { .uri = "/", .method = HTTP_GET, .handler = page_get },
        { .uri = "/index.html", .method = HTTP_GET, .handler = page_get },
        { .uri = "/fonts/*", .method = HTTP_GET, .handler = font_get },
        { .uri = "/api/state", .method = HTTP_GET, .handler = state_get },
        { .uri = "/api/settings", .method = HTTP_POST, .handler = settings_post },
        { .uri = "/api/action", .method = HTTP_POST, .handler = action_post },
        { .uri = "/api/send", .method = HTTP_POST, .handler = send_post },
        { .uri = "/api/scan", .method = HTTP_GET, .handler = scan_get },
        { .uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_post },
        { .uri = "/api/macros", .method = HTTP_GET, .handler = macros_get_h },
        { .uri = "/api/macros", .method = HTTP_POST, .handler = macros_post },
        { .uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true,
#if CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
          .ws_post_handshake_cb = ws_open,
#endif
        },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(server, &uris[i]);
    }
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
    xTaskCreate(status_task, "status", 3072, NULL, 3, NULL);
}
