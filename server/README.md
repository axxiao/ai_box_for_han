# Han's AI Box — LAN-side voice bridge server

A Python WebSocket server that turns the ESP32‑C3 box into a talking friend for
Han (roughly 8–11). It receives mic audio, runs it through speech‑to‑text, sends
the transcript to a kid‑safe LLM, synthesises the reply with TTS, and streams the
audio back. **Everything stays on the home LAN — no cloud service is involved.**

```
┌─────────────────┐   WiFi / WebSocket    ┌──────────────────────────────────────┐
│  Han's AI Box   │ ◄───────────────────► │  This server (Mac mini M5 / x86 box)  │
│  ESP32-C3       │   PCM16 @ 16 kHz      │  VAD → STT → kid-safe LLM → TTS       │
│  (thin client)  │   + JSON control      │  + server-side safety guardrails      │
└─────────────────┘                       └──────────────────────────────────────┘
```

The ESP32 cannot run STT or an LLM (400 KB SRAM, one 160 MHz core, 134 KB already
gone to the display framebuffer). It is a **thin client**; all intelligence lives
here. The full wire protocol is in [`../docs/PROTOCOL.md`](../docs/PROTOCOL.md).

---

## Quick start (runs anywhere, zero heavy dependencies)

The server ships with **mock** STT/TTS/LLM backends, so it runs on a bare Python
install and the whole protocol is exercisable end‑to‑end.

```bash
cd server
python3 -m venv .venv
. .venv/bin/activate
pip install websockets PyYAML            # the only two required deps

# run the self-test: starts the server, drives a fake ESP32 through a full session
python run_selftest.py                   # -> "SELF-TEST PASSED ✅"

# run the unit tests
python -m unittest discover -s tests -v  # -> OK

# start the real server (mock backends) on ws://0.0.0.0:8765/voice
python voice_server.py --config config.example.yaml
```

---

## Files

| Path | What it is |
|---|---|
| `voice_server.py` | The WebSocket server + session state machine. |
| `config.py` | Config loading with defaults (`config.example.yaml`). |
| `kid_safety.py` | Guardrails: content filter, turn cap, idle timeout, utterance cap, transcript log. |
| `audio_utils.py` | PCM framing, RMS/level, resampling (numpy-optional). |
| `backends/` | Pluggable STT / TTS / LLM backends + factory. |
| `backends/base.py` | The three backend protocols (`STTBackend`, `TTSBackend`, `LLMBackend`). |
| `backends/mock_*.py` | Zero-dependency mocks. |
| `backends/whisper_stt.py` | Real STT: faster-whisper **or** openai-whisper. |
| `backends/piper_tts.py` | Real TTS: Piper CLI, resampled to 16 kHz. |
| `backends/openai_llm.py` | Real LLM: any OpenAI-compatible `/chat/completions`. |
| `backends/hermes_cli.py` | Optional: one-shot `hermes -z` under the `han` profile. |
| `fake_esp32.py` | A fake ESP32-C3 client + in-process server harness (+ `SlowTTS` for deterministic cancel tests). |
| `run_selftest.py` | End-to-end protocol self-test (must pass). |
| `tests/` | Unit + protocol tests. |

---

## Pointing it at real backends

Edit `config.yaml` (copy `config.example.yaml`) and install the heavy deps **on
the machine that runs the server** (the Mac mini M5 Pro or an x86 box — *not* the
Pi Zero 2 W):

```bash
pip install websockets PyYAML numpy faster-whisper piper-tts
```

### STT — Whisper
```yaml
stt:
  backend: faster_whisper    # or: whisper | auto
  model: base                # tiny | base | small | medium | large-v3
  device: auto               # auto | cpu | cuda
  compute_type: int8         # faster-whisper only
```
`faster-whisper` is recommended (int8, much faster). `openai-whisper` works too.
Both need `numpy`; inference runs in a thread so it never blocks the event loop.

### TTS — Piper
Alex's Pi Zero 2 W already has `en_US-lessac-medium`. Copy that voice's
`.onnx` + `.onnx.json` to the server box, or install Piper locally:
```yaml
tts:
  backend: piper
  piper:
    binary: piper
    model: /opt/piper/voices/en_US-lessac-medium.onnx
    sample_rate: null        # read from the .onnx.json sidecar if omitted
```
Piper speaks at its own rate (22050 Hz for lessac); the backend resamples to the
protocol's fixed 16 kHz automatically.

