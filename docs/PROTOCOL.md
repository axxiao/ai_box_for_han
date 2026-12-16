# Voice protocol — ESP32-C3 client ↔ LAN server

The ESP32-C3 **cannot** run speech recognition or a language model locally: 400 KB of
SRAM and a single 160 MHz RISC-V core, with 134 KB of that needed for the display
framebuffer alone. It is a **thin client**.

```
┌─────────────────┐   WiFi / WebSocket    ┌──────────────────────────────┐
│  Han's AI Box   │ ◄───────────────────► │  LAN server                  │
│  ESP32-C3       │   PCM16 @ 16 kHz      │  Whisper STT                 │
│                 │   + JSON control      │  Hermes profile "han"        │
│  - I2S capture  │                       │  Piper TTS                   │
│  - SDM playback │                       │  (STT + TTS are local;       │
│  - face render  │                       │   the LLM is NOT - see below)│
└─────────────────┘                       └──────────────────────────────┘
```

**Audio never leaves the LAN** — that part is exactly true, and it is the property worth
protecting: raw speech is captured, transcribed and answered on this subnet. What does
*not* stay local is the **text**. Once Whisper turns the audio into words, `hermes` sends
that text (plus the last six turns and the system prompt) to **OpenRouter → DeepSeek** to
produce the answer, and web searches go to Brave/Tavily. So the correct summary is
**local ear, local mouth, cloud brain** — see "What actually leaves the house" in the
README for the full table. Making the local/offline claim genuinely true requires
`llm.backend` pointed at a local model.

---

## Transport

- **WebSocket**, `ws://<server>:8765/voice`
- **Binary frames** = raw little-endian signed 16-bit mono PCM at **16 000 Hz**
- **Text frames** = JSON control messages

Direction is unambiguous: **all binary frames from client are mic audio; all binary
frames from server are TTS audio.** No framing headers needed.

---

## Client → Server

### `hello` (first message, text)
```json
{"type": "hello", "device": "han-box-01", "fw": "0.1.0", "rate": 16000}
```

### Binary frames
Captured mic audio. Send **512 samples (32 ms)** per frame.

### `speech_start` / `speech_end` (text)
Emitted by the client's cheap local energy VAD. The server does the authoritative
VAD (Silero/WebRTC) — the client's version is only to gate the stream so we are not
uploading silence 24/7.
```json
{"type": "speech_start"}
{"type": "speech_end"}
```

### `barge_in` (text)
Han touched the screen or pressed the button while the box was speaking. Server must
**abort TTS immediately**, drop the playback queue, and start listening.
```json
{"type": "barge_in"}
```

### `cancel` (text)
Stop the current turn and return to **idle** — do *not* start listening. Sent when the
child taps to dismiss a `thinking` turn, or cancels mid-utterance.
```json
{"type": "cancel"}
```

> `cancel` and `barge_in` are deliberately different. Barge-in stops the box talking
> **and starts listening**; cancel just stops.

### `repeat` (text)
Replay the previous answer — both the text and the audio. Sent by the ⏮ button or a
double-click. The ESP32 cannot buffer a whole answer locally (10 s of 16 kHz PCM16 is
320 KB, against 400 KB of total SRAM), so the server resends it.
```json
{"type": "repeat"}
```
The server replies with the same `text` + audio frame sequence as the original answer,
then `state: idle`.

### `playback_done` (text)
Client's audio buffer has fully drained. Server can go back to `idle`.
```json
{"type": "playback_done"}
```

### `status` (text, every 30 s)
```json
{"type": "status", "rssi": -54, "vbat_mv": 3870, "heap": 98232, "uptime_s": 4210}
```

---

## Server → Client

### `state` (text)
Drives the on-screen face.
```json
{"type": "state", "value": "idle"}
```
Values: `idle` · `listening` · `thinking` · `speaking` · `error`

### `time` (text, on connect)
Wall-clock time, so the box can honour the parent menu's **mute hours** without making
an NTP call to a public server — which would leak the household's IP and wake pattern.
The box runs a software clock from `millis()` using this offset. If the server is
unreachable, mute hours fail open and the box keeps working.
```json
{"type": "time", "epoch": 1765600000, "tz_offset_min": 660}
```
`tz_offset_min` is +660 for Australia/Melbourne (AEDT), +600 for AEST.

### Binary frames
TTS audio, 512 samples per frame, same 16 kHz PCM16 format.

### `text` (text)
The answer as text, for the display. **Chunked** — the server sends the first
sentence as soon as it is synthesised so the box starts talking fast, then streams
the rest.
```json
{"type": "text", "value": "A rabbit's teeth never stop growing.", "final": false}
```

### `level` (text, ~20 Hz while speaking)
Playback amplitude 0.0-1.0, for the mouth animation.
```json
{"type": "level", "value": 0.42}
```

### `error` (text)
```json
{"type": "error", "value": "stt_timeout", "fatal": false}
```

---

## Session rules (kid safety — enforced **server-side**)

These live on the server because the ESP32 must never be the trust boundary.

| Rule | Value |
|---|---|
| Hermes profile | `han` (already exists: kid-friendly, no terminal, 40-turn cap) |
| Turn cap | 40 per session, then a friendly "let's take a break" |
| Idle timeout | 5 min of silence → `idle`, session context cleared |
| Max utterance | 30 s of audio; longer is truncated |
| Wake | Push-to-talk **button only**. No always-on wake word |
| Transcript log | Written to `~/family-vault/` parent-visible area, **not** the kids' area |
| Spending | No web search, no external APIs, no purchases |

> **Push-to-talk, not always-on.** A wake word means the mic is live in Han's bedroom
> 24/7. A physical button means the box only listens when he chooses to press it —
> better for privacy, better for battery, and obvious to a child.

---

## Latency budget

| Stage | Target | Notes |
|---|---|---|
| Button press → first audio frame | < 50 ms | Local |
| Upload utterance | ~0 ms | On-LAN |
| Whisper STT (`base`, 3 s utterance) | 300-600 ms | On a CPU box |
| LLM first token | 400-1500 ms | Depends on model |
| Piper TTS first sentence | 150-400 ms | Streaming |
| **Perceived response time** | **~1.0-2.5 s** | Acceptable for a child |

**Do not run the server on the Pi Zero 2 W.** Whisper + Piper + an LLM on a Zero 2 W
will be 10-30 s per turn. Use the Mac mini M5 Pro, or any x86 box on the LAN. The
Pi Zero 2 W is already running `pi0-server.service` and should stay out of this.

---

## Framebuffer note (why the face is simple)

240 × 280 × 2 bytes (RGB565) = **134 400 bytes** — a third of the C3's entire SRAM,
before WiFi buffers and audio ring buffers.

The firmware therefore renders in **240 × 40 bands** (19 200 bytes each), pushing
7 bands per full refresh. Use `TFT_eSPI` with a `TFT_eSprite` sized to the band, not
to the screen. The face is drawn with primitives (circles, arcs, rects) — no bitmaps.
