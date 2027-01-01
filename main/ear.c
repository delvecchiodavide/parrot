#include "ear.h"
#include <math.h>
#include <string.h>

#define PRE      20             // blocks kept from before the start (0.32 s): saves the first consonant
#define TAIL     10             // blocks of silence kept at the end
#define DECIM    4              // 16 kHz -> 4 kHz, to look for the pitch of the voice
#define HIST     160            // 40 ms at 4 kHz
#define LAG_MIN  5              // 800 Hz
#define LAG_MAX  50             // 80 Hz
#define MIN_VOICED 4            // blocks in a row with a pitch: fewer is a knock, not a voice
#define WINS     4              // the background is the quietest moment of the last 4 seconds
#define WIN_LEN  (RATE / BLOCK)

static int16_t *s_rec, s_pre[PRE][BLOCK];
static int s_cap, s_len, s_pre_at, s_pre_n, s_score, s_quiet, s_run, s_voiced, s_win_at, s_win_n;
static int s_hearing;
static float s_hist[HIST], s_lp1, s_lp2, s_z1, s_z2, s_smooth, s_last, s_peak, s_win[WINS];
static int s_fresh = 1;
static ear_info_t s_info;

void ear_init(int16_t *rec, int capacity)
{
    s_rec = rec; s_cap = capacity;
    s_fresh = 1;
    s_lp1 = s_lp2 = s_z1 = s_z2 = 0;
    memset(s_hist, 0, sizeof s_hist);
    ear_reset();
}

void ear_reset(void)
{
    if (s_len) memset(s_rec, 0, s_len * sizeof *s_rec);
    memset(s_pre, 0, sizeof s_pre);
    s_len = s_pre_at = s_pre_n = s_score = s_quiet = s_run = s_voiced = s_hearing = 0;
}

int ear_length(void) { return s_len; }
ear_info_t ear_info(void) { return s_info; }

// Peak of the normalized autocorrelation after the first zero crossing: high for a voice.
static float periodicity(void)
{
    int crossed = 0;
    float best = 0;
    for (int lag = 1; lag <= LAG_MAX; lag++) {
        float xy = 0, xx = 1e-12f, yy = 1e-12f;
        for (int i = lag; i < HIST; i++) {
            float a = s_hist[i], b = s_hist[i - lag];
            xy += a * b; xx += a * a; yy += b * b;
        }
        float r = xy / sqrtf(xx * yy);
        if (r < 0) crossed = 1;
        if (crossed && lag >= LAG_MIN && r > best) best = r;
    }
    return best;
}

static float background(float level)
{
    if (s_fresh) {
        s_fresh = 0;
        s_smooth = level;
        for (int i = 0; i < WINS; i++) s_win[i] = level;
    }
    s_smooth += (level - s_smooth) * 0.3f;
    if (++s_win_n >= WIN_LEN) {
        s_win_n = 0;
        s_win_at = (s_win_at + 1) % WINS;
        s_win[s_win_at] = s_smooth;
    }
    if (s_smooth < s_win[s_win_at]) s_win[s_win_at] = s_smooth;
    float m = s_win[0];
    for (int i = 1; i < WINS; i++) if (s_win[i] < m) m = s_win[i];
    return m;
}

static int append(const int16_t *b)
{
    if (s_len + BLOCK > s_cap) return 0;
    memcpy(s_rec + s_len, b, BLOCK * sizeof *b);
    s_len += BLOCK;
    return 1;
}

ear_event_t ear_feed(const int16_t *mic)
{
    int16_t b[BLOCK];
    float total = 0;
    memmove(s_hist, s_hist + BLOCK / DECIM, (HIST - BLOCK / DECIM) * sizeof(float));
    float *dec = s_hist + HIST - BLOCK / DECIM;
    for (int i = 0; i < BLOCK; i++) {
        // high-pass at 120 Hz (Butterworth): removes hum, bumps and puffs of air
        float x = mic[i];
        float y = 0.967222f * x + s_z1;
        s_z1 = -1.934444f * x + 1.933370f * y + s_z2;
        s_z2 = 0.967222f * x - 0.935518f * y;
        b[i] = y > 32767 ? 32767 : y < -32768 ? -32768 : (int16_t)lrintf(y);
        y /= 32768;
        total += y * y;
        s_lp1 += (y - s_lp1) * 0.30f;
        s_lp2 += (s_lp1 - s_lp2) * 0.30f;
        if (i % DECIM == DECIM - 1) *dec++ = s_lp2;
    }
    float level = 10 * log10f(total / BLOCK + 1e-10f);
    float floor = background(level);
    s_info = (ear_info_t){level, floor, periodicity()};

    float start = floor + EAR_START_DB, stop = floor + EAR_STOP_DB;
    if (start < EAR_MIN_DB) start = EAR_MIN_DB;
    if (stop < EAR_MIN_DB - 5) stop = EAR_MIN_DB - 5;
    // a knock can have a pitch too, but it dies away at once: a voice holds
    int loud = level > start, voiced = loud && s_info.tonal > 0.55f && level > s_last - 6;
    s_last = level;
    s_run = voiced ? s_run + 1 : 0;

    if (!s_hearing) {
        memcpy(s_pre[s_pre_at], b, sizeof b);
        s_pre_at = (s_pre_at + 1) % PRE;
        if (s_pre_n < PRE) s_pre_n++;
        s_score = loud ? s_score + 1 : s_score > 0 ? s_score - 1 : 0;
        s_voiced = s_score ? s_run : 0;
        if (s_score < 3) return EAR_IDLE;
        s_hearing = 1;
        s_peak = s_smooth;
        s_quiet = 0;
        for (int i = 0; i < s_pre_n; i++) append(s_pre[(s_pre_at - s_pre_n + i + PRE) % PRE]);
        return EAR_HEARING;
    }

    if (s_run > s_voiced) s_voiced = s_run;     // the longest stretch
    int room = append(b);
    s_peak = fmaxf(s_smooth, s_peak - 3.0f * BLOCK / RATE);     // forgets a sudden bang within seconds
    if (stop < s_peak - EAR_BELOW_DB) stop = s_peak - EAR_BELOW_DB;
    s_quiet = level < stop ? s_quiet + 1 : 0;
    if (room && s_quiet < EAR_PAUSE) return EAR_HEARING;
    if (s_voiced < MIN_VOICED) { ear_reset(); return EAR_IDLE; }   // only a noise
    if (s_quiet > TAIL) {
        int cut = (s_quiet - TAIL) * BLOCK;
        memset(s_rec + s_len - cut, 0, cut * sizeof *s_rec);
        s_len -= cut;
    }
    return EAR_DONE;
}
