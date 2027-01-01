// The parrot: animation and drawing. Plain C, no hardware.
#pragma once
#include "chat.h"
#include <stdbool.h>
#include <stdint.h>

#define SCENE_W 240
#define SCENE_H 240
#define SCENE_BACK_BYTES (SCENE_W * SCENE_H * 2)

void scene_init(uint16_t *back);                            // buffer of SCENE_BACK_BYTES
void scene_step(float dt, chat_info_t chat, bool asleep);
void scene_render(uint16_t *fb);                            // RGB565 big-endian, 240x240
