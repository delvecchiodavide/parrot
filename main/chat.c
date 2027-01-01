#include "chat.h"
#include "ear.h"
#include "voice.h"
#include <string.h>

#define THINK 22        // blocks before answering (0.35 s)
#define DEAF  22        // blocks after speaking, so that it does not hear itself
#define LEAD  4         // blocks between writing the sound and hearing it: keeps the beak in time

static int16_t *s_rec;
static int s_wait, s_deaf, s_count;
static chat_info_t s_info;
static float s_beak[LEAD];

void chat_init(int16_t *rec)
{
    s_rec = rec;
    memset(rec, 0, CHAT_MAX_SAMPLES * sizeof *rec);
    memset(&s_info, 0, sizeof s_info);
    memset(s_beak, 0, sizeof s_beak);
    s_wait = s_count = 0;
    s_deaf = 30;        // half a second for the microphone to settle
    ear_init(rec, CHAT_MAX_SAMPLES);
}

chat_info_t chat_info(void) { return s_info; }

static void forget(void)
{
    voice_stop();
    ear_reset();        // wipes the sentence from memory
    s_deaf = DEAF;
}

void chat_change_voice(void)
{
    forget();
    s_info.voice = (s_info.voice + 1) % VOICES;
    s_info.mode = CHAT_TALK;
    s_info.ear = 0;
    voice_call(s_info.voice);
}

bool chat_step(const int16_t *mic, int16_t *speaker)
{
    float beak = 0;
    bool sound = false;
    switch (s_info.mode) {
    case CHAT_LISTEN:
    case CHAT_HEAR:
        if (s_deaf > 0) { s_deaf--; break; }
        switch (ear_feed(mic)) {
        case EAR_IDLE: s_info.mode = CHAT_LISTEN; s_info.ear = 0; break;
        case EAR_HEARING: {
            ear_info_t e = ear_info();
            float v = (e.level_db - e.floor_db) / 40;
            s_info.mode = CHAT_HEAR;
            s_info.ear = v < 0 ? 0 : v > 1 ? 1 : v;
            break;
        }
        case EAR_DONE: s_info.mode = CHAT_THINK; s_info.ear = 0; s_wait = THINK; break;
        }
        break;
    case CHAT_THINK:
        if (s_wait == THINK) voice_prepare(s_rec, ear_length());
        if (--s_wait <= 0) {
            voice_say(s_rec, ear_length(), s_info.voice, ++s_count % 3 == 0);
            s_info.mode = CHAT_TALK;
        }
        break;
    case CHAT_TALK:
        beak = voice_render(speaker, BLOCK);
        sound = true;
        if (!voice_active()) { forget(); s_info.mode = CHAT_LISTEN; }
        break;
    }
    s_info.beak = s_beak[0];
    memmove(s_beak, s_beak + 1, (LEAD - 1) * sizeof(float));
    s_beak[LEAD - 1] = beak;
    return sound;
}
