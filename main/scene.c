#include "scene.h"
#include <math.h>
#include <string.h>

#define W SCENE_W
#define H SCENE_H
#define VOICES_MAX 4
#define N_FEATHER  16

typedef struct { float r, g, b; } rgb;
typedef struct { float x, y, vx, vy, rot, spin; int c; bool on; } feather_t;
typedef struct { rgb top, bottom, belly, wing, tip, crest; } look_t;

// One look per voice: parrot, mouse, giant, robot.
static const look_t k_look[VOICES_MAX] = {
    {{70, 205, 95}, {22, 150, 88}, {214, 240, 120}, {24, 132, 92}, {64, 120, 230}, {255, 92, 70}},
    {{255, 176, 205}, {236, 112, 166}, {255, 226, 236}, {214, 84, 146}, {255, 206, 90}, {255, 214, 84}},
    {{86, 140, 245}, {44, 82, 200}, {176, 214, 255}, {34, 62, 168}, {255, 150, 50}, {255, 160, 54}},
    {{196, 204, 220}, {128, 138, 164}, {232, 238, 248}, {104, 112, 142}, {70, 220, 220}, {60, 226, 214}},
};

static uint16_t *s_back;
static float s_beak_shape[66];
static feather_t s_feather[N_FEATHER];
static look_t s_look;
static int s_voice;
static bool s_asleep;
static chat_mode_t s_mode;
static uint32_t s_rng = 0x2468ACE;
static float s_t, s_beak, s_crest, s_tilt, s_lift, s_open, s_blink, s_next_blink, s_gaze_x, s_gaze_y, s_gaze_to,
    s_next_gaze, s_flap, s_flap_phase, s_ring, s_ear, s_sleep, s_pop;

static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float rnd(void)   // 0..1
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (s_rng & 0xFFFFFF) / 16777216.0f;
}
static rgb mix(rgb a, rgb b, float k) { return (rgb){a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k}; }

// ---------- drawing ----------

static const uint8_t k_dither[4][4] = {{0, 4, 1, 5}, {6, 2, 7, 3}, {1, 5, 0, 4}, {7, 3, 6, 2}};

static inline uint16_t pack(rgb c, int x, int y)
{
    float d = k_dither[y & 3][x & 3];
    int r = c.r + d, g = c.g + d * 0.5f, b = c.b + d;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    uint16_t v = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
    return (uint16_t)(v << 8 | v >> 8);
}

static void dot(uint16_t *fb, int x, int y, rgb c, float a)
{
    if (a <= 0.004f) return;
    uint16_t *p = fb + y * W + x;
    if (a >= 0.996f) { *p = pack(c, x, y); return; }
    uint16_t v = (uint16_t)(*p << 8 | *p >> 8);
    int r = (v >> 11) * 255 / 31, g = (v >> 5 & 63) * 255 / 63, b = (v & 31) * 255 / 31;
    r += (c.r - r) * a; g += (c.g - g) * a; b += (c.b - b) * a;
    v = (r * 31 + 127) / 255 << 11 | (g * 63 + 127) / 255 << 5 | (b * 31 + 127) / 255;
    *p = (uint16_t)(v << 8 | v >> 8);
}

// Colours of one shape, ready to copy: 32 shades from top to bottom, 8 dither levels each.
static uint16_t s_ramp[33 * 8];
static void make_ramp(rgb top, rgb bottom)
{
    for (int i = 0; i <= 32; i++) {
        rgb c = mix(top, bottom, i / 32.0f);
        for (int d = 0; d < 8; d++) {
            int r = c.r + d, g = c.g + d * 0.5f, b = c.b + d;
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            uint16_t v = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
            s_ramp[i * 8 + d] = (uint16_t)(v << 8 | v >> 8);
        }
    }
}

