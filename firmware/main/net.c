/* Wi-Fi, the setup hotspot (with a captive DNS), mDNS and Pinscope.
 *
 * No network saved: the bridge opens the hotspot "Pinscope-Bridge-XXXX" and
 * every address leads to its page, where the network and the project key are
 * entered. The full page works over the hotspot too, for use in the field.
 * A saved network that cannot be reached for 45 s also opens the hotspot, so a
 * wrong password can be fixed; it closes again once the network is back.
 */
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"

#include "bridge.h"
#include "pinscope.h"

static const char *TAG = "net";

static esp_netif_t *sta_if, *ap_if;
static net_status_t ns;
static int64_t ap_until_us; /* 0 = no timeout */
static bool ap_for_failure, ever_connected, have_sta, restart_after_ap;
static int64_t boot_us;
static TaskHandle_t dns_task_h;

/* ---------------- captive DNS: every name is 192.168.4.1 ---------------- */

static void dns_task(void *arg)
{
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
        ESP_LOGE(TAG, "dns bind failed");
        if (s >= 0) {
            close(s);
        }
        dns_task_h = NULL;
        vTaskDelete(NULL);
    }
    uint8_t q[300];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(s, q, sizeof(q) - 16, 0, (struct sockaddr *)&from, &fl);
        if (n < 12 || !ns.ap_on) {
            continue;
        }
        /* Find the end of the question. */
        int p = 12;
        while (p < n && q[p]) {
            p += q[p] + 1;
        }
        p += 5;
        if (p > n) {
            continue;
        }
        uint16_t qtype = (q[p - 4] << 8) | q[p - 3];
        q[2] = 0x84 | (q[2] & 0x01); /* response, authoritative, keep RD */
        q[3] = 0x00;
        q[6] = 0;
        q[7] = qtype == 1 ? 1 : 0; /* one answer for A, none otherwise */
        q[8] = q[9] = q[10] = q[11] = 0;
        int len = p;
        if (qtype == 1) {
            const uint8_t ans[] = { 0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1 };
            memcpy(q + p, ans, sizeof(ans));
            len += sizeof(ans);
        }
        sendto(s, q, len, 0, (struct sockaddr *)&from, fl);
    }
}

/* ---------------- hotspot ---------------- */

static void ap_on(void)
{
    if (ns.ap_on) {
        return;
    }
    wifi_config_t ap = { 0 };
    strlcpy((char *)ap.ap.ssid, ns.ap_ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen(ns.ap_ssid);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    ns.ap_on = true;
    if (!dns_task_h) {
        xTaskCreate(dns_task, "dns", 3072, NULL, 4, &dns_task_h);
    }
    ESP_LOGI(TAG, "hotspot %s on, http://192.168.4.1", ns.ap_ssid);
}

static void ap_off(void)
{
    if (!ns.ap_on) {
        return;
    }
    ns.ap_on = false;
    ap_for_failure = false;
    esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_LOGI(TAG, "hotspot off");
}

void net_ap_start(int minutes)
{
    ap_until_us = minutes > 0 ? esp_timer_get_time() + (int64_t)minutes * 60000000LL : 0;
    ap_on();
    web_event("setup hotspot on", "button");
}

/* ---------------- Wi-Fi events ---------------- */

static esp_timer_handle_t retry_timer;
static volatile bool scanning;

static void retry(void *arg)
{
    if (!scanning) {
        esp_wifi_connect();
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START && have_sta) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        /* Computers ask for the .local name's IPv6 address too, and wait 5 s when nobody answers. */
        esp_netif_create_ip6_linklocal(sta_if);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ns.sta_connected = false;
        ns.last_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        ns.ip[0] = 0;
        if (have_sta && !scanning) {
            /* Every attempt moves the radio off the hotspot's channel and blocks scans: with the
             * hotspot open and nobody waiting for the result, try only now and then. */
            uint64_t wait = ns.ap_on && !ns.trying ? 20000000 : ever_connected ? 1000000 : 3000000;
            esp_timer_stop(retry_timer);
            esp_timer_start_once(retry_timer, wait);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(ns.ip, sizeof(ns.ip), IPSTR, IP2STR(&e->ip_info.ip));
        ns.sta_connected = true;
        ns.last_reason = 0;
        ever_connected = true;
        ESP_LOGI(TAG, "connected, http://%s or http://%s.local", ns.ip, ns.host);
        pinscope_kick();
        if (ap_for_failure) {
            ap_off();
        }
    }
}

static bool ps_started;

/* Pinscope with the key in S; once. A key set later (wizard, USB) starts it without a restart. */
void net_pinscope_start(void)
{
    if (ps_started || !S.key[0]) {
        return;
    }
    static pinscope_config_t pc;
    pc = (pinscope_config_t){
        .project_key = S.key,
        .device_name = S.name,
        .ports = { 80 },
        .log_capture = PINSCOPE_OFF,
        .firmware_version = esp_app_get_description()->version,
    };
    ps_started = pinscope_start(&pc) == 0;
}

bool net_pinscope_started(void)
{
    return ps_started;
}

/* Every few seconds: hotspot timeouts and the failure fallback. */
static void watch_task(void *arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        int64_t t = esp_timer_get_time();
        if (ns.sta_connected && S.key[0] && !ps_started) {
            net_pinscope_start();
        }
        wifi_ap_record_t ap;
        ns.rssi = ns.sta_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
        if (ns.ap_on && ap_until_us && t > ap_until_us && have_sta) {
            ap_until_us = 0;
            if (restart_after_ap) {
                esp_restart(); /* setup done: start clean, with Pinscope if a key was given */
            }
            ap_off();
        }
        if (have_sta && !ns.sta_connected && !ns.ap_on && t - boot_us > 45000000) {
            ESP_LOGW(TAG, "network not reachable, opening the hotspot");
            ap_for_failure = true;
            ap_on();
        }
    }
}