### LLM — OpenAI-compatible
This is how you reach a **local model** (llama.cpp server, Ollama, vLLM, LM Studio)
**or a Hermes agent** (via `hermes proxy start`, or the Hermes gateway's
OpenAI-compatible endpoint):
```yaml
llm:
  backend: openai
  base_url: http://127.0.0.1:8080/v1
  api_key: sk-local
  model: your-model-name
```
Streaming SSE is parsed with the standard library only — no extra dependency.

> **Hermes `han` profile.** Two options: (a) run a local model and put the
> kid-safe system prompt (already in `config.py`) in front of it — this is the
> self-contained path; or (b) route through Hermes itself so the existing
> `/home/alex/.hermes/profiles/han/` profile (kid-friendly, no terminal, 40-turn
> cap, family vault) is the backend. For (b) either point `base_url` at a Hermes
> OpenAI-compatible endpoint, or set `llm.backend: hermes` to shell out to
> `hermes -z` under the `han` profile (see `backends/hermes_cli.py`; this glue is
> not exercised by the bundled self-test).

---

## Switching language (English ⇄ Mandarin)

One line in `config.yaml`:
```yaml
language: zh     # "en" (default) or "zh"
```
This changes the LLM system prompt (`config.py`), and the kid-safe deflection /
break / idle / error strings (`kid_safety.py`), all of which are bilingual. The
content filter already matches both languages regardless of the setting.

---

## Safety model (enforced **server-side**)

The ESP32 is never the trust boundary — every rule below runs here.

| Rule | Where | Value |
|---|---|---|
| Restricted profile | LLM system prompt / `han` backend | kid-friendly, no terminal, 40-turn cap |
| Turn cap | `SessionGuard` | 40 turns → friendly "let's take a break" + end session |
| Idle timeout | `SessionGuard` + watchdog | 5 min silence → `idle`, context cleared |
| Max utterance | `SessionGuard.truncate_utterance` | 30 s; longer audio truncated |
| Content filter | `ContentFilter` | sexual / violent / self-harm / PII-seeking, **input and output**, bilingual |
| No web / APIs / purchases | profile + system prompt | none reachable |
| Transcript log | `TranscriptLogger` | `logs/`, dir `0700`, files `0600` |

**Privacy of the transcript log.** Logs are written to
`server/logs/` (override with `log.dir`) with restrictive permissions — **never**
to `~/family-vault/`, which is readable by the children's profiles. On a blocked
input the server replies with a gentle, in-language deflection rather than an
error, so the child never sees a hard failure.

---

## Protocol (summary)

Endpoint `ws://<host>:8765/voice`. Binary frames = raw LE signed 16-bit mono PCM
at 16 kHz, 512 samples (32 ms). Text frames = JSON.

**Client → server:** `hello`, binary mic frames, `speech_start`, `speech_end`,
`barge_in`, `cancel`, `repeat`, `playback_done`, `status`.

**Server → client:** `state` (`idle`/`listening`/`thinking`/`speaking`/`error`),
binary TTS frames, `text` (chunked by sentence, `final` flag), `level`
(~20 Hz, 0.0–1.0 for the mouth), `time` (on connect), `error`.

`barge_in` aborts TTS immediately, flushes, and returns to `listening`. The
client's `speech_start`/`speech_end` are hints; the server runs an authoritative
energy VAD and will also end an utterance on trailing silence.

---

## Touch interface: `repeat`, `cancel`, `time`

The on-screen ⏮ button, a double-click, and the parent menu's mute hours need
three extra messages. See [`../docs/PROTOCOL.md`](../docs/PROTOCOL.md) for the
wire format; the behaviour and the decisions behind it are here.

### `time` — server → client, on connect

Sent **immediately after `hello`**, before `state:idle`, so the box can apply
mute hours early. It carries `epoch` (server wall clock) and `tz_offset_min`
(the fixed UTC offset the box adds to its `millis()` software clock). The box
**never** makes an NTP call to a public server — that would leak the household's
IP and wake pattern, defeating the point of a local build. Configure the offset
in `config.yaml` (`time.tz_offset_min`): `+660` for Australia/Melbourne (AEDT),
`+600` for AEST. If the server is unreachable, mute hours fail open on the
device — that is the device's problem, not the server's.