// Rotated ellipse, shaded from top to bottom. With a profile (66 half-widths), a beak or a leaf.
static void shape(uint16_t *fb, float cx, float cy, float rx, float ry, float ang, rgb top, rgb bottom, float alpha, const float *prof)
{
    if (rx < 0.5f || ry < 0.5f || alpha <= 0) return;
    float cs = cosf(ang), sn = sinf(ang);
    float ex = sqrtf(rx * rx * cs * cs + ry * ry * sn * sn) + 1.5f, ey = sqrtf(rx * rx * sn * sn + ry * ry * cs * cs) + 1.5f;
    if (prof) ex = ey = fmaxf(rx, ry) + 1.5f;
    int bx0 = fmaxf(cx - ex, 0), bx1 = fminf(cx + ex, W - 1), y0 = fmaxf(cy - ey, 0), y1 = fminf(cy + ey, H - 1);
    float small = fminf(rx, ry), in = small > 2 ? 1 - 1 / small : 0, out = 1 + 1 / small, ix = 1 / rx, iy = 1 / ry;
    in *= in; out *= out;       // only the one-pixel edge needs the slow path
    const float qa = cs * cs * ix * ix + sn * sn * iy * iy, dv = -sn * iy;     // along a row
    const bool solid = alpha >= 0.996f && rx * ry > 60;
    if (solid) make_ramp(top, bottom);

    for (int y = y0; y <= y1; y++) {
        float dy = y - cy;
        int x0 = bx0, x1 = bx1, in0 = W, in1 = -1;      // in0..in1: fully inside, nothing to compute
        if (!prof) {
            float qb = cs * sn * dy * (ix * ix - iy * iy), qc = dy * dy * (sn * sn * ix * ix + cs * cs * iy * iy);
            float mid = cx - qb / qa, rest = qc - qb * qb / qa;
            float o = (out - rest) / qa, n = (in - rest) / qa;
            if (o <= 0) continue;
            o = sqrtf(o);
            x0 = fmaxf(mid - o, x0); x1 = fminf(mid + o + 1, x1);
            if (n > 1 && solid) {
                n = sqrtf(n);
                in0 = fmaxf(ceilf(mid - n), x0); in1 = fminf(floorf(mid + n), x1);
            }
        }
        uint16_t *row = fb + y * W;
        for (int x = x0; x <= x1; x++) {
            float u = ((x - cx) * cs + dy * sn) * ix, v = (-(x - cx) * sn + dy * cs) * iy, cover;
            if (x == in0 && in1 >= in0) {
                int q = (v + 1) * (16 << 16) + 32768, step = dv * (16 << 16);
                for (; x <= in1; x++, q += step) {
                    int k = q >> 16;
                    row[x] = s_ramp[(k < 0 ? 0 : k > 32 ? 32 : k) * 8 + k_dither[y & 3][x & 3]];
                }
                x--;
                continue;
            }
            if (prof) {
                if (v <= -1 || v >= 1) continue;
                float q = (v + 1) * 32;
                int k = q;
                cover = rx * (prof[k] + (prof[k + 1] - prof[k]) * (q - k)) - fabsf(u * rx) + 0.5f;
            } else {
                float d = u * u + v * v;
                cover = d < in ? 1 : (1 - d) / (2 * sqrtf(u * u * ix * ix + v * v * iy * iy) + 1e-6f) + 0.5f;
            }
            if (cover <= 0) continue;
            if (cover >= 1 && solid) {
                int k = (v + 1) * 16 + 0.5f;
                row[x] = s_ramp[(k < 0 ? 0 : k > 32 ? 32 : k) * 8 + k_dither[y & 3][x & 3]];
                continue;
            }
            if (cover > 1) cover = 1;
            dot(fb, x, y, mix(top, bottom, clampf(v * 0.5f + 0.5f, 0, 1)), cover * alpha);
        }
    }
}
static void oval(uint16_t *fb, float cx, float cy, float rx, float ry, rgb c, float a) { shape(fb, cx, cy, rx, ry, 0, c, c, a, NULL); }

static void line(uint16_t *fb, float ax, float ay, float bx, float by, float r, rgb c, float a)
{
    int x0 = fmaxf(fminf(ax, bx) - r - 1, 0), x1 = fminf(fmaxf(ax, bx) + r + 1, W - 1);
    int y0 = fmaxf(fminf(ay, by) - r - 1, 0), y1 = fminf(fmaxf(ay, by) + r + 1, H - 1);
    float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy + 1e-6f;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float k = clampf(((x - ax) * dx + (y - ay) * dy) / l, 0, 1);
            dot(fb, x, y, c, a * clampf(r + 0.5f - hypotf(x - ax - dx * k, y - ay - dy * k), 0, 1));
        }
}

