#include "voice.h"
#include "ear.h"
#include <math.h>
#include <string.h>

// pitch moves the whole voice up or down, speed is how fast the words come out.
static const struct { float pitch, speed, wobble; } k_voice[VOICES] = {
    [VOICE_PARROT] = {1.50f, 1.05f, 0.045f},
    [VOICE_MOUSE]  = {1.85f, 1.12f, 0.00f},
    [VOICE_GIANT]  = {0.62f, 0.92f, 0.00f},
    [VOICE_ROBOT]  = {1.00f, 1.00f, 0.00f},
};
// call: pitch at the start, middle and end, duration, rasp
static const struct { float f0, f1, f2, secs, rasp; } k_call[VOICES] = {
    [VOICE_PARROT] = {750, 1500, 820, 0.34f, 0.65f},
    [VOICE_MOUSE]  = {1700, 2500, 2100, 0.16f, 0.0f},
    [VOICE_GIANT]  = {210, 260, 150, 0.45f, 0.45f},
    [VOICE_ROBOT]  = {520, 780, 1040, 0.36f, 0.0f},
};

#define HOP    256
#define SEEK   200              // how far to look for a matching wave (12 ms)
#define FIFO   (HOP * 4)
#define PI2    6.2831853f

static const int16_t *s_rec;
static int s_n, s_voice, s_call_after, s_prev, s_fn;
static float s_at, s_pos, s_t, s_call_t, s_gain;
static bool s_talking, s_stop;
static float s_fifo[FIFO + 4], s_lp[2][2], s_bq[5];
static float s_comb[140];
static int s_comb_at;

static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float soft(float x)      // rounds off the peaks instead of cutting them
{
    float a = fabsf(x);
    if (a <= 0.7f) return x;
    a = 0.7f + 0.28f * tanhf((a - 0.7f) / 0.28f);
    return x < 0 ? -a : a;
}

// ---------- volume ----------

static float block_db(const int16_t *p, int n)
{
    float e = 0;
    for (int i = 0; i < n; i++) e += (float)p[i] * p[i];
    return 10 * log10f(e / n / (32768.0f * 32768.0f) + 1e-10f);
}

void voice_prepare(int16_t *rec, int n)
{
    const int B = 160;
    int blocks = n / B;
    if (!blocks) return;
    float peak = -100, sum = 0;
    int count = 0;
    for (int b = 0; b < blocks; b++) peak = fmaxf(peak, block_db(rec + b * B, B));
    for (int b = 0; b < blocks; b++) {
        float db = block_db(rec + b * B, B);
        if (db > peak - 15) { sum += powf(10, db / 10); count++; }
    }
    float loud = 10 * log10f(sum / count);
    float gain = clampf(-15 - loud, -12, 36);
    // what is well below the voice is background noise: turns it down further
    float g = 0;
    for (int b = 0; b <= blocks; b++) {
        int from = b * B, len = b < blocks ? B : n - from;
        if (len <= 0) break;
        float below = loud - 26 - block_db(rec + from, len);
        float next = b == blocks ? 0 : powf(10, (gain - clampf(below * 1.5f, 0, 20)) / 20);
        for (int i = 0; i < len; i++) {
            float k = g + (next - g) * (i + 1) / len;
            rec[from + i] = 32767 * soft(rec[from + i] / 32768.0f * k);
        }
        g = next;
    }
}

// ---------- pitch change: stretch the time (WSOLA), then play it faster or slower ----------

static inline float rec_at(int i) { return i < 0 || i >= s_n ? 0 : s_rec[i] / 32768.0f; }

// Adds HOP samples of stretched sentence to the queue.
static void stretch(void)
{
    static float want[HOP], cand[HOP + 2 * SEEK];
    int base = (int)s_at;
    float e_want = 1e-6f;
    for (int i = 0; i < HOP; i++) { want[i] = rec_at(s_prev + i); e_want += want[i] * want[i]; }
    for (int i = 0; i < HOP + 2 * SEEK; i++) cand[i] = rec_at(base - SEEK + i);

    int best = SEEK;
    float best_r = -2;
    for (int pass = 0; pass < 2; pass++) {
        int a = pass ? best - 1 : 0, z = pass ? best + 1 : 2 * SEEK, step = pass ? 1 : 2;
        if (a < 0) a = 0;
        if (z > 2 * SEEK) z = 2 * SEEK;
        if (pass) best_r = -2;
        for (int d = a; d <= z; d += step) {
            float xy = 0, yy = 1e-6f;
            for (int i = 0; i < HOP; i += 2) { xy += want[i] * cand[d + i]; yy += cand[d + i] * cand[d + i]; }
            float r = xy / sqrtf(yy * e_want);
            if (r > best_r) { best_r = r; best = d; }
        }
    }
    for (int i = 0; i < HOP; i++) {
        float w = 0.5f - 0.5f * cosf(PI2 * 0.5f * (i + 0.5f) / HOP);
        float x = want[i] * (1 - w) + cand[best + i] * w;
        for (int k = 0; k < 2; k++) {      // low-pass: what would go above 8 kHz after speeding up
            float y = s_bq[0] * x + s_lp[k][0];
            s_lp[k][0] = s_bq[1] * x - s_bq[3] * y + s_lp[k][1];
            s_lp[k][1] = s_bq[2] * x - s_bq[4] * y;
            x = y;
        }
        s_fifo[s_fn++] = x;
    }
    s_prev = base - SEEK + best + HOP;
    s_at += HOP * k_voice[s_voice].speed / k_voice[s_voice].pitch;
}

