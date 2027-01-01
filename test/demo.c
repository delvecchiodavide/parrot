// A film of one conversation: speech.raw in, frames (rgb24, 30 per second) and sound (s16le, 16 kHz) out.
// Usage: demo speech.raw frames.rgb sound.raw
#include "../main/chat.h"
#include "../main/ear.h"
#include "../main/scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    static int16_t speech[RATE * 20], rec[CHAT_MAX_SAMPLES];
    static uint16_t fb[240 * 240], back[240 * 240];
    static uint8_t px[240 * 240 * 3];
    FILE *f = fopen(argv[1], "rb"), *v = fopen(argv[2], "wb"), *a = fopen(argv[3], "wb");
    int n = fread(speech, 2, RATE * 20, f), at = RATE * 3 / 2, voices = 0, quiet = 0, frame = 0;
    chat_init(rec);
    scene_init(back);
    for (int b = 0; b < RATE * 60 / BLOCK && voices < 4; b++) {
        int16_t mic[BLOCK], spk[BLOCK], out[BLOCK];
        for (int i = 0; i < BLOCK; i++) {
            int j = b * BLOCK + i - at;
            out[i] = j >= 0 && j < n ? speech[j] : 0;
            mic[i] = out[i] / 12 + rand() % 21 - 10;
        }
        if (chat_step(mic, spk)) memcpy(out, spk, sizeof out);
        fwrite(out, 2, BLOCK, a);
        // once the answer is over: next character, same sentence again
        bool still = chat_info().mode == CHAT_LISTEN && b * BLOCK > at + n;
        quiet = still ? quiet + 1 : 0;
        if (quiet == 40) {
            quiet = 0;
            if (++voices < 4) { chat_change_voice(); at = b * BLOCK + RATE * 3 / 2; }
        }
        while (frame * (RATE / 30.0f) < (b + 1) * BLOCK) {
            frame++;
            scene_step(1 / 30.0f, chat_info(), false);
            scene_render(fb);
            for (int i = 0; i < 240 * 240; i++) {
                uint16_t c = fb[i]; c = c << 8 | c >> 8;
                px[3 * i] = (c >> 11) * 255 / 31; px[3 * i + 1] = (c >> 5 & 63) * 255 / 63; px[3 * i + 2] = (c & 31) * 255 / 31;
            }
            fwrite(px, 1, sizeof px, v);
        }
    }
    return 0;
}