static void leaf(float x, float y, float len, float ang, rgb c)
{
    shape(s_back, x, y, len * 0.34f, len, ang, mix(c, (rgb){255, 255, 200}, 0.25f), c, 1, s_beak_shape);
    float s = sinf(ang), k = cosf(ang);
    line(s_back, x + s * len * 0.8f, y - k * len * 0.8f, x - s * len * 0.8f, y + k * len * 0.8f, 0.8f, mix(c, (rgb){20, 70, 50}, 0.35f), 0.6f);
}

static void draw_back(void)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            s_back[y * W + x] = pack(mix((rgb){132, 214, 246}, (rgb){226, 248, 214}, y / (float)H), x, y);
    oval(s_back, 52, 54, 19, 19, (rgb){255, 236, 140}, 0.95f);
    static const int16_t cl[6][4] = {{38, 78, 20, 10}, {54, 72, 15, 12}, {68, 79, 16, 8}, {196, 108, 15, 8}, {210, 103, 13, 10}, {222, 109, 14, 7}};
    for (int i = 0; i < 6; i++) oval(s_back, cl[i][0], cl[i][1], cl[i][2], cl[i][3], (rgb){255, 255, 255}, 0.9f);
    static const rgb g1 = {58, 168, 92}, g2 = {40, 140, 88}, g3 = {96, 190, 84};
    leaf(20, 176, 46, 0.7f, g2); leaf(40, 196, 40, 1.2f, g1); leaf(14, 138, 34, 0.35f, g3);
    leaf(220, 176, 46, -0.7f, g2); leaf(200, 196, 40, -1.2f, g1); leaf(226, 138, 34, -0.35f, g3);
    // branch
    for (int x = 0; x < W; x++) {
        float mid = 220 + 3 * sinf(x * 0.03f + 1), half = 9 + 1.2f * sinf(x * 0.11f);
        for (int y = mid - half - 1; y <= mid + half + 1 && y < H; y++) {
            float v = (y - mid) / half, grain = 0.5f + 0.5f * sinf(y * 1.3f + 2 * sinf(x * 0.05f));
            dot(s_back, x, y, mix(mix((rgb){176, 120, 70}, (rgb){104, 64, 40}, clampf(v * 0.5f + 0.5f, 0, 1)), (rgb){90, 54, 34}, 0.25f * grain),
                clampf(half - fabsf(y - mid) + 0.5f, 0, 1));
        }
    }
    // the screen is round
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if ((2 * x - 239) * (2 * x - 239) + (2 * y - 239) * (2 * y - 239) > 242 * 242) s_back[y * W + x] = 0;
}

// ---------- state ----------

void scene_init(uint16_t *back)
{
    s_back = back;
    for (int i = 0; i < 66; i++) {      // round at the top, pointed at the bottom
        float v = clampf(i / 64.0f, 0, 1);
        s_beak_shape[i] = powf(sinf(3.14159f * powf(v, 0.62f)), 0.72f);
    }
    s_beak_shape[64] = s_beak_shape[65] = 0;
    draw_back();
    memset(s_feather, 0, sizeof s_feather);
    s_voice = 0;
    s_look = k_look[0];
    s_mode = CHAT_LISTEN;
    s_asleep = false;
    s_t = s_beak = s_crest = s_tilt = s_lift = s_blink = s_gaze_x = s_gaze_y = s_gaze_to = s_flap = s_flap_phase = s_ring = s_ear = s_sleep = s_pop = 0;
    s_open = 1;
    s_next_blink = 2; s_next_gaze = 3;
}

static void toward(float *v, float to, float speed, float dt) { *v += (to - *v) * (1 - expf(-dt * speed)); }

