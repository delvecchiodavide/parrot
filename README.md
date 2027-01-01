# Parrot

Silly parrot firmware for the SpotPear Ball 1.28" (ESP32-S3, 16 MB flash, 8 MB PSRAM),
written from scratch.

Say something and the parrot repeats it in a funny voice, moving its beak and wings.

![The parrot listening, thinking, talking and sleeping, in its four looks](preview.png)

- A green ring around the screen means "I can hear you".
- The Boot button changes character: parrot, mouse, giant, robot. Held for 2 seconds, it
  switches the Ball off.
- After a minute of silence the parrot falls asleep; a voice wakes it up.

## Privacy

No Wi-Fi and no Bluetooth. One sentence at a time (6 seconds at most) is kept in RAM, and it
is wiped as soon as it has been repeated. Nothing is ever written to flash.

The parrot cannot tell who is speaking: with a TV on nearby, it may repeat that too.

## Build and flash

Requires ESP-IDF 5.5 (tested with 5.5.7). Your port may have a different name.

    . ~/esp/esp-idf/export.sh
    idf.py set-target esp32s3
    idf.py build
    idf.py -p /dev/cu.usbmodem1101 flash

Flashing replaces the firmware currently on the Ball: back up the original first.

After 5 minutes without use the Ball turns off (unless it is connected to a computer): press
Boot to wake it. If the port does not show up, hold Boot while plugging in the cable.

## How it works

| File | What it does |
|---|---|
| `main/ear.c` | notices a voice, ignores knocks, claps, hiss and distant chatter |
| `main/voice.c` | evens out the volume, changes the pitch without changing the duration (WSOLA), makes the calls |
| `main/chat.c` | the conversation: listen, think, repeat, forget |
| `main/scene.c` | draws the parrot, about 30 frames per second |

Everything above is plain C with no hardware in it, so it also runs on a computer.

## Tuning

- Voices: `k_voice` in `main/voice.c` (pitch, speed, wobble)
- Volume: `VOLUME` in `main/audio.c`, each step is half a decibel, maximum `0xBF`
- Microphone: `EAR_MIN_DB` and `EAR_BELOW_DB` in `main/ear.h`

`idf.py -DTRACE=1 build flash monitor` prints sound levels and timings (never the audio). To go
back to the normal build: `-DTRACE=0`.

## Tests on the computer

They need one short recorded sentence, here called `sentence.wav`:

    ffmpeg -i sentence.wav -ac 1 -ar 16000 -f s16le /tmp/speech.raw
    clang -O2 -o /tmp/parrot_test test/parrot_test.c main/scene.c main/ear.c main/voice.c main/chat.c -lm
    /tmp/parrot_test /tmp/speech.raw /tmp

The last argument is a folder for the answers (`*.raw`) and the pictures (`sheet.ppm`).
`test/demo.c` turns the same sentence into a film of a whole conversation.

## References

The register values for the display (GC9A01) and the audio codec (ES8311) come from
Espressif's drivers, esp-bsp, Apache 2.0 license.

## License

MIT, see [LICENSE](LICENSE). The register values taken from Espressif's drivers remain under
the Apache 2.0 license.