### `repeat` — client → server

Replays the previous answer (text **and** audio) with the same sequence as an
original answer: `state:speaking` → chunked `text` messages + audio frames
(with `level`) → `state:idle`. **The LLM is not re-run.** The ESP32 cannot buffer
an answer locally (10 s of 16 kHz PCM16 is 320 KB against 400 KB of total SRAM),
which is exactly why this is a server round trip.

**Retention policy** (`VoiceConnection._commit_answer`): the server holds
exactly **one** answer — the most recent completed one — as its text chunks plus
the synthesised PCM, bounded by `repeat.max_audio_bytes` (default 2 MiB ≈ 64 s).
The policy is:

* **Replaced** when a new answer completes. It is deliberately *not* cleared the
  instant a new turn *starts*, so the child can still repeat while the next
  question is being processed; a turn that fails or is cancelled does not
  publish a partial answer (the previous one is kept).
* **Cleared on idle timeout**, and the idle-timeout "let's rest" message is
  itself not cached (a clean slate after 5 min of silence).
* **Released with the connection.**
* **Bounded**: an answer whose audio exceeds the cap is not cached at all
  (repeat then reports `nothing_to_repeat`) rather than pinning memory.

If there is no previous answer, the server sends a **non-fatal**
`{"type":"error","value":"nothing_to_repeat","fatal":false}` and stays idle.

### `cancel` — client → server

Stops the current turn and returns to `idle`. **Deliberately different from
`barge_in`**, which stops speaking *and starts listening*; `cancel` just stops.
It works in any phase: mid-utterance (drop the buffered mic audio, discard the
turn), during STT/LLM (cancel the in-flight task, emit no reply), and during
playback (the barge flag halts the audio stream immediately). `barge_in`'s
behaviour is unchanged.

### Kid-safety counting (why this matters)

Both rules are enforced server-side, and both are deliberate:

* **A `repeat` is NOT a new turn.** It re-emits cached bytes; no model runs, no
  new content is generated. Charging it against the 40-turn cap would let a
  curious child exhaust the session by replaying the same answer, and would
  misrepresent "turns" to the parent. `repeat` only *touches* the idle timer.
* **A `cancel` does not leave a dangling session.** The in-flight turn task is
  cancelled and awaited (no orphaned work), the capture buffers are dropped, and
  the phase returns to `idle`. The session context is intentionally *kept* — a
  cancel is a dismissal, not a reset — so the child can immediately ask again.
  A turn cancelled before STT (mid-utterance) consumes no turn at all; a cancel
  during playback cannot un-run the LLM that already produced the answer.

---

## Latency expectations

| Stage | Target |
|---|---|
| Button → first audio frame | < 50 ms |
| Whisper STT (`base`, 3 s utterance) | 300–600 ms |
| LLM first token | 400–1500 ms |
| Piper TTS first sentence | 150–400 ms |
| **Perceived response** | **~1.0–2.5 s** |

Do **not** run this on the Pi Zero 2 W (10–30 s/turn). Use the Mac mini M5 Pro or
any x86 box on the LAN.

---

## Testing

```bash
python -m unittest discover -s tests -v   # 36 unit + protocol tests
python run_selftest.py                     # 35 end-to-end protocol checks
```

`run_selftest.py` starts the real server (in-process, mock backends) and drives a
fake ESP32 through: hello → `time` → `repeat` (no history) → malformed JSON →
speech_start → mic audio → speech_end → streamed text + TTS audio + level
messages → `repeat` (replays the cached answer, LLM not re-run) → `playback_done`,
then a barge-in turn, then `cancel` mid-utterance and `cancel` during playback,
then a second session that hits the turn cap and is closed. It asserts every
message type in the protocol — including `repeat`, `cancel` and `time` — is
exercised, and that TTS frames are exactly 512 samples.

`_standalone_probe.py` additionally starts `voice_server.py` as a *separate
process* on a real port and drives a client through it (a fuller smoke test).
