/* Settings in NVS, namespace "bridge". */
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "bridge.h"

static const char *TAG = "settings";
static const char *NS = "bridge";

settings_t S;

static void defaults(void)
{
    memset(&S, 0, sizeof(S));
    strlcpy(S.ssid, CONFIG_BRIDGE_WIFI_SSID, sizeof(S.ssid));
    strlcpy(S.pass, CONFIG_BRIDGE_WIFI_PASSWORD, sizeof(S.pass));
    strlcpy(S.key, CONFIG_BRIDGE_PROJECT_KEY, sizeof(S.key));
    S.baud = 115200;
    S.data_bits = 8;
    S.parity = 0;
    S.stop_bits = 1;
    S.line_end = LE_CRLF;
    S.pwr_active_high = true;
    S.pwr_boot = PWR_BOOT_ON;
    S.pwr_last = true;
    S.rst_wired = true;
    S.rst_ms = 100;
    S.cycle_ms = 1000;
    S.usb_mirror = true;
    S.forward = true;
    S.brightness = 30;
}

static void get_str(nvs_handle_t h, const char *k, char *out, size_t size)
{
    size_t n = size;
    if (nvs_get_str(h, k, out, &n) != ESP_OK) {
        /* keep the default */
    }
}

static uint32_t get_u32(nvs_handle_t h, const char *k, uint32_t def)
{
    uint32_t v;
    return nvs_get_u32(h, k, &v) == ESP_OK ? v : def;
}

void settings_load(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    defaults();
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "no saved settings, defaults");
        return;
    }
    get_str(h, "ssid", S.ssid, sizeof(S.ssid));
    get_str(h, "pass", S.pass, sizeof(S.pass));
    get_str(h, "key", S.key, sizeof(S.key));
    get_str(h, "name", S.name, sizeof(S.name));
    get_str(h, "pin", S.pin, sizeof(S.pin));
    S.baud = get_u32(h, "baud", S.baud);
    uint32_t fmt = get_u32(h, "fmt", 0);
    if (fmt) {
        S.data_bits = fmt & 0xff;
        S.parity = (fmt >> 8) & 0xff;
        S.stop_bits = (fmt >> 16) & 0xff;
        S.line_end = (fmt >> 24) & 0xff;
    }
    uint32_t pw = get_u32(h, "pwr", 0xffffffff);
    if (pw != 0xffffffff) {
        S.pwr_active_high = pw & 1;
        S.pwr_boot = (pw >> 1) & 3;
        S.pwr_last = (pw >> 3) & 1;
    }
    uint32_t dv = get_u32(h, "dev", 0xffffffff);
    if (dv != 0xffffffff) {
        S.kind = dv & 0xf;
        S.rst_wired = (dv >> 4) & 1;
        S.pwr_wired = (dv >> 5) & 1;
    }
    uint32_t t = get_u32(h, "times", 0);
    if (t) {
        S.rst_ms = t & 0xffff;
        S.cycle_ms = t >> 16;
    }
    uint32_t f = get_u32(h, "flags", 0xffffffff);
    if (f != 0xffffffff) {
        S.usb_mirror = f & 1;
        S.forward = (f >> 1) & 1;
        S.brightness = (f >> 8) & 0xff;
    }
    uint32_t g = get_u32(h, "gpio", 0);
    S.gpio_mode[0] = g & 1;
    S.gpio_out[0] = (g >> 1) & 1;
    S.gpio_mode[1] = (g >> 2) & 1;
    S.gpio_out[1] = (g >> 3) & 1;
    nvs_close(h);
    if (S.baud < 300 || S.baud > 5000000) {
        S.baud = 115200;
    }
    if (S.data_bits < 5 || S.data_bits > 8) {
        S.data_bits = 8;
    }
    if (S.stop_bits != 2) {
        S.stop_bits = 1;
    }
    if (S.brightness > 100) {
        S.brightness = 30;
    }
}

void settings_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "cannot open NVS");
        return;
    }
    nvs_set_str(h, "ssid", S.ssid);
    nvs_set_str(h, "pass", S.pass);
    nvs_set_str(h, "key", S.key);
    nvs_set_str(h, "name", S.name);
    nvs_set_str(h, "pin", S.pin);
    nvs_set_u32(h, "baud", S.baud);
    nvs_set_u32(h, "fmt", S.data_bits | (S.parity << 8) | (S.stop_bits << 16) | ((uint32_t)S.line_end << 24));
    nvs_set_u32(h, "pwr", (S.pwr_active_high ? 1 : 0) | (S.pwr_boot << 1) | (S.pwr_last ? 8 : 0));
    nvs_set_u32(h, "dev", (S.kind & 0xf) | (S.rst_wired ? 16 : 0) | (S.pwr_wired ? 32 : 0));
    nvs_set_u32(h, "times", S.rst_ms | ((uint32_t)S.cycle_ms << 16));
    nvs_set_u32(h, "flags", (S.usb_mirror ? 1 : 0) | (S.forward ? 2 : 0) | ((uint32_t)S.brightness << 8));
    nvs_set_u32(h, "gpio", (S.gpio_mode[0] & 1) | ((S.gpio_out[0] & 1) << 1) | ((S.gpio_mode[1] & 1) << 2) |
                               ((S.gpio_out[1] & 1) << 3));
    nvs_commit(h);
    nvs_close(h);
}

void settings_reset(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}

char *macros_get(void)
{
    nvs_handle_t h;
    size_t n = 0;
    char *out = NULL;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "macros", NULL, &n) == ESP_OK && n > 0) {
            out = malloc(n + 1);
            if (out && nvs_get_blob(h, "macros", out, &n) == ESP_OK) {
                out[n] = 0;
            } else {
                free(out);
                out = NULL;
            }
        }
        nvs_close(h);
    }
    return out ? out : strdup("[]");
}

bool macros_set(const char *json, size_t len)
{
    if (len > 2048) {
        return false;
    }
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_set_blob(h, "macros", json, len) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}
