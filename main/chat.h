// The conversation: listens, thinks for a moment, repeats, forgets. Plain C, no hardware.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CHAT_MAX_SAMPLES (6 * 16000)    // longest sentence: 6 seconds

typedef enum { CHAT_LISTEN, CHAT_HEAR, CHAT_THINK, CHAT_TALK } chat_mode_t;
typedef struct {
    chat_mode_t mode;
    int voice;
    float ear;          // loudness heard, 0..1
    float beak;         // loudness spoken, 0..1
} chat_info_t;

void chat_init(int16_t *rec);                           // CHAT_MAX_SAMPLES
void chat_change_voice(void);                           // next character, with its call
bool chat_step(const int16_t *mic, int16_t *speaker);   // one BLOCK each; false = stay silent
chat_info_t chat_info(void);
