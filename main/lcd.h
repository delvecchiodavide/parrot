#pragma once
#include <stdint.h>
void lcd_init(void);
void lcd_backlight(int percent);
void lcd_wait(void);                    // waits for the current transfer to finish
void lcd_send(const uint16_t *fb);      // sends 240x240 in the background (internal DMA RAM)
void lcd_off(void);