static float next_sample(void)
{
    while ((int)s_pos + 3 >= s_fn) {
        int used = (int)s_pos;
        memmove(s_fifo, s_fifo + used, (s_fn - used) * sizeof(float));
        s_fn -= used; s_pos -= used;
        stretch();
    }
    int i = (int)s_pos;
    float f = s_pos - i, a = s_fifo[i], b = s_fifo[i + 1], c = s_fifo[i + 2], d = s_fifo[i + 3];
    float x = b + 0.5f * f * (c - a + f * (2 * a - 5 * b + 4 * c - d + f * (3 * (b - c) + d - a)));
    s_pos += k_voice[s_voice].pitch * (1 + k_voice[s_voice].wobble * sinf(PI2 * 6.5f * s_t));
    return x;
}

static float effect(float x)
{
    if (s_voice == VOICE_PARROT) return x * (1.05f + 0.30f * sinf(PI2 * 62 * s_t));     // raspy throat
    if (s_voice == VOICE_ROBOT) {       // metal tube plus a buzz
        float y = x + 0.62f * s_comb[s_comb_at];
        s_comb[s_comb_at] = y;
        s_comb_at = (s_comb_at + 1) % (int)(sizeof s_comb / sizeof s_comb[0]);
        return 0.85f * y * (0.45f + 0.75f * sinf(PI2 * 70 * s_t));
    }
    return x;
}

// ---------- calls ----------

static float s_phase;
static float call_sample(void)
{
    float u = s_call_t / k_call[s_voice].secs;
    if (u >= 1) return 0;
    float f0 = k_call[s_voice].f0, f1 = k_call[s_voice].f1, f2 = k_call[s_voice].f2, f, env;
    if (s_voice == VOICE_ROBOT) {       // three separate beeps
        int k = u * 3;
        float v = u * 3 - k;
        f = k == 0 ? f0 : k == 1 ? f1 : f2;
        env = clampf(v * 12, 0, 1) * clampf((0.8f - v) * 12, 0, 1);
    } else {
        f = u < 0.4f ? f0 + (f1 - f0) * u / 0.4f : f1 + (f2 - f1) * (u - 0.4f) / 0.6f;
        env = clampf(u * 10, 0, 1) * clampf((1 - u) * 4, 0, 1);
    }
    s_phase += f / RATE;
    s_phase -= (int)s_phase;
    float x = 0;
    for (int h = 1; h <= 5 && h * f < 7000; h++) x += sinf(PI2 * h * s_phase) / h;
    x *= 1 - k_call[s_voice].rasp * (0.5f + 0.5f * sinf(PI2 * 85 * s_call_t));
    return 0.30f * env * x;
}

// ---------- outside ----------

static void begin(int voice)
{
    s_voice = voice;
    s_stop = false;
    s_gain = 1;
    s_t = s_phase = 0;
}

void voice_say(const int16_t *rec, int n, int voice, bool call_after)
{
    begin(voice);
    s_rec = rec; s_n = n;
    s_talking = true;
    s_call_after = call_after;
    s_call_t = 100;
    s_at = s_pos = 0;
    s_prev = s_fn = 0;
    memset(s_lp, 0, sizeof s_lp);
    memset(s_comb, 0, sizeof s_comb);
    s_comb_at = 0;
    float fc = clampf(7200 / k_voice[voice].pitch, 1000, 7200);
    float w = PI2 * fc / RATE, al = sinf(w) * 0.7071f, c = cosf(w), a0 = 1 + al;
    s_bq[0] = s_bq[2] = (1 - c) / 2 / a0; s_bq[1] = (1 - c) / a0;
    s_bq[3] = -2 * c / a0; s_bq[4] = (1 - al) / a0;
}

void voice_call(int voice)
{
    begin(voice);
    s_talking = false;
    s_call_after = 0;
    s_call_t = 0;
}

void voice_stop(void) { s_stop = true; }
bool voice_active(void) { return s_talking || s_call_t < k_call[s_voice].secs; }

float voice_render(int16_t *out, int n)
{
    float e = 0;
    for (int i = 0; i < n; i++) {
        float x = 0;
        if (s_talking) {
            x = effect(next_sample());
            if (s_at > s_n + HOP) {
                s_talking = false;
                if (s_call_after) s_call_t = -0.12f;
            }
        } else if (s_call_t < k_call[s_voice].secs) {
            if (s_call_t >= 0) x = call_sample();
            s_call_t += 1.0f / RATE;
        }
        s_t += 1.0f / RATE;
        if (s_stop) {
            s_gain -= 1 / (0.03f * RATE);
            if (s_gain <= 0) { s_gain = 0; s_talking = false; s_call_t = 100; }
        }
        x = soft(x * s_gain);
        out[i] = 32767 * x;
        e += x * x;
    }
    return clampf((10 * log10f(e / n + 1e-9f) + 36) / 24, 0, 1);
}