char *net_scan_json(void)
{
    wifi_scan_config_t sc = { .show_hidden = false };
    cJSON *arr = cJSON_CreateArray();
    esp_err_t err = ESP_FAIL;
    /* No scan while joining: a bridge that looks for a network that is gone would never list the others. */
    bool pause = have_sta && !ns.sta_connected;
    if (pause) {
        scanning = true;
        esp_timer_stop(retry_timer);
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    for (int i = 0; i < 6; i++) { /* busy just after start or while joining: try again */
        err = esp_wifi_scan_start(&sc, true);
        if (err == ESP_OK) {
            break;
        }
        ESP_LOGW(TAG, "scan: %s, retrying", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (err == ESP_OK) {
        uint16_t n = 20;
        wifi_ap_record_t *recs = calloc(n, sizeof(*recs));
        if (recs && esp_wifi_scan_get_ap_records(&n, recs) == ESP_OK) {
            for (int i = 0; i < n; i++) {
                if (!recs[i].ssid[0]) {
                    continue;
                }
                bool dup = false;
                cJSON *it;
                cJSON_ArrayForEach(it, arr)
                {
                    if (!strcmp(cJSON_GetObjectItem(it, "ssid")->valuestring, (char *)recs[i].ssid)) {
                        dup = true;
                    }
                }
                if (dup) {
                    continue;
                }
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "ssid", (char *)recs[i].ssid);
                cJSON_AddNumberToObject(o, "rssi", recs[i].rssi);
                cJSON_AddBoolToObject(o, "open", recs[i].authmode == WIFI_AUTH_OPEN);
                cJSON_AddItemToArray(arr, o);
            }
        }
        free(recs);
    }
    if (pause) {
        /* leave time to type the password before the next attempt */
        scanning = false;
        esp_timer_stop(retry_timer);
        esp_timer_start_once(retry_timer, ns.ap_on ? 20000000 : 1000000);
    }
    char *s = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    return s;
}

void net_status(net_status_t *out)
{
    *out = ns;
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS((int)(intptr_t)arg));
    esp_restart();
}

void net_try_sta(bool keep_hotspot)
{
    wifi_config_t sta = { 0 };
    strlcpy((char *)sta.sta.ssid, S.ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, S.pass, sizeof(sta.sta.password));
    sta.sta.threshold.authmode = S.pass[0] ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
    esp_timer_stop(retry_timer);
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    have_sta = true;
    ns.trying = true;
    ns.last_reason = 0;
    if (keep_hotspot) {
        restart_after_ap = true;
        ap_until_us = esp_timer_get_time() + 10 * 60000000LL;
    } else if (ns.ap_on) {
        ap_until_us = esp_timer_get_time() + 1; /* set up over USB: the hotspot is not needed */
    }
    esp_wifi_connect();
    ESP_LOGI(TAG, "joining %s", S.ssid);
}

void net_restart_soon(int ms)
{
    xTaskCreate(restart_task, "restart", 2048, (void *)(intptr_t)ms, 3, NULL);
}

/* ---------------- start ---------------- */

void net_init(void)
{
    boot_us = esp_timer_get_time();
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(ns.ap_ssid, sizeof(ns.ap_ssid), "Pinscope-Bridge-%02X%02X", mac[4], mac[5]);
    snprintf(ns.host, sizeof(ns.host), "bridge-%02x%02x", mac[4], mac[5]);
    if (!S.name[0]) {
        snprintf(S.name, sizeof(S.name), "Bridge %02X%02X", mac[4], mac[5]);
    }

    esp_netif_init();
    esp_event_loop_create_default();
    sta_if = esp_netif_create_default_wifi_sta();
    ap_if = esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(sta_if, ns.host);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    const esp_timer_create_args_t ta = { .callback = retry, .name = "wifi_retry" };
    esp_timer_create(&ta, &retry_timer);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);

    have_sta = S.ssid[0] != 0;
    esp_wifi_set_mode(have_sta ? WIFI_MODE_STA : WIFI_MODE_APSTA);
    if (have_sta) {
        wifi_config_t sta = { 0 };
        strlcpy((char *)sta.sta.ssid, S.ssid, sizeof(sta.sta.ssid));
        strlcpy((char *)sta.sta.password, S.pass, sizeof(sta.sta.password));
        sta.sta.threshold.authmode = S.pass[0] ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
        esp_wifi_set_config(WIFI_IF_STA, &sta);
    }
    esp_wifi_start();
    /* Always powered: no modem sleep, which misses multicast (the .local name) and adds delay to the terminal. */
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (!have_sta) {
        ap_on();
    }

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(ns.host);
        mdns_instance_name_set(S.name);
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    }
    xTaskCreate(watch_task, "netwatch", 3072, NULL, 3, NULL);

    if (S.key[0]) {
        net_pinscope_start();
    } else {
        ESP_LOGI(TAG, "no project key: local only until one is set");
    }
}
