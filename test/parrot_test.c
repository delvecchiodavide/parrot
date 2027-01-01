// Test on the computer: who gets an answer, how the voice changes, how the parrot looks.
// Usage: parrot_test speech.raw [out_dir]     speech.raw = one short sentence, 16 kHz mono s16le
#include "../main/chat.h"
#include "../main/ear.h"
#include "../main/scene.h"
#include "../main/voice.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
static void check(int ok, const char *what, float v) { printf("%s  %-52s %.2f\n", ok ? "OK  " : "FAIL", what, v); fails += !ok; }
static float white(void) { return rand() / (float)RAND_MAX * 2 - 1; }

static int16_t rec[CHAT_MAX_SAMPLES], speech[RATE * 20];
static int speech_n;
static float speech_gain;                       // brings the sample to 0 dB rms

enum { SPEECH, QUIET, FAN, HISS, CLAPS, KNOCKS, BLOW, HUM, CHATTER };
static float lp1, lp2;
static float noise(int kind, int i)
{
    float t = i / (float)RATE, n = white();
    lp1 += (n - lp1) * 0.06f; lp2 += (lp1 - lp2) * 0.25f;
    switch (kind) {
    case FAN: return n * 0.004f + lp2 * 0.03f;
    case HISS: return t > 2 ? n * 0.1f : n * 0.0005f;
    case CLAPS: { float k = fmodf(t, 0.9f); return n * 0.8f * expf(-k * 70) + n * 0.0005f; }
    case KNOCKS: { float k = fmodf(t, 0.7f); return 0.6f * sinf(6.283f * 180 * t) * expf(-k * 80) + n * 0.0005f; }
    case BLOW: return fmodf(t, 3) > 2 ? lp2 * 3 + n * 0.02f : n * 0.0005f;
    case CHATTER: return speech[(i + speech_n / 3) % speech_n] * speech_gain * 0.0018f + n * 0.0003f;     // -55 dB
    case HUM: return 0.05f * sinf(6.283f * 50 * t) + n * 0.0005f;
    default: return n * 0.0005f;
    }
}

typedef struct { int answers, first_len; float first_at, out_secs, out_peak; } result_t;
static float *s_out; static int s_out_n;        // optional recording of the answers

// background noise, with the sentence said once at "at" seconds, at "db" loudness
static result_t run(int kind, float db, float at, float secs, int voice)
{
    result_t r = {0, 0, -1, 0, 0};
    chat_init(rec);
    for (int i = 0; i < voice; i++) chat_change_voice();
    chat_mode_t was = chat_info().mode;
    int16_t mic[BLOCK], spk[BLOCK];
    float g = speech_gain * powf(10, db / 20);
    int talking = 0;
    lp1 = lp2 = 0; s_out_n = 0;
    for (int b = 0; b < secs * RATE / BLOCK; b++) {
        for (int i = 0; i < BLOCK; i++) {
            int k = b * BLOCK + i, j = k - (int)(at * RATE);
            float v = noise(kind, k) + (db > -90 && j >= 0 && j < speech_n ? speech[j] * g : 0);
            mic[i] = 32767 * (v > 1 ? 1 : v < -1 ? -1 : v);
        }
        bool sound = chat_step(mic, spk);
        chat_mode_t m = chat_info().mode;
        if (m == CHAT_THINK && was != CHAT_THINK) {
            if (!r.answers++) { r.first_len = ear_length(); r.first_at = b * BLOCK / (float)RATE; }
            talking = 1;
        }
        if (sound && talking) {
            r.out_secs += BLOCK / (float)RATE;
            for (int i = 0; i < BLOCK; i++) {
                float a = fabsf(spk[i] / 32768.0f);
                if (a > r.out_peak) r.out_peak = a;
                if (s_out) s_out[s_out_n++] = spk[i] / 32768.0f;
            }
        }
        was = m;
    }
    return r;
}

