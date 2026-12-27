/* Pinscope Bridge firmware: shared declarations.
 *
 * Board v0.2 (ESP32-C3-WROOM-02):
 *   IO4  TX to the target (through U6 and R6)     IO5  RX from the target (U7, R7)
 *   IO3  PWR output for a relay or MOSFET (U8)    IO6  RST, high pulls the target's reset low (Q1)
 *   IO7  BOOT, high pulls the target's boot pin low (Q2)
 *   IO10 WS2812 status LED                        IO9  button (BOOT of the bridge itself)
 *   IO0, IO1  spare GPIO on J3                    IO20/21 UART0 on test pads: our own log
 *   IO18/19 USB: the target's serial port, for a computer
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PIN_TX    4
#define PIN_RX    5
#define PIN_PWR   3
#define PIN_RST   6
#define PIN_BOOT  7
#define PIN_LED   10
#define PIN_BTN   9
#define PIN_GPIO0 0
#define PIN_GPIO1 1

#define BRIDGE_PRODUCT "Pinscope Bridge"

#include "sdkconfig.h"
#include "driver/gpio.h"

#if CONFIG_BRIDGE_DEVKIT
/* Build for a plain ESP32-C3 board (XIAO ESP32C3 and others): no transistors, RST and
 * BOOT go straight to the target as open drain, low = active. No WS2812 needed. */
#define BRIDGE_BOARD   "ESP32-C3 board"
#define LINE_MODE      GPIO_MODE_OUTPUT_OD
#define LINE_SET(pin, active) gpio_set_level((pin), (active) ? 0 : 1)
#else
#define BRIDGE_BOARD   "v0.2"
#define LINE_MODE      GPIO_MODE_OUTPUT
/* Q1/Q2: a high gate pulls the target's line low. */
#define LINE_SET(pin, active) gpio_set_level((pin), (active) ? 1 : 0)
#endif

/* With the log on USB (debug build) the USB port is not the target's serial port. */
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#define BRIDGE_USB_SERIAL 0
#else
#define BRIDGE_USB_SERIAL 1
#endif

/* ---------------- settings (NVS) ---------------- */

enum { LE_NONE = 0, LE_LF, LE_CR, LE_CRLF };
enum { PWR_BOOT_OFF = 0, PWR_BOOT_ON, PWR_BOOT_LAST };
enum { GPIO_MODE_IN = 0, GPIO_MODE_OUT };

typedef struct {
    char ssid[33];
    char pass[65];
    char key[96];        /* Pinscope project key */
    char name[33];       /* device name */
    char pin[17];        /* control PIN, empty = none */

    uint32_t baud;
    uint8_t data_bits;   /* 5..8 */
    uint8_t parity;      /* 0 none, 1 even, 2 odd */
    uint8_t stop_bits;   /* 1 or 2 */
    uint8_t line_end;    /* LE_*: suggestion for the page */

    bool pwr_active_high;
    uint8_t pwr_boot;    /* PWR_BOOT_* */
    uint8_t kind;        /* what is connected, for the page: 0 not said, 1 Linux, 2 3.3 V MCU, 3 Arduino, 4 ESP, 5 RS-232/485, 6 other */
    bool rst_wired;      /* the page shows reset only when RST goes somewhere */
    bool pwr_wired;      /* and power only with a relay or MOSFET on PWR */
    bool pwr_last;       /* power state, kept for PWR_BOOT_LAST */
    uint16_t rst_ms;     /* reset pulse */
    uint16_t cycle_ms;   /* power cycle: time off */

    bool usb_mirror;     /* target serial also on USB */
    bool forward;        /* target lines to Pinscope logs */
    uint8_t brightness;  /* LED, 0..100 */

    uint8_t gpio_mode[2];
    uint8_t gpio_out[2];
} settings_t;

extern settings_t S;

void settings_load(void);
void settings_save(void);
void settings_reset(void); /* erase everything, keep nothing */
/* Macros are stored as the page sends them (a JSON array), up to 2 KB. */
char *macros_get(void); /* malloc'd, caller frees */
bool macros_set(const char *json, size_t len);

/* ---------------- target ---------------- */

typedef struct {
    uint64_t rx_bytes, tx_bytes, lines;
    uint32_t rx_rate;        /* bytes/s over the last second */
    int64_t last_rx_us;      /* esp_timer time of the last byte, 0 = never */
    bool power, holding_reset;
    bool detecting;
    bool loose;          /* RX only picks up mains hum: nothing is connected to it */
    uint32_t forwarded_drop; /* bytes not forwarded to Pinscope (rate limit) */
} target_stats_t;

void target_init(void);
void target_stats(target_stats_t *out);
void target_apply_uart(void);   /* after a settings change */
void target_apply_power_level(void);
size_t target_send(const uint8_t *data, size_t len, const char *who);
void target_power(bool on, const char *who);
void target_power_cycle(const char *who);
void target_reset(const char *who);
void target_bootloader(const char *who);
void target_hold_reset(bool hold, const char *who);
bool target_detect_baud(bool with_reset, const char *who); /* starts it; false if busy */
void target_gpio_apply(void);
int target_gpio_level(int i);

/* Output history: records of [u32 uptime ms][u16 len | 0x8000 if sent by us][bytes].
 * Copies the whole history into a malloc'd buffer. */
uint8_t *history_copy(size_t *len);

/* ---------------- network ---------------- */

typedef struct {
    bool sta_connected;
    bool ap_on;
    int rssi;
    char ip[16];
    char ap_ssid[33];
    char host[40]; /* mDNS name, without .local */
    uint8_t last_reason; /* why the last connection attempt failed (wifi_err_reason_t), 0 = none */
    bool trying;         /* joining a network just entered in the setup wizard */
} net_status_t;

void net_init(void);
void net_status(net_status_t *out);
void net_ap_start(int minutes); /* the setup hotspot; 0 = until a restart */
char *net_scan_json(void);      /* malloc'd JSON array */
void net_restart_soon(int ms);
/* Join the network in S without a restart, keeping the hotspot up so the page can show
 * the new address; the bridge restarts by itself when the hotspot times out. */
void net_try_sta(bool keep_hotspot);
void net_pinscope_start(void);
bool net_pinscope_started(void);

/* ---------------- setup over USB (usbsetup.c) ---------------- */

/* A line from the computer that starts with ESC "PSB:" is for the bridge, not the target:
 * {"cmd":"hello|scan|status|setup|restart", ...}. Answers go back the same way. */
#define USB_CMD_PREFIX "\x1bPSB:"
void usb_command(const char *json);
void usb_write(const void *data, size_t len, bool all);

/* ---------------- web ---------------- */

void web_start(void);
/* Thread-safe: sent to every open page. */
void web_push_serial(const uint8_t *records, size_t len);
void web_push_json(const char *json);
void web_event(const char *what, const char *who); /* also logged and forwarded */
char *web_events_json(void);

/* ---------------- LED and button ---------------- */

void led_init(void);
