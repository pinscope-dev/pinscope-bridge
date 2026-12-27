/* Status LED (WS2812 on IO10) and the button (IO9).
 *
 * LED:  green, steady     everything works
 *       white, breathing  connecting, wait (Wi-Fi, then Pinscope)
 *       blue, breathing   waiting for you: the setup hotspot is open
 * Green means only "it works". No other colours and no flashes. Pure colours and an even
 * white on purpose: an uneven mix changes its hue while it dims.
 *
 * Button: short press   reset the target
 *         hold 1.5 s    open the setup hotspot for 15 minutes (LED turns blue at once and stays)
 *         hold 10 s     erase all settings and restart (LED blinks red from 7 s as a warning)
 */
#include <math.h>

#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

#include "bridge.h"
#include "pinscope.h"

static led_strip_handle_t strip;

static void show(float r, float g, float b, float level)
{
    float k = level * S.brightness / 100.0f;
    led_strip_set_pixel(strip, 0, (uint32_t)(r * k), (uint32_t)(g * k), (uint32_t)(b * k));
    led_strip_refresh(strip);
}

typedef struct {
    float r, g, b, steady, peak;
} colour_t;

static const colour_t GREEN = { 0, 255, 0, 0.45f, 0.8f };
static const colour_t WHITE = { 255, 255, 255, 0.4f, 0.5f };
static const colour_t BLUE = { 0, 0, 255, 0.8f, 1.0f };

/* One step (every 20 ms) towards the wanted light, never a jump: another colour first fades
 * this one out, breathing starts from dark, steady is reached from wherever the breath is. */
static void glow(const colour_t *want, bool breathing, int64_t t)
{
    static const colour_t *now = &WHITE;
    static bool was_breathing;
    static float level;
    static int64_t since;

    if (want != now && level < 0.02f) {
        now = want;
        was_breathing = false;
    }
    float target;
    if (want != now) {
        target = 0;
    } else if (!breathing) {
        was_breathing = false;
        target = now->steady;
    } else if (!was_breathing && level >= 0.02f) {
        target = 0; /* from steady: down first, then the first breath */
    } else {
        if (!was_breathing) {
            was_breathing = true;
            since = t;
        }
        /* Squared, down to dark: the eye hardly sees a dip to a quarter. */
        float wave = 0.5f - 0.5f * cosf((t - since) % 3000000 / 3000000.0f * 2 * (float)M_PI);
        target = now->peak * wave * wave;
    }
    float step = target - level;
    const float most = 0.03f;
    level += step > most ? most : step < -most ? -most : step;
    show(now->r, now->g, now->b, level);
}

static void led_task(void *arg)
{
    int64_t pressed_at = 0;
    bool pressed = false, opened = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        int64_t t = esp_timer_get_time();
        /* Button */
        bool down = gpio_get_level(PIN_BTN) == 0;
        if (down && !pressed) {
            pressed = true;
            opened = false;
            pressed_at = t;
        } else if (!down && pressed) {
            pressed = false;
            int64_t held = t - pressed_at;
            if (held >= 10000000) {
                settings_reset();
                net_restart_soon(200);
            } else if (held > 30000 && !opened) {
                target_reset("button");
            }
        }
        if (pressed && t - pressed_at >= 1500000) { /* a short press leaves the light alone */
            int64_t held = t - pressed_at;
            if (held >= 10000000) {
                show(255, 0, 0, (t / 100000) % 2 ? 1 : 0.2f);
            } else if (held >= 7000000) {
                show(255, 0, 0, (t / 400000) % 2 ? 1 : 0); /* let go now, or everything is erased */
            } else {
                if (!opened) {
                    opened = true;
                    net_ap_start(15);
                }
                glow(&BLUE, false, t);
            }
            continue;
        }

        net_status_t n;
        net_status(&n);
        bool ready = n.sta_connected && (!S.key[0] || pinscope_state() == PINSCOPE_ONLINE);
        if (!S.ssid[0] || n.ap_on) {
            glow(&BLUE, true, t);
        } else {
            glow(ready ? &GREEN : &WHITE, !ready, t);
        }
    }
}

void led_init(void)
{
    led_strip_config_t sc = {
        .strip_gpio_num = PIN_LED,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    led_strip_rmt_config_t rc = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
    };
    if (led_strip_new_rmt_device(&sc, &rc, &strip) == ESP_OK) {
        led_strip_clear(strip);
    }
    gpio_config_t b = { .pin_bit_mask = 1ULL << PIN_BTN, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&b);
    xTaskCreate(led_task, "led", 3072, NULL, 4, NULL);
}
