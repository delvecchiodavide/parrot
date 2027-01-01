// Minimal driver for the round GC9A01 panel.
#include "lcd.h"
#include "pins.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SIZE   240
#define CHUNK  30                       // rows per transfer
#define CHUNKS (SIZE / CHUNK)

static spi_device_handle_t s_spi;
static spi_transaction_t s_tr[CHUNKS];
static int s_pending;

// Power-up sequence: {command, data count, data...}. The values of the undocumented
// registers come from Espressif's GC9A01 driver (esp-bsp, Apache-2.0).
static const uint8_t k_init[] = {
    0xFE, 0, 0xEF, 0, 0xEB, 1, 0x14,
    0x84, 1, 0x60, 0x85, 1, 0xFF, 0x86, 1, 0xFF, 0x87, 1, 0xFF, 0x8E, 1, 0xFF, 0x8F, 1, 0xFF,
    0x88, 1, 0x0A, 0x89, 1, 0x23, 0x8A, 1, 0x00, 0x8B, 1, 0x80, 0x8C, 1, 0x01, 0x8D, 1, 0x03,
    0x90, 4, 0x08, 0x08, 0x08, 0x08, 0xFF, 3, 0x60, 0x01, 0x04,
    0xC3, 1, 0x1F, 0xC4, 1, 0x1F, 0xC9, 1, 0x30, 0xBE, 1, 0x11,
    0xE1, 2, 0x10, 0x0E, 0xDF, 3, 0x21, 0x0C, 0x02,
    0xF0, 6, 0x45, 0x09, 0x08, 0x08, 0x26, 0x2A, 0xF1, 6, 0x43, 0x70, 0x72, 0x36, 0x37, 0x6F,
    0xF2, 6, 0x45, 0x09, 0x08, 0x08, 0x26, 0x2A, 0xF3, 6, 0x43, 0x70, 0x72, 0x36, 0x37, 0x6F,
    0xED, 2, 0x1B, 0x0B, 0xAE, 1, 0x77, 0xCD, 1, 0x63,
    0x70, 9, 0x07, 0x07, 0x04, 0x0E, 0x0F, 0x09, 0x07, 0x08, 0x03, 0xE8, 1, 0x34,
    0x60, 8, 0x38, 0x0B, 0x6D, 0x6D, 0x39, 0xF0, 0x6D, 0x6D,
    0x61, 8, 0x38, 0xF4, 0x6D, 0x6D, 0x38, 0xF7, 0x6D, 0x6D,
    0x62, 12, 0x18, 0x0D, 0x71, 0xED, 0x70, 0x70, 0x18, 0x0F, 0x71, 0xEF, 0x70, 0x70,
    0x63, 12, 0x18, 0x11, 0x71, 0xF1, 0x70, 0x70, 0x18, 0x13, 0x71, 0xF3, 0x70, 0x70,
    0x64, 7, 0x28, 0x29, 0xF1, 0x01, 0xF1, 0x00, 0x07,
    0x66, 10, 0x3C, 0x00, 0xCD, 0x67, 0x45, 0x45, 0x10, 0x00, 0x00, 0x00,
    0x67, 10, 0x00, 0x3C, 0x00, 0x00, 0x00, 0x01, 0x54, 0x10, 0x32, 0x98,
    0x74, 7, 0x10, 0x45, 0x80, 0x00, 0x00, 0x4E, 0x00,
    0x98, 2, 0x3E, 0x07, 0x99, 2, 0x3E, 0x07,
    0x36, 1, 0x48,      // orientation, BGR order
    0x3A, 1, 0x55,      // 16 bits per pixel
    0x21, 0,            // inverted colors, as this panel requires
};

static void IRAM_ATTR set_dc(spi_transaction_t *t) { gpio_set_level(PIN_LCD_DC, (int)t->user); }

static void tx(int dc, const uint8_t *data, int n)
{
    while (n > 0) {             // in groups of 4 bytes, copied into the transaction
        int k = n > 4 ? 4 : n;
        // a new one each time: the driver overwrites rxlength in a used one
        spi_transaction_t t = {.length = k * 8, .user = (void *)dc, .flags = SPI_TRANS_USE_TXDATA};
        for (int i = 0; i < k; i++) t.tx_data[i] = data[i];
        ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
        data += k; n -= k;
    }
}
static void cmd(uint8_t c, const uint8_t *data, int n) { tx(0, &c, 1); tx(1, data, n); }

void lcd_backlight(int percent)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 * percent / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void lcd_init(void)
{
    ledc_timer_config_t tc = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
                              .timer_num = LEDC_TIMER_0, .freq_hz = 20000, .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&tc));
    ledc_channel_config_t cc = {.gpio_num = PIN_LCD_BL, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
                                .timer_sel = LEDC_TIMER_0, .duty = 0, .flags.output_invert = 1};
    ESP_ERROR_CHECK(ledc_channel_config(&cc));

    gpio_config_t io = {.pin_bit_mask = 1ULL << PIN_LCD_DC | 1ULL << PIN_LCD_RST, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&io));

    spi_bus_config_t bus = {.sclk_io_num = PIN_LCD_SCLK, .mosi_io_num = PIN_LCD_MOSI, .miso_io_num = -1,
                            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = SIZE * CHUNK * 2};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev = {.clock_speed_hz = 40 * 1000 * 1000, .mode = 0, .spics_io_num = PIN_LCD_CS,
                                         .queue_size = CHUNKS, .pre_cb = set_dc};
    ESP_ERROR_CHECK(spi_bus_add_device(SPI3_HOST, &dev, &s_spi));

    gpio_set_level(PIN_LCD_RST, 0); vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_LCD_RST, 1); vTaskDelay(pdMS_TO_TICKS(120));
    for (size_t i = 0; i < sizeof k_init; i += 2 + k_init[i + 1]) cmd(k_init[i], &k_init[i + 2], k_init[i + 1]);
    cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(120));   // leave sleep mode
    cmd(0x29, NULL, 0); vTaskDelay(pdMS_TO_TICKS(20));    // display on
}

void lcd_wait(void)
{
    for (spi_transaction_t *t; s_pending; s_pending--)
        ESP_ERROR_CHECK(spi_device_get_trans_result(s_spi, &t, portMAX_DELAY));
}

void lcd_send(const uint16_t *fb)
{
    static const uint8_t range[4] = {0, 0, 0, SIZE - 1};
    lcd_wait();
    cmd(0x2A, range, 4);
    cmd(0x2B, range, 4);
    cmd(0x2C, NULL, 0);
    for (int i = 0; i < CHUNKS; i++) {
        s_tr[i] = (spi_transaction_t){.length = SIZE * CHUNK * 16, .user = (void *)1, .tx_buffer = fb + i * SIZE * CHUNK};
        ESP_ERROR_CHECK(spi_device_queue_trans(s_spi, &s_tr[i], portMAX_DELAY));
        s_pending++;
    }
}

void lcd_off(void)
{
    lcd_wait();
    lcd_backlight(0);
    cmd(0x28, NULL, 0);
    cmd(0x10, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
}
