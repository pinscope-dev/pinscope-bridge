/* Setup over USB, for pinscope.dev in Chrome or Edge (Web Serial).
 *
 * The page sends lines that start with ESC "PSB:" followed by JSON; the bridge answers
 * the same way, between the target's own output. With one page the person picks the
 * Wi-Fi network and the project, and the project key travels over the cable: nothing
 * to copy, no hotspot. */
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_mac.h"

#include "bridge.h"
#include "pinscope.h"

static const char *TAG = "usbsetup";

static void reply(cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!s) {
        return;
    }
    static const char head[] = "\r\n" USB_CMD_PREFIX;
    size_t len = strlen(s), hl = sizeof(head) - 1;
    char *line = malloc(hl + len + 3);
    if (line) {
        memcpy(line, head, hl);
        memcpy(line + hl, s, len);
        memcpy(line + hl + len, "\r\n", 3);
        usb_write(line, hl + len + 2, true);
        free(line);
    }
    free(s);
}

static const char *ps_name(void)
{
    if (!S.key[0]) {
        return "off";
    }
    switch (pinscope_state()) {
    case PINSCOPE_ONLINE: return "online";
    case PINSCOPE_REJECTED: return "rejected";
    default: return net_pinscope_started() ? "connecting" : "waiting";
    }
}

/* What the page shows: who this is and how far it got. */
static cJSON *about(const char *ev)
{
    net_status_t n;
    net_status(&n);
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    char uid[13];
    snprintf(uid, sizeof(uid), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "ev", ev);
    cJSON_AddStringToObject(o, "product", BRIDGE_PRODUCT);
    cJSON_AddStringToObject(o, "board", BRIDGE_BOARD);
    cJSON_AddStringToObject(o, "firmware", esp_app_get_description()->version);
    cJSON_AddStringToObject(o, "uid", uid); /* the device id Pinscope sees */
    cJSON_AddStringToObject(o, "host", n.host);
    cJSON_AddStringToObject(o, "name", S.name);
    cJSON_AddStringToObject(o, "ssid", S.ssid);
    cJSON_AddBoolToObject(o, "has_key", S.key[0] != 0);
    cJSON_AddBoolToObject(o, "wifi", n.sta_connected);
    cJSON_AddStringToObject(o, "ip", n.ip);
    cJSON_AddStringToObject(o, "wifi_err", !n.last_reason || n.sta_connected ? "" :
                            n.last_reason == 201 ? "not found" :
                            (n.last_reason == 15 || n.last_reason == 202 || n.last_reason == 204 || n.last_reason == 2) ? "password" : "other");
    cJSON_AddStringToObject(o, "pinscope", ps_name());
    cJSON_AddStringToObject(o, "url", pinscope_url() ? pinscope_url() : "");
    return o;
}

void usb_command(const char *json)
{
    cJSON *in = cJSON_Parse(json);
    cJSON *c = in ? cJSON_GetObjectItem(in, "cmd") : NULL;
    const char *cmd = cJSON_IsString(c) ? c->valuestring : "";

    if (!strcmp(cmd, "hello") || !strcmp(cmd, "status")) {
        reply(about(cmd));
    } else if (!strcmp(cmd, "scan")) {
        char *list = net_scan_json();
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ev", "scan");
        cJSON_AddItemToObject(o, "networks", cJSON_Parse(list ? list : "[]"));
        free(list);
        reply(o);
    } else if (!strcmp(cmd, "setup")) {
        cJSON *ssid = cJSON_GetObjectItem(in, "ssid"), *pass = cJSON_GetObjectItem(in, "pass");
        cJSON *key = cJSON_GetObjectItem(in, "key"), *name = cJSON_GetObjectItem(in, "name");
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ev", "saved");
        if (cJSON_IsString(key) && key->valuestring[0] && strncmp(key->valuestring, "psk_", 4)) {
            cJSON_SetValuestring(cJSON_GetObjectItem(o, "ev"), "error");
            cJSON_AddStringToObject(o, "error", "That is not a Pinscope project key.");
            reply(o);
            cJSON_Delete(in);
            return;
        }
        bool new_key = cJSON_IsString(key) && strcmp(key->valuestring, S.key);
        if (cJSON_IsString(name) && name->valuestring[0]) {
            strlcpy(S.name, name->valuestring, sizeof(S.name));
        }
        if (cJSON_IsString(key)) {
            strlcpy(S.key, key->valuestring, sizeof(S.key));
        }
        bool join = false;
        if (cJSON_IsString(ssid) && ssid->valuestring[0]) {
            strlcpy(S.ssid, ssid->valuestring, sizeof(S.ssid));
            strlcpy(S.pass, cJSON_IsString(pass) ? pass->valuestring : "", sizeof(S.pass));
            join = true;
        }
        settings_save();
        web_event("set up over USB", "usb");
        /* Pinscope already running with another key: a restart applies the new one. */
        bool restart = new_key && net_pinscope_started();
        cJSON_AddBoolToObject(o, "restarting", restart);
        reply(o);
        if (restart) {
            net_restart_soon(800);
        } else if (join) {
            net_try_sta(false); /* Pinscope starts by itself once the network is up */
        }
        ESP_LOGI(TAG, "setup over USB%s", restart ? ", restarting" : "");
    } else if (!strcmp(cmd, "restart")) {
        reply(about("restarting"));
        net_restart_soon(500);
    }
    cJSON_Delete(in);
}
