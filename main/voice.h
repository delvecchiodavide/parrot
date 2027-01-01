// Turns a recorded sentence into a funny voice, and makes the calls of each character. Plain C.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { VOICE_PARROT, VOICE_MOUSE, VOICE_GIANT, VOICE_ROBOT, VOICES };

void voice_prepare(int16_t *rec, int n);                // evens out the volume, in place
void voice_say(const int16_t *rec, int n, int voice, bool call_after);
void voice_call(int voice);                             // squawk, squeak, grunt or beep
void voice_stop(void);                                  // fades out within a few hundredths of a second
bool voice_active(void);
float voice_render(int16_t *out, int n);                // returns the loudness, 0..1