static float pitch_of(const float *x, int n)    // autocorrelation, 60 to 1000 Hz
{
    static float r[RATE / 60 + 1];
    float best = 0;
    for (int lag = RATE / 1000; lag <= RATE / 60; lag++) {
        float xy = 0, xx = 1e-9f, yy = 1e-9f;
        for (int i = lag; i < n; i++) { xy += x[i] * x[i - lag]; xx += x[i] * x[i]; yy += x[i - lag] * x[i - lag]; }
        r[lag] = xy / sqrtf(xx * yy);
        if (r[lag] > best) best = r[lag];
    }
    // the first strong peak: twice the period matches just as well, and is not the pitch
    for (int lag = RATE / 1000 + 1; lag < RATE / 60; lag++)
        if (r[lag] > 0.85f * best && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) {
            float d = r[lag - 1] - 2 * r[lag] + r[lag + 1];
            return RATE / (lag + (d < 0 ? 0.5f * (r[lag - 1] - r[lag + 1]) / d : 0));
        }
    return 0;
}

static void wav(const char *dir, const char *name, const float *x, int n)
{
    char path[600]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    for (int i = 0; i < n; i++) { int16_t v = 32767 * x[i]; fwrite(&v, 2, 1, f); }
    fclose(f);
}

static uint16_t fb[240 * 240], back[240 * 240];
static void rgb24(uint8_t *out, int stride)
{
    for (int y = 0; y < 240; y++) for (int x = 0; x < 240; x++) {
        uint16_t v = fb[y * 240 + x]; v = v << 8 | v >> 8;
        uint8_t *p = out + y * stride + x * 3;
        p[0] = (v >> 11) * 255 / 31; p[1] = (v >> 5 & 63) * 255 / 63; p[2] = (v & 31) * 255 / 31;
    }
}