void scene_step(float dt, chat_info_t chat, bool asleep)
{
    s_t += dt;
    s_mode = chat.mode;
    s_asleep = asleep;
    bool hear = chat.mode == CHAT_HEAR, think = chat.mode == CHAT_THINK, talk = chat.mode == CHAT_TALK;

    if (chat.voice != s_voice) {        // new character: a burst of feathers
        s_voice = chat.voice;
        s_pop = 1;
        for (int i = 0; i < N_FEATHER; i++) {
            float a = rnd() * 6.283f, v = 60 + rnd() * 110;
            s_feather[i] = (feather_t){120 + cosf(a) * 40, 130 + sinf(a) * 40, cosf(a) * v, sinf(a) * v - 60, a, (rnd() - 0.5f) * 6, i % 3, true};
        }
    }
    const look_t *to = &k_look[s_voice];
    float k = 1 - expf(-dt * 9);
    s_look.top = mix(s_look.top, to->top, k); s_look.bottom = mix(s_look.bottom, to->bottom, k);
    s_look.belly = mix(s_look.belly, to->belly, k); s_look.wing = mix(s_look.wing, to->wing, k);
    s_look.tip = mix(s_look.tip, to->tip, k); s_look.crest = mix(s_look.crest, to->crest, k);

    toward(&s_sleep, asleep ? 1 : 0, asleep ? 1.5f : 9, dt);
    toward(&s_beak, chat.beak, chat.beak > s_beak ? 40 : 22, dt);
    toward(&s_crest, hear ? 1 : talk ? 0.55f + 0.3f * s_beak : think ? 0.7f : 0.25f - 0.25f * s_sleep, 9, dt);
    toward(&s_tilt, hear ? 0.09f : think ? -0.20f : talk ? 0.07f * sinf(s_t * 7) : 0.035f * sinf(s_t * 0.9f), 8, dt);
    toward(&s_lift, hear ? 5 : talk ? 3 * s_beak : -7 * s_sleep, 9, dt);
    toward(&s_flap, talk ? 1 : 0, 7, dt);
    s_flap_phase += dt * 17;
    toward(&s_ring, hear ? 1 : 0, hear ? 14 : 6, dt);
    toward(&s_ear, chat.ear, chat.ear > s_ear ? 25 : 8, dt);
    s_pop *= expf(-dt * 5);

    s_next_gaze -= dt;
    if (s_next_gaze <= 0) { s_next_gaze = 1.5f + rnd() * 3; s_gaze_to = rnd() < 0.5f ? 0 : (rnd() - 0.5f) * 1.8f; }
    toward(&s_gaze_x, hear || talk ? 0 : think ? 0.5f : s_gaze_to, 10, dt);
    toward(&s_gaze_y, think ? -0.9f : 0, 10, dt);

    s_next_blink -= dt;
    if (s_next_blink <= 0) { s_blink = 1; s_next_blink = 2 + rnd() * 3; }
    if (s_blink > 0) s_blink -= dt / 0.18f;
    float lid = s_blink > 0 ? fabsf(2 * s_blink - 1) : 1;
    s_open = lid * (1 - s_sleep) * (hear ? 1.08f : 1);

    for (int i = 0; i < N_FEATHER; i++) {
        feather_t *f = &s_feather[i];
        if (!f->on) continue;
        f->vx *= expf(-dt * 2.2f);
        f->vy += (48 - f->vy) * (1 - expf(-dt * 2.2f));
        f->x += (f->vx + 22 * sinf(s_t * 3 + i)) * dt;
        f->y += f->vy * dt;
        f->rot += f->spin * dt;
        if (f->y > H + 12) f->on = false;
    }
}

// ---------- the parrot ----------

static float s_hx, s_hy, s_hc, s_hs;        // head: everything on it moves and tilts together
static void head_pt(float x, float y, float *ox, float *oy)
{
    *ox = s_hx + x * s_hc - y * s_hs;
    *oy = s_hy + x * s_hs + y * s_hc;
}
static void on_head(uint16_t *fb, float x, float y, float rx, float ry, float ang, rgb a, rgb b, float alpha, const float *prof)
{
    float px, py;
    head_pt(x, y, &px, &py);
    shape(fb, px, py, rx, ry, ang + s_tilt, a, b, alpha, prof);
}

