#pragma once
#include "chat.h"
#include "esp_err.h"
esp_err_t audio_start(void);        // microphone and speaker, in their own task
chat_info_t audio_info(void);       // what the parrot is doing right now
void audio_change_voice(void);
