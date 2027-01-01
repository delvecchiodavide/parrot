// Microphone and speaker: ES8311 codec + I2S in both directions.
#include "audio.h"
#include "ear.h"
#include "pins.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "audio";
static i2s_chan_handle_t s_rx, s_tx;
static atomic_bool s_change;
static chat_info_t s_info;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

#define VOLUME 0xB2     // 0xBF = full, each step is half a decibel
#define PREFILL 3       // silent blocks queued first, so that the sound never breaks up
#define DRAIN   10      // silent blocks before the amplifier goes off

// {register, value}: 16 kHz, 256x external clock, 16-bit I2S, codec as slave.
// Register meanings from Espressif's ES8311 driver (esp-bsp, Apache-2.0).
static const uint8_t k_codec[][2] = {
    {0x00, 0x00}, {0x00, 0x80},                              // end of reset, start
    {0x01, 0x3F}, {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10},  // clocks and dividers
    {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},
    {0x09, 0x0C}, {0x0A, 0x0C},                              // 16 bit
    {0x0D, 0x01}, {0x0E, 0x02},                              // powers up the analog section and ADC
    {0x14, 0x1A}, {0x16, 0x04}, {0x17, 0xBF},                // microphone, +24 dB: a voice at arm's length
    {0x1C, 0x6A},                                            // no equalizer, removes the DC offset
    {0x12, 0x00}, {0x13, 0x10}, {0x37, 0x08}, {0x31, 0x00},  // powers up the DAC and output, unmuted
    {0x32, VOLUME},
};

static esp_err_t codec_init(void)
{
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t dev;
    i2c_master_bus_config_t bc = {.i2c_port = I2C_NUM_0, .sda_io_num = PIN_I2C_SDA, .scl_io_num = PIN_I2C_SCL,
                                  .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true};
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bc, &bus), TAG, "I2C bus");
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = ES8311_ADDR, .scl_speed_hz = 100000};
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &dc, &dev), TAG, "I2C device");

    const uint8_t reset[2] = {0x00, 0x1F};
    ESP_RETURN_ON_ERROR(i2c_master_transmit(dev, reset, 2, 100), TAG, "codec not responding");
    vTaskDelay(pdMS_TO_TICKS(20));
    for (size_t i = 0; i < sizeof k_codec / sizeof k_codec[0]; i++)
        ESP_RETURN_ON_ERROR(i2c_master_transmit(dev, k_codec[i], 2, 100), TAG, "register %02x", k_codec[i][0]);
    return ESP_OK;
}

static void play(const int16_t *mono)       // NULL = silence
{
    static int16_t out[BLOCK * 2];
    for (int i = 0; i < BLOCK; i++) out[2 * i] = out[2 * i + 1] = mono ? mono[i] : 0;
    size_t done;
    i2s_channel_write(s_tx, out, sizeof out, &done, pdMS_TO_TICKS(100));
}

// One block in, one block out: the microphone sets the pace.
static void audio_task(void *arg)
{
    (void)arg;
    static int16_t raw[BLOCK * 2], mic[BLOCK], spk[BLOCK];      // raw: left, right, left...
    int amp = 0;        // blocks left before switching the amplifier off
    for (;;) {
        size_t got = 0;
        if (i2s_channel_read(s_rx, raw, sizeof raw, &got, pdMS_TO_TICKS(500)) != ESP_OK || got != sizeof raw) continue;
        for (int i = 0; i < BLOCK; i++) mic[i] = raw[2 * i];
        if (atomic_exchange(&s_change, false)) chat_change_voice();
#if TRACE
        int64_t t0 = esp_timer_get_time();
#endif
        bool sound = chat_step(mic, spk);
        chat_info_t now = chat_info();
#if TRACE
        static int64_t worst; static int count; static chat_mode_t was;
        int64_t us = esp_timer_get_time() - t0;
        if (us > worst) worst = us;
        ear_info_t e = ear_info();
        if (now.mode != was) printf("MODE %d->%d length %d ms\n", was, now.mode, ear_length() * 1000 / RATE);
        was = now.mode;
        if (++count % 4 == 0 && now.mode <= CHAT_HEAR) printf("T %.1f floor %.1f tonal %.2f\n", e.level_db, e.floor_db, e.tonal);
        if (count % 125 == 0) { printf("STEP worst %lld us\n", worst); worst = 0; }
#endif
        if (sound) {
            if (!amp) {
                gpio_set_level(PIN_AMP_EN, 1);
                for (int i = 0; i < PREFILL; i++) play(NULL);
            }
            amp = DRAIN;
            play(spk);
        } else if (amp) {
            play(NULL);
            if (--amp == 0) gpio_set_level(PIN_AMP_EN, 0);
        }
        portENTER_CRITICAL(&s_mux);
        s_info = now;
        portEXIT_CRITICAL(&s_mux);
    }
}

void audio_change_voice(void) { s_change = true; }

chat_info_t audio_info(void)
{
    portENTER_CRITICAL(&s_mux);
    chat_info_t r = s_info;
    portEXIT_CRITICAL(&s_mux);
    return r;
}

esp_err_t audio_start(void)
{
    gpio_config_t amp = {.pin_bit_mask = 1ULL << PIN_AMP_EN, .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&amp), TAG, "amplifier");
    gpio_set_level(PIN_AMP_EN, 0);

    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 8;
    cc.auto_clear = true;       // outputs silence when nothing is playing
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, &s_tx, &s_rx), TAG, "I2S channel");
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),       // MCLK = 256 x 16 kHz
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = PIN_I2S_MCLK, .bclk = PIN_I2S_BCLK, .ws = PIN_I2S_WS, .dout = PIN_I2S_DOUT, .din = PIN_I2S_DIN},
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &sc), TAG, "I2S output");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &sc), TAG, "I2S input");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "I2S start");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "I2S start");   // the codec needs the clock already running
    ESP_RETURN_ON_ERROR(codec_init(), TAG, "codec");

    int16_t *rec = heap_caps_malloc(CHAT_MAX_SAMPLES * sizeof *rec, MALLOC_CAP_SPIRAM);
    if (!rec) return ESP_ERR_NO_MEM;
    chat_init(rec);
    return xTaskCreatePinnedToCore(audio_task, "audio", 6144, NULL, 10, NULL, 0) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
