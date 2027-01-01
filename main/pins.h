// Wiring of the SpotPear Ball 1.28" (board sp-esp32-s3-1.28-box).
#pragma once

#define PIN_LCD_SCLK   4
#define PIN_LCD_MOSI   2
#define PIN_LCD_CS     5
#define PIN_LCD_DC     47
#define PIN_LCD_RST    38
#define PIN_LCD_BL     42   // backlight, active low

#define PIN_I2S_MCLK   16
#define PIN_I2S_WS     45
#define PIN_I2S_BCLK   9
#define PIN_I2S_DIN    10   // from the codec to the ESP32 (microphone)
#define PIN_I2S_DOUT   8    // from the ESP32 to the codec (speaker)
#define PIN_AMP_EN     46   // speaker amplifier, active high

#define PIN_I2C_SDA    15
#define PIN_I2C_SCL    14
#define ES8311_ADDR    0x18

#define PIN_BOOT       0    // button, pressed = 0
#define PIN_POWER_HOLD 3    // high = stays on when running on battery
