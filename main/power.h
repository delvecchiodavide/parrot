#pragma once
#include <stdbool.h>
void power_init(void);          // call this first: keeps the Ball on when running on battery
bool power_on_computer(void);   // true if USB is connected to a computer
void power_off(void);           // does not return; the Boot button turns it back on