void scene_render(uint16_t *fb)
{
    static const rgb white = {255, 255, 255}, dark = {34, 30, 48}, orange = {255, 176, 46}, deep = {226, 118, 24}, cream = {255, 250, 232};
    const look_t *k = &s_look;
    memcpy(fb, s_back, SCENE_BACK_BYTES);

    float breath = sinf(s_t * (s_sleep > 0.5f ? 1.6f : 2.4f));
    float flap = s_flap * (0.35f + 0.25f * sinf(s_flap_phase)) + s_pop * 0.9f;

    // wings
    for (int s = -1; s <= 1; s += 2) {
        float a = s * (-0.16f - flap), x = 120 + s * (57 + 14 * flap), y = 174 - 10 * flap;
        shape(fb, x + s * 3, y + 9, 15, 40, a, k->wing, k->tip, 1, NULL);
        shape(fb, x, y, 16, 36, a, k->bottom, k->wing, 1, NULL);
    }
    // body and belly
    shape(fb, 120, 176 - breath * 0.6f, 57, 47 + breath, 0, k->top, k->bottom, 1, NULL);
    shape(fb, 120, 188, 39, 33 + breath, 0, k->belly, mix(k->belly, k->bottom, 0.3f), 1, NULL);
    for (int r = 0; r < 2; r++)
        for (int i = -1 - r % 2; i <= 1; i++) {
            float x = 120 + (i + (r % 2) * 0.5f) * 20, y = 186 + r * 12;
            line(fb, x - 5, y, x, y + 4, 1.1f, mix(k->belly, k->bottom, 0.6f), 0.7f);
            line(fb, x, y + 4, x + 5, y, 1.1f, mix(k->belly, k->bottom, 0.6f), 0.7f);
        }
    // feet
    for (int s = -1; s <= 1; s += 2)
        for (int i = -1; i <= 1; i++) shape(fb, 120 + s * 22 + i * 8, 217, 5, 8, -i * 0.25f, orange, deep, 1, NULL);

    // head
    s_hx = 120 + s_tilt * 60; s_hy = 103 - s_lift - breath * 0.8f;
    s_hc = cosf(s_tilt); s_hs = sinf(s_tilt);
    for (int i = -1; i <= 1; i++) {
        float a = i * (0.28f + 0.30f * s_crest), len = (i ? 21 : 24) * (0.72f + 0.36f * s_crest);
        on_head(fb, sinf(a) * (46 + len * 0.6f), -cosf(a) * (46 + len * 0.6f), 8.5f, len, a, mix(k->crest, white, 0.25f), k->crest, 1, NULL);
    }
    on_head(fb, 0, 0, 66, 58, 0, mix(k->top, white, 0.16f), k->bottom, 1, NULL);
    for (int s = -1; s <= 1; s += 2) on_head(fb, s * 27, -3, 31, 33, s * 0.25f, cream, cream, 1, NULL);
    for (int s = -1; s <= 1; s += 2) on_head(fb, s * 46, 25, 10, 7, 0, (rgb){255, 128, 138}, (rgb){255, 128, 138}, 0.55f, NULL);

    // eyes
    for (int s = -1; s <= 1; s += 2) {
        float ex = s * 27, ey = -6;
        if (s_open > 0.16f) {
            float o = fminf(s_open, 1.1f), gx = s_gaze_x * 5, gy = s_gaze_y * 6;
            on_head(fb, ex, ey, 20.5f, 21.5f * o, 0, k->bottom, k->bottom, 0.45f, NULL);
            on_head(fb, ex, ey, 19, 20 * o, 0, white, white, 1, NULL);
            float pr = 12.5f + (s_mode == CHAT_HEAR ? 1.5f : 0);
            on_head(fb, ex + gx - s * 1.5f, ey + gy, pr, pr * fminf(o, 1), 0, (rgb){58, 40, 70}, dark, 1, NULL);
            if (o > 0.6f) {
                on_head(fb, ex + gx - 5, ey + gy - 5, 4.2f, 4.2f, 0, white, white, 1, NULL);
                on_head(fb, ex + gx + 4, ey + gy + 5, 2, 2, 0, white, white, 0.8f, NULL);
            }
        } else {
            float px = 0, py = 0;
            for (int i = 0; i <= 6; i++) {
                float a = 3.14159f * (0.12f + 0.76f * i / 6), x, y;
                head_pt(ex - cosf(a) * 16, ey + sinf(a) * 8, &x, &y);
                if (i) line(fb, px, py, x, y, 2.0f, dark, 1);
                px = x; py = y;
            }
        }
    }

    // beak: mouth, tongue, lower half, upper half
    float o = s_beak;
    if (o > 0.04f) {
        on_head(fb, 0, 34 + o * 9, 15 + 2 * o, 8 + 13 * o, 0, (rgb){120, 24, 44}, (rgb){90, 14, 34}, 1, NULL);
        on_head(fb, 0, 40 + o * 15, 9, 3 + 6 * o, 0, (rgb){255, 120, 132}, (rgb){240, 92, 110}, 1, NULL);
    }
    on_head(fb, 0, 42 + o * 20, 13, 7.5f, 0, mix(orange, deep, 0.6f), mix(deep, dark, 0.15f), 1, NULL);
    if (o > 0.04f) on_head(fb, 0, 38 + o * 18, 10.5f, 4 + 2 * o, 0, (rgb){120, 24, 44}, (rgb){220, 84, 100}, 1, NULL);
    on_head(fb, 0, 25 - o * 2, 21, 25, 0, deep, deep, 1, s_beak_shape);
    on_head(fb, 0, 24 - o * 2, 19, 23.5f, 0, (rgb){255, 206, 84}, orange, 1, s_beak_shape);
    for (int s = -1; s <= 1; s += 2) on_head(fb, s * 7, 11 - o * 2, 2, 1.6f, 0, deep, deep, 1, NULL);

    for (int i = 0; i < N_FEATHER; i++) {
        const feather_t *f = &s_feather[i];
        if (!f->on || f->y < -14) continue;
        rgb c = f->c == 0 ? k->top : f->c == 1 ? k->crest : k->tip;
        shape(fb, f->x, f->y, 4, 11, f->rot, mix(c, white, 0.35f), c, 1, NULL);
    }

    if (s_sleep > 0.6f)     // Zzz
        for (int i = 0; i < 3; i++) {
            float u = fmodf(s_t * 0.28f + i / 3.0f, 1), z = 5 + 7 * u, x = 176 + 22 * u + 4 * sinf(s_t + i), y = 76 - 48 * u;
            float a = clampf(u * 5, 0, 1) * clampf((1 - u) * 4, 0, 1) * (s_sleep - 0.6f) * 2.5f;
            rgb c = {70, 84, 170};
            line(fb, x - z * 0.5f, y - z * 0.5f, x + z * 0.5f, y - z * 0.5f, 1.6f, c, a);
            line(fb, x + z * 0.5f, y - z * 0.5f, x - z * 0.5f, y + z * 0.5f, 1.6f, c, a);
            line(fb, x - z * 0.5f, y + z * 0.5f, x + z * 0.5f, y + z * 0.5f, 1.6f, c, a);
        }

    // "I can hear you": a green ring that swells with the voice
    if (s_ring > 0.02f) {
        float inner = 119 - s_ring * (4 + 9 * s_ear), in2 = (inner - 1) * (inner - 1), solid2 = (inner + 1) * (inner + 1);
        uint16_t green = pack((rgb){60, 230, 120}, 0, 0);
        for (int y = 0; y < H; y++) {
            float dy = y - 119.5f;
            for (int s = 0; s < 2; s++)
                for (int i = 0; i < 120; i++) {
                    float dx = 119.5f - i, d2 = dx * dx + dy * dy;
                    if (d2 < in2) break;
                    if (d2 > 120.5f * 120.5f) continue;
                    int x = s ? 239 - i : i;
                    if (s_ring > 0.97f && d2 > solid2) { fb[y * W + x] = green; continue; }
                    dot(fb, x, y, (rgb){60, 230, 120}, s_ring * clampf(sqrtf(d2) - inner + 0.5f, 0, 1));
                }
        }
    }
}
