// Silly parrot - firmware written from scratch for the SpotPear Ball.
// It repeats what it hears in a funny voice. No Wi-Fi, no Bluetooth, no stored data:
// one sentence at a time (6 seconds at most) stays in RAM, and is wiped after being repeated.
#include "audio.h"
#include "lcd.h"
#include "pins.h"
#include "power.h"
#include "scene.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define FRAME_MS    33
#define BRIGHT      80
#define DIM         12
#define SLEEP_AFTER 60.0f       // seconds without voices or button presses
#define OFF_AFTER   300.0f
#define HOLD_OFF    2.0f        // button held this long: switches off

static const char *TAG = "parrot";

static void show_task(void *arg)
{
    (void)arg;
    uint16_t *back = heap_caps_malloc(SCENE_BACK_BYTES, MALLOC_CAP_SPIRAM), *fb[2];
    for (int i = 0; i < 2; i++) fb[i] = heap_caps_malloc(SCENE_W * SCENE_H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!back || !fb[0] || !fb[1]) { ESP_LOGE(TAG, "out of memory"); abort(); }

    scene_init(back);
    lcd_init();

    int cur = 0, bright = -1, frames = 0;
    int64_t last = esp_timer_get_time(), last_log = last, draw_us = 0;
    float idle = 0, held = 0;
    bool armed = false;         // the press that switched it on does not count
    TickType_t wake = xTaskGetTickCount();

    for (;;) {
        int64_t now = esp_timer_get_time();
        float dt = (now - last) / 1e6f;
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        chat_info_t chat = audio_info();
        bool down = gpio_get_level(PIN_BOOT) == 0;
        if (!down) armed = true;
        if (!armed) down = false;
        if (down && held == 0) { audio_change_voice(); ESP_LOGI(TAG, "button"); }
        held = down ? held + dt + 1e-6f : 0;
        idle = down || chat.mode != CHAT_LISTEN ? 0 : idle + dt;

        scene_step(dt, chat, idle > SLEEP_AFTER);
        scene_render(fb[cur]);
        draw_us += esp_timer_get_time() - now;
        lcd_send(fb[cur]);
        cur ^= 1;
        frames++;

        int want = idle > SLEEP_AFTER + 3 ? DIM : BRIGHT;
        if (want != bright) lcd_backlight(bright = want);      // after the first frame: no white flash
        bool off = held >= HOLD_OFF;
        if (off || (idle > OFF_AFTER && !power_on_computer())) {
            lcd_off();
            while (gpio_get_level(PIN_BOOT) == 0) vTaskDelay(pdMS_TO_TICKS(20));    // or the button would wake it up
            vTaskDelay(pdMS_TO_TICKS(100));
            power_off();
        }

        if (TRACE && now - last_log >= 2000000) {     // test builds only
            ESP_LOGI(TAG, "mode=%d voice=%d fps=%.0f draw=%.1fms free=%u", chat.mode, chat.voice, frames * 1e6 / (now - last_log),
                     draw_us / 1000.0 / frames, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            last_log = now; frames = 0; draw_us = 0;
        }
        if (!xTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS))) { vTaskDelay(1); wake = xTaskGetTickCount(); }
    }
}

void app_main(void)
{
    power_init();
    esp_err_t err = audio_start();
    if (err != ESP_OK) ESP_LOGE(TAG, "audio unavailable: %s", esp_err_to_name(err));   // the parrot still shows
    xTaskCreatePinnedToCore(show_task, "show", 8192, NULL, 5, NULL, 1);
}
