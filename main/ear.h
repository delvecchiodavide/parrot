// Notices when somebody speaks and keeps that one sentence in memory. Plain C, no hardware.
#pragma once
#include <stdint.h>

#define RATE  16000
#define BLOCK 256               // samples per call (16 ms)

// Levels in dB, 0 = maximum. Calibrated on the Ball on 2027-01-01: quiet room about -66,
// people chatting further away -60 to -50, a voice nearby -45 to -12.
#define EAR_MIN_DB   (-50.0f)   // never reacts below this
#define EAR_START_DB 12.0f      // above the background noise: somebody is speaking
#define EAR_STOP_DB  7.0f       // below this, above the background: silence
#define EAR_BELOW_DB 18.0f      // or this much below the voice itself: others talking far away
#define EAR_PAUSE    50         // blocks of silence that end the sentence (0.8 s)

typedef enum { EAR_IDLE, EAR_HEARING, EAR_DONE } ear_event_t;
typedef struct { float level_db, floor_db, tonal; } ear_info_t;

void ear_init(int16_t *rec, int capacity);      // where the sentence is kept
void ear_reset(void);                           // forgets the sentence, listens again
ear_event_t ear_feed(const int16_t *mic);       // BLOCK samples; after EAR_DONE call ear_reset
int ear_length(void);                           // samples of the sentence
ear_info_t ear_info(void);
