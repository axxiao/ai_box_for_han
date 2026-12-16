# voice_test — spoken output through the 8002A

Plays **"Hello, I am Tuobi"** (spoken as *"Toby"*) through the audio path.

## Pipeline

```
say_hello.py        Piper, local/offline      -> 22050 Hz mono WAV
ffmpeg              -ar 16000 -ac 1           -> 16000 Hz mono 16-bit WAV
make_pcm_header.py  normalise, fade, 8-bit    -> src/voice_pcm.h
pio run -t upload   timer ISR -> LEDC duty    -> speaker
```

Change `DISPLAY_TEXT` in `say_hello.py`, then re-run all three steps.

## Pronunciation map — important

**`Tuobi` must be SPOKEN as `Toby`.** The written form and the spoken form are
different, and the phonemiser gets the written form badly wrong. Verified
directly through `PiperVoice.phonemize()`:

| Input | Phonemes | Sounds like |
|---|---|---|
| `Tuobi` | `tʃ uː ˈoʊ b aɪ` | "choo-OH-bye" — **wrong** |
| `Toby`  | `t ˈoʊ b i`      | "TOH-bee" — **correct** |

So `say_hello.py` keeps a `PRONUNCIATION` map and substitutes before synthesis:

```python
DISPLAY_TEXT  = "Hello, I am Tuobi."
PRONUNCIATION = {"Tuobi": "Toby"}     # written -> spoken
```

**The server-side TTS backend must apply the same substitution**, otherwise the
box will say "choo-OH-bye" every time. Any future names (Chinese names
romanised for a US-English voice, in particular) will need entries here too.

## Why PWM and not SDM

The final firmware is specified to use the C3's sigma-delta modulator. SDM needs
ESP-IDF 5.x (`driver/sdm.h`), which the stock `espressif32` PlatformIO platform
does not provide — it would need the `pioarduino` fork. PWM achieves the same
result with no extra dependency, so it is the right choice for bring-up.

How it works: the LEDC runs a **62.5 kHz carrier**, far above the RC filter's
15.9 kHz corner so the filter removes it, and a hardware timer steps the duty
cycle through the sample array at exactly the sample rate (125 ticks at 2 MHz =
16 kHz). The RC network averages the carrier back into the waveform.

Samples are 8-bit unsigned, which maps 1:1 onto the LEDC's 8-bit duty — the ISR
does no arithmetic at all.

**Quality:** 8-bit PWM means audible quantisation hiss and a slightly buzzy
character. Intelligible, not hi-fi. Going to 10-bit (1024 levels, still within
the LEDC's range at 62.5 kHz) would improve it noticeably.

## Result

Confirmed audible and intelligible on real hardware: 23,220 samples at 16 kHz
(1.45 s), carrier locked to exactly 62,500 Hz, sample timer to exactly 16,000 Hz.
Plays 5 times then goes quiet, so it does not sit there beeping at the bench.

## Reflashing

```bash
PIO=/home/alex/projects/han-ai-box/.venv-pio/bin/pio
sg dialout -c "$PIO run -t upload --upload-port /dev/ttyACM1"
```

To silence the board again, flash `firmware/bench_idle`.