#define COLS 4
#define ROWS 3
static uint8_t sheet[ROWS * 240 * COLS * 240 * 3];
static void shot(int n) { scene_render(fb); rgb24(sheet + (n / COLS * 240 * COLS * 240 + n % COLS * 240) * 3, COLS * 240 * 3); }
static void hold(float s, chat_info_t c, bool asleep) { for (float t = 0; t < s; t += 0.033f) scene_step(0.033f, c, asleep); }

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    speech_n = fread(speech, 2, RATE * 20, f); fclose(f);
    double e = 0; for (int i = 0; i < speech_n; i++) e += (double)speech[i] * speech[i];
    speech_gain = 1 / sqrt(e / speech_n);
    const char *dir = argc > 2 ? argv[2] : NULL;
    float secs = speech_n / (float)RATE;
    printf("sentence: %.2f s\n", secs);

    static const struct { int kind; float db; const char *name; int answers; } T[] = {
        {QUIET, -40, "voice in a quiet room", 1}, {QUIET, -46, "soft voice", 1}, {QUIET, -18, "shouting into the microphone", 1},
        {FAN, -28, "voice with a fan on", 1}, {HUM, -35, "voice with mains hum", 1}, {CHATTER, -28, "voice nearby, others chatting far away", 1},
        {CHATTER, -99, "only people far away: no answer", 0},
        {QUIET, -99, "silence: no answer", 0}, {FAN, -99, "fan: no answer", 0}, {HISS, -99, "sudden hiss: no answer", 0},
        {CLAPS, -99, "clapping: no answer", 0}, {KNOCKS, -99, "knocking: no answer", 0}, {BLOW, -99, "blowing: no answer", 0}};
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
        result_t r = run(T[i].kind, T[i].db, 2, 12, 0);
        check(r.answers == T[i].answers, T[i].name, r.answers);
        if (T[i].answers) {
            float len = r.first_len / (float)RATE;
            check(len > secs - 0.15f && len < secs + 0.75f, "    the whole sentence is kept (s)", len);
            check(r.out_peak > 0.4f && r.out_peak <= 0.99f, "    answer is loud enough, never clips", r.out_peak);
        }
    }

    // a steady vowel at 250 Hz: the pitch must move as designed, the duration must not
    static float y[RATE * 20];
    static int16_t vow[RATE * 2], tmp[RATE * 2];
    for (int i = 0; i < RATE * 2; i++) {
        float x = 0;
        for (int h = 1; h < 14; h++) x += sinf(6.28318f * 250 * h * i / RATE) / h;
        vow[i] = 6000 * x;
    }
    static const float want[VOICES] = {375, 462, 155, 250}, dur[VOICES] = {1 / 1.05f, 1 / 1.12f, 1 / 0.92f, 1};
    static const char *name[VOICES] = {"parrot", "mouse", "giant", "robot"};
    for (int k = 0; k < VOICES; k++) {
        memcpy(tmp, vow, sizeof tmp);
        voice_prepare(tmp, RATE * 2);
        voice_say(tmp, RATE * 2, k, false);
        int n = 0;
        while (voice_active() && n < RATE * 10) { int16_t o[BLOCK]; voice_render(o, BLOCK); for (int i = 0; i < BLOCK; i++) y[n++] = o[i] / 32768.0f; }
        char what[80];
        if (k != VOICE_ROBOT) {     // the robot is a buzz: no single pitch
            float p = 0; int m = 0;
            for (int at = RATE / 2; at + 1600 < RATE * 3 / 2; at += 800, m++) p += pitch_of(y + at, 1600);
            p /= m;
            snprintf(what, sizeof what, "%s: pitch of a 250 Hz vowel", name[k]);
            check(fabsf(p / want[k] - 1) < 0.06f, what, p);
        }
        snprintf(what, sizeof what, "%s: duration of a 2 s vowel", name[k]);
        check(fabsf(n / (float)RATE / (2 * dur[k]) - 1) < 0.06f, what, n / (float)RATE);
    }

    // after the answer nothing of the sentence is left in memory
    run(QUIET, -40, 2, 12, 0);
    long left = 0; for (int i = 0; i < CHAT_MAX_SAMPLES; i++) left += rec[i] != 0;
    check(left == 0, "the sentence is wiped after the answer", left);

    // non-stop talking: cut at 6 seconds
    { int n = speech_n; for (; speech_n + n < RATE * 20; speech_n += n) memcpy(speech + speech_n, speech, n * 2);
      result_t r = run(QUIET, -35, 1, 9, 0);
      check(r.answers == 1 && r.first_len <= CHAT_MAX_SAMPLES && r.first_len > 5.5f * RATE, "endless talking: cut at 6 s", r.first_len / (float)RATE);
      speech_n = n; }

    if (dir) {
        static float out[RATE * 20]; s_out = out;
        for (int k = 0; k < VOICES; k++) {
            run(QUIET, -40, 2, 12, k);
            char nm[40]; snprintf(nm, sizeof nm, "%s.raw", name[k]); wav(dir, nm, out, s_out_n);
        }
        s_out = NULL;
    }

    chat_info_t c = {CHAT_LISTEN, 0, 0, 0};
    scene_init(back);
    hold(1, c, 0); shot(0);
    c.mode = CHAT_HEAR; c.ear = 0.7f; hold(0.8f, c, 0); shot(1);
    c.mode = CHAT_THINK; c.ear = 0; hold(0.5f, c, 0); shot(2);
    c.mode = CHAT_TALK; c.beak = 1; hold(0.5f, c, 0); shot(3);
    c.beak = 0.4f; hold(0.3f, c, 0); shot(4);
    for (int k = 1; k < 4; k++) { c.voice = k; c.mode = CHAT_TALK; c.beak = 0.7f; hold(0.3f, c, 0); shot(3 + 2 * k); if (k < 3) { hold(4, c, 0); c.mode = CHAT_LISTEN; c.beak = 0; hold(1.1f, c, 0); shot(4 + 2 * k); } else hold(4, c, 0); }
    c.voice = 3; c.mode = CHAT_HEAR; c.beak = 0; c.ear = 1; hold(1, c, 0); shot(10);
    c.voice = 0; c.mode = CHAT_LISTEN; c.ear = 0; hold(6, c, 0); hold(5, c, 1); shot(11);
    if (dir) {
        char path[600]; snprintf(path, sizeof path, "%s/sheet.ppm", dir);
        f = fopen(path, "wb"); fprintf(f, "P6 %d %d 255\n", COLS * 240, ROWS * 240); fwrite(sheet, 1, sizeof sheet, f); fclose(f);
    }
    printf("%s\n", fails ? "TESTS FAILED" : "ALL TESTS PASSED");
    return fails != 0;
}
