#include "power.h"
#include "pins.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "driver/usb_serial_jtag.h"
#include "esp_sleep.h"

void power_init(void)
{
    rtc_gpio_init(PIN_POWER_HOLD);
    rtc_gpio_set_direction(PIN_POWER_HOLD, RTC_GPIO_MODE_OUTPUT_ONLY);
    rtc_gpio_set_level(PIN_POWER_HOLD, 1);
    rtc_gpio_hold_dis(PIN_POWER_HOLD);

    gpio_deep_sleep_hold_dis();
    gpio_hold_dis(PIN_LCD_BL);
    gpio_hold_dis(PIN_AMP_EN);

    rtc_gpio_deinit(PIN_BOOT);      // after a wake-up it becomes a normal pin again
    gpio_config_t io = {.pin_bit_mask = 1ULL << PIN_BOOT, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
}

bool power_on_computer(void) { return usb_serial_jtag_is_connected(); }

void power_off(void)
{
    // backlight and amplifier stay off during sleep too
    gpio_reset_pin(PIN_LCD_BL);
    gpio_set_level(PIN_LCD_BL, 1);
    gpio_set_direction(PIN_LCD_BL, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_LCD_BL, 1);
    gpio_hold_en(PIN_LCD_BL);
    gpio_set_level(PIN_AMP_EN, 0);
    gpio_hold_en(PIN_AMP_EN);
    gpio_deep_sleep_hold_en();

    rtc_gpio_pullup_en(PIN_BOOT);
    rtc_gpio_pulldown_dis(PIN_BOOT);
    esp_sleep_enable_ext0_wakeup(PIN_BOOT, 0);

    rtc_gpio_set_level(PIN_POWER_HOLD, 0);   // on battery, the Ball turns off here
    rtc_gpio_hold_en(PIN_POWER_HOLD);
    esp_deep_sleep_start();
}
