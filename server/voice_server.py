"""Han's AI Box — LAN-side voice bridge server.

Pipeline:  ESP32 PCM16 mic audio -> (energy VAD) -> STT -> kid-safe LLM -> TTS
-> PCM16 TTS audio -> ESP32.  Everything stays on the LAN.

Run:  python -m voice_server --config config.example.yaml
      (or)  python voice_server.py            # mock backends, runs anywhere

The protocol implemented here is documented in ``docs/PROTOCOL.md``.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import logging
import os
import re
import signal
import sys
import time
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional

# Allow "python voice_server.py" from inside server/ as well as "python -m".
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

try:
    from websockets.asyncio.server import serve as ws_serve
except ImportError as exc:  # pragma: no cover
    raise SystemExit(
        "websockets is required to run the server.  Install it with:\n"
        "    pip install websockets\n"
        f"(import error: {exc})"
    )

from audio_utils import FRAME_BYTES, FRAME_SAMPLES, SAMPLE_RATE, frame_pcm, rms_level
from backends import build_backends
from config import load_config, system_prompt_for
from kid_safety import (
    BREAK_MESSAGES,
    DEFLECTIONS,
    ERROR_MESSAGES,
    IDLE_MESSAGES,
    ContentFilter,
    SessionGuard,
    TranscriptLogger,
    _pick,
)

log = logging.getLogger("han.voice")

# Sentence boundary characters, English and Chinese.
_SENTENCE_END = "。！？!?.\n"


def split_sentences(buf: str) -> List[str]:
    """Split accumulated text into complete sentences; return the remainder? No —
    returns list of *complete* sentences only."""
    out: List[str] = []
    start = 0
    for i, ch in enumerate(buf):
        if ch in _SENTENCE_END:
            piece = buf[start : i + 1].strip()
            if piece:
                out.append(piece)
            start = i + 1
    return out


def _remainder(buf: str) -> str:
    start = 0
    for i, ch in enumerate(buf):
        if ch in _SENTENCE_END:
            start = i + 1
    return buf[start:].strip()


def pop_sentence(buf: str):
    """Return ``(sentence, rest)`` for the first complete sentence in ``buf``
    once more text follows it; otherwise ``None`` (keep waiting)."""
    for i, ch in enumerate(buf):
        if ch in _SENTENCE_END:
            rest = buf[i + 1 :]
            if rest.strip():
                return buf[: i + 1].strip(), rest
            return None  # sentence complete but nothing after it yet
    return None


# --------------------------------------------------------------------------- #
#  Repeat replay cache
#
#  The ESP32 physically cannot buffer an answer locally (10 s of 16 kHz PCM16
#  is 320 KB against 400 KB of total SRAM), so `repeat` is a server round trip.
#  We retain the last answer as a list of (text-chunk, audio-frames) segments,
#  in the exact order they were first emitted, and resend them verbatim — the
#  LLM is NOT re-invoked.
# --------------------------------------------------------------------------- #

@dataclass
class _Segment:
    """One chunked piece of an answer: its display text + synthesised PCM."""
    text: str
    final: bool
    audio: List[bytes] = field(default_factory=list)


@dataclass
class _Answer:
    """A complete, replayable answer."""
    segments: List[_Segment] = field(default_factory=list)

    def text(self) -> str:
        return " ".join(s.text for s in self.segments if s.text).strip()

    def audio_bytes(self) -> int:
        return sum(len(f) for s in self.segments for f in s.audio)

    def is_empty(self) -> bool:
        return not any(s.text or s.audio for s in self.segments)


class VoiceConnection:
    """One connected ESP32 box.  Owns the session state machine + safety guard."""

    def __init__(self, ws, server: "VoiceServer"):
        self.ws = ws
        self.server = server
        self.cfg = server.cfg
        self.guard = SessionGuard(
            max_turns=server.cfg["safety"]["max_turns"],
            idle_timeout_s=server.cfg["safety"]["idle_timeout_s"],
            max_utterance_s=server.cfg["safety"]["max_utterance_s"],
            sample_rate=SAMPLE_RATE,
        )
        self.filter = server.content_filter
        self._last_vbat = None
        self.language = server.cfg.get("language", "en")
        self.logger = TranscriptLogger(
            server.cfg["log"]["dir"], enabled=server.cfg["log"].get("enabled", True)
        )
        self.history: List[Dict[str, str]] = []
        self.phase = "awaiting_hello"
        self.device = "?"
        self.hello: Dict[str, Any] = {}

        # capture state
        self.utterance = bytearray()
        self.capturing = False
        self.speech_active = False
        self.silence_frames = 0
        self._frames_since_speech = 0

        self._turn_task: Optional[asyncio.Task] = None
        self._idle_task: Optional[asyncio.Task] = None
        self._barge = asyncio.Event()
        self._closed = False
        self._idle_announced = False
        self._send_lock = asyncio.Lock()

        # repeat replay cache: the last completed answer, plus the answer being
        # built by the in-flight turn (committed to `_answer` on clean finish).
        self._answer: Optional[_Answer] = None
        self._building: List[_Segment] = []
        self._max_repeat_bytes = int(
            (server.cfg.get("repeat") or {}).get("max_audio_bytes", 2 * 1024 * 1024)
        )

    # ------------------------------------------------------------------ I/O #
    async def send_json(self, obj: Dict[str, Any]) -> None:
        if self._closed:
            return
        async with self._send_lock:
            try:
                await self.ws.send(json.dumps(obj))
            except Exception:
                self._closed = True

    async def send_binary(self, data: bytes) -> None:
        if self._closed:
            return
        async with self._send_lock:
            try:
                await self.ws.send(data)
            except Exception:
                self._closed = True

    async def set_state(self, value: str) -> None:
        self.phase = value
        await self.send_json({"type": "state", "value": value})

    async def send_error(self, value: str, fatal: bool = False) -> None:
        await self.send_json({"type": "error", "value": value, "fatal": fatal})

    # ------------------------------------------------------------- receive #
    async def run(self) -> None:
        log.info("connection open from %s", getattr(self.ws, "remote_address", "?"))
        self._idle_task = asyncio.create_task(self._idle_watchdog())
        try:
            async for message in self.ws:
                if isinstance(message, (bytes, bytearray)):
                    await self._on_binary(bytes(message))
                else:
                    await self._on_text(message)
                if self._closed:
                    break
        except Exception as exc:  # connection error / normal close
            log.info("connection ended: %s", exc)
        finally:
            await self._shutdown()

    async def _on_text(self, message: str) -> None:
        try:
            msg = json.loads(message)
        except json.JSONDecodeError:
            await self.send_error("bad_json", fatal=False)
            return
        mtype = msg.get("type")
        if mtype == "hello":
            await self._on_hello(msg)
        elif mtype == "speech_start":
            self.guard.touch()
            self._idle_announced = False
            if self.phase in ("idle", "listening"):
                self.capturing = True
                self.speech_active = True
                self.utterance = bytearray()
                self.silence_frames = 0
                await self.set_state("listening")
        elif mtype == "speech_end":
            self.guard.touch()
            await self._finalize_utterance(reason="client_speech_end")
        elif mtype == "barge_in":
            await self._on_barge_in()
        elif mtype == "cancel":
            await self._on_cancel()
        elif mtype == "repeat":
            await self._on_repeat()
        elif mtype == "playback_done":
            self.guard.touch()
            if self.phase == "speaking":
                await self.set_state("idle")
        elif mtype == "status":
            # The box senses the battery and reports it every 30 s. Record it in
            # the parent-visible transcript whenever it moves by >=50 mV, so a
            # battery on its way out leaves a trail instead of the box simply
            # going dark one day. Previously this went to debug and was lost.
            vbat = msg.get("vbat_mv")
            if isinstance(vbat, int) and vbat > 0:
                if self._last_vbat is None or abs(vbat - self._last_vbat) >= 50:
                    self._last_vbat = vbat
                    self.logger.log("system", f"battery:{vbat}mV",
                                    rssi=msg.get("rssi"), heap=msg.get("heap"))
            log.debug("status: %s", msg)
            self.guard.touch()
        else:
            log.debug("ignoring unknown text message type=%r", mtype)

    def _battery_note(self) -> str:
        """Tell the model its own battery level.

        The box reports vbat_mv every 30 s, but the model only ever saw the
        static persona - so "how much battery do you have?" was unanswerable
        even though the data was already arriving. A single 18650 is 3.30 V
        empty and 4.20 V full.
        """
        mv = self._last_vbat
        if not mv:
            return ""
        pct = max(0, min(100, int((mv - 3300) * 100 / 900)))
        if pct < 15:
            mood = "nearly empty, so mention gently that a charge would be good"
        elif pct >= 50:
            mood = "plenty of power"
        else:
            mood = "doing fine"
        return (f"\n\nYour own battery reads {mv / 1000.0:.2f} volts, about "
                f"{pct}% full ({mood}). If Han asks how much battery you have, "
                f"answer him in friendly, simple words - never a number without "
                f"explaining it.")

    async def _on_hello(self, msg: Dict[str, Any]) -> None:
        self.device = msg.get("device", "?")
        self.hello = msg
        self.logger.log("system", f"hello device={self.device} fw={msg.get('fw')}")
        log.info("hello from device=%s fw=%s rate=%s", self.device, msg.get("fw"), msg.get("rate"))
        # Push wall-clock time *immediately* after hello so the box can apply
        # mute hours early; it runs a software clock from millis() on this
        # offset and never has to touch a public NTP server.
        await self.send_time()
        await self.set_state("idle")

    async def send_time(self) -> None:
        """Server->client `time` (see docs/PROTOCOL.md).

        Sent on connect, right after hello.  ``tz_offset_min`` is the fixed UTC
        offset (minutes) the box adds to its millis() clock; it is configurable
        because the household observes daylight saving.
        """
        offset_min = int((self.cfg.get("time") or {}).get("tz_offset_min", 660))
        await self.send_json({"type": "time", "epoch": int(time.time()), "tz_offset_min": offset_min})

    async def _on_binary(self, data: bytes) -> None:
        self.guard.touch()
        self._idle_announced = False
        if self.phase == "awaiting_hello":
            await self.send_error("hello_required", fatal=True)
            await self.ws.close()
            return
        if not self.capturing:
            # Auto-start capture on energy (server-authoritative VAD).
            if self.phase == "idle":
                self.capturing = True
                self.speech_active = False
                self.utterance = bytearray()
                await self.set_state("listening")
            else:
                return  # e.g. while speaking; ignore stray audio
        await self._feed_audio(data)

    async def _feed_audio(self, data: bytes) -> None:
        self.utterance.extend(data)
        cfg = self.cfg["vad"]
        thr = cfg.get("energy_threshold", 0.02)
        level = rms_level(data)
        is_speech = level >= thr
        if is_speech:
            self.speech_active = True
            self.silence_frames = 0
        else:
            self.silence_frames += 1
        # Server-authoritative trailing-silence end-of-utterance.
        if self.speech_active:
            silence_ms = self.silence_frames * (FRAME_SAMPLES / SAMPLE_RATE) * 1000.0
            if silence_ms >= cfg.get("silence_ms", 700):
                await self._finalize_utterance(reason="server_vad_silence")

    async def _finalize_utterance(self, reason: str) -> None:
        if not self.capturing or not self.utterance:
            self.capturing = False
            return
        self.capturing = False
        self.speech_active = False
        pcm = bytes(self.utterance)
        self.utterance = bytearray()
        if self._turn_task and not self._turn_task.done():
            return  # already processing
        self._barge.clear()
        self._turn_task = asyncio.create_task(self._run_turn(pcm, reason))

    async def _abort_turn(self) -> None:
        """Cleanly abandon the in-flight turn, in any phase.

        Sets the barge flag (so streaming loops break at the next checkpoint
        even if cancellation has not propagated yet) and cancels + awaits the
        turn task so no orphaned work survives.  Safe to call when idle.
        """
        self._barge.set()
        if self._turn_task and not self._turn_task.done():
            self._turn_task.cancel()
            try:
                await self._turn_task
            except (asyncio.CancelledError, Exception):
                pass

    async def _on_barge_in(self) -> None:
        """Child pressed the button while the box was speaking.

        Abort TTS immediately AND start listening — unchanged from before.
        """
        log.info("barge_in received — aborting current turn, listening")
        await self._abort_turn()
        self.guard.touch()
        self.capturing = True
        self.speech_active = True
        self.utterance = bytearray()
        self.silence_frames = 0
        await self.set_state("listening")

    async def _on_cancel(self) -> None:
        """Stop the current turn and return to IDLE.  Do NOT start listening.

        Deliberately different from ``barge_in``: the child dismissed a
        `thinking` turn, or cancelled mid-utterance, and wants the box quiet —
        not listening.  Works in every phase:
          * mid-utterance: drop the buffered mic audio and discard the turn;
          * during STT/LLM: cancel the in-flight task, emit no reply;
          * during playback: the barge flag stops the audio stream immediately.
        No turn is consumed, and the session context is left intact (this is a
        *dismissal*, not a session reset) — so there is no dangling turn task.
        """
        log.info("cancel received — aborting current turn, returning to idle")
        await self._abort_turn()
        self.capturing = False
        self.speech_active = False
        self.utterance = bytearray()
        self.silence_frames = 0
        self._idle_announced = False
        self.guard.touch()
        await self.set_state("idle")

    async def _on_repeat(self) -> None:
        """Replay the previous answer (text + audio).  Does NOT re-run the LLM.

        A repeat is not a new turn: it must not consume one of the 40 turns, so
        the guard is only *touched* (resets the idle timer), never registered.
        If a turn is somehow in flight, abort it first so the replayed audio
        cannot interleave with freshly streamed audio.
        """
        self.guard.touch()
        self._idle_announced = False
        ans = self._answer
        if ans is None or ans.is_empty():
            log.info("repeat requested but there is no previous answer")
            await self.send_error("nothing_to_repeat", fatal=False)
            if self.phase != "idle":
                await self.set_state("idle")
            return
        # Never let a stale barge flag abort the replay we are about to start.
        if self._turn_task and not self._turn_task.done():
            await self._abort_turn()
        log.info("repeat: replaying cached answer (%d segments, %d audio bytes)",
                 len(ans.segments), ans.audio_bytes())
        self.logger.log("system", "repeat")
        await self._replay(ans)

    async def _replay(self, ans: _Answer) -> None:
        """Resend a cached answer with the same sequence as an original answer:
        state:speaking, chunked `text` messages + audio frames (with `level`
        for the mouth), then state:idle.  No LLM / TTS is invoked."""
        self._barge.clear()
        await self.set_state("speaking")
        lead = float((self.cfg.get("audio") or {}).get("lead_s", 0.40))
        last_level = 0.0
        t_start = time.monotonic()
        sent_samples = 0
        for seg in ans.segments:
            if self._barge.is_set():
                break
            await self.send_json({"type": "text", "value": seg.text, "final": seg.final})
            for frame in seg.audio:
                if self._barge.is_set():
                    break
                await self.send_binary(frame)
                sent_samples += FRAME_SAMPLES
                now = time.monotonic()
                if now - last_level >= 0.05:  # ~20 Hz, same cadence as live
                    await self.send_json({"type": "level", "value": round(rms_level(frame), 3)})
                    last_level = now
                # Same flow control as a live answer, or a replay overflows the
                # box's playback queue and gets truncated just the same.
                ahead = t_start + sent_samples / SAMPLE_RATE - now
                if ahead > lead:
                    await asyncio.sleep(ahead - lead)
        if not self._barge.is_set():
            await self.set_state("idle")

    # ------------------------------------------------- repeat cache bookkeeping #
    def _begin_answer(self) -> None:
        """Start collecting a fresh answer for the repeat cache."""
        self._building = []

    def _commit_answer(self) -> None:
        """Publish the answer built by the turn as the replayable last answer.

        Retention policy: hold exactly one answer.  It is REPLACED when a new
        answer completes (not cleared when a new turn merely *starts*, so the
        child can still repeat while the next question is being processed),
        CLEARED on idle timeout, and released with the connection.  Bounded: an
        answer whose audio exceeds ``repeat.max_audio_bytes`` is not cached
        (repeat then reports nothing_to_repeat) rather than pinning memory.
        """
        segs, self._building = self._building, []
        if not segs:
            return  # nothing spoken this turn — keep the previous answer
        ans = _Answer(segs)
        if ans.audio_bytes() > self._max_repeat_bytes:
            log.warning("answer too large to cache for repeat (%d > %d bytes)",
                        ans.audio_bytes(), self._max_repeat_bytes)
            self._answer = None
            return
        self._answer = ans

    # ------------------------------------------------------------------ turn #
    async def _run_turn(self, pcm: bytes, reason: str) -> None:
        self._begin_answer()
        try:
            await self._turn(pcm, reason)
        except asyncio.CancelledError:
            # barge_in / cancel aborted us — do not publish a partial answer.
            raise
        except Exception as exc:
            log.exception("turn failed: %s", exc)
            await self.send_error("turn_failed", fatal=False)
            await self.set_state("idle")
        else:
            # Publish for `repeat` only if the turn finished cleanly (a barge
            # mid-stream leaves `_barge` set and the answer partial).
            if not self._barge.is_set():
                self._commit_answer()

    async def _turn(self, pcm: bytes, reason: str) -> None:
        await self.set_state("thinking")
        pcm, truncated = self.guard.truncate_utterance(pcm)
        if truncated:
            await self.send_error("utterance_truncated", fatal=False)
        log.info("turn: %d bytes audio (%.2fs), reason=%s", len(pcm), len(pcm) / 2 / SAMPLE_RATE, reason)

        # 1. STT
        try:
            transcript = await asyncio.wait_for(
                self.server.stt.transcribe(pcm, self.language), timeout=20.0
            )
        except asyncio.TimeoutError:
            await self.send_error("stt_timeout", fatal=False)
            await self.set_state("idle")
            return
        transcript = (transcript or "").strip()
        self.logger.log("user", transcript, device=self.device, truncated=truncated)
        log.info("transcript: %r", transcript)
        if not transcript:
            await self.send_error("empty_transcript", fatal=False)
            await self.set_state("idle")
            return

        # 2. Content filter on the INPUT (kid safety, server-side).
        verdict = self.filter.check_input(transcript)
        if not verdict.allowed:
            self.logger.log("system", f"blocked_input:{verdict.category}", matched=verdict.matched)
            log.warning("blocked input category=%s matched=%r", verdict.category, verdict.matched)
            await self._speak_once(_pick(DEFLECTIONS, self.language))
            return

        # 3. Turn cap (kid safety).
        if not self.guard.can_take_turn():
            self.logger.log("system", "turn_cap_reached")
            log.info("turn cap reached (%d) — ending session", self.guard.max_turns)
            await self._speak_once(_pick(BREAK_MESSAGES, self.language))
            await self.ws.close(code=1000, reason="turn_cap")
            return

        # 4. LLM (kid-safe profile / system prompt).
        self.guard.register_turn()
        self.history.append({"role": "user", "content": transcript})
        self.logger.log("assistant_turn", f"turn={self.guard.turns}")
        try:
            reply = await self._stream_reply()
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            log.exception("llm failed: %s", exc)
            await self.send_error("llm_error", fatal=False)
            await self._speak_once(_pick(ERROR_MESSAGES, self.language))
            return
        self.history.append({"role": "assistant", "content": reply})

    async def _stream_reply(self) -> str:
        """Stream sentences from the LLM, filter each, TTS + send as we go.

        A sentence is emitted as soon as we know more text follows it, so the
        first sentence is spoken quickly.  The trailing fragment is emitted at
        the end with ``final=true``.
        """
        system_prompt = self.server.system_prompt + self._battery_note()
        buf = ""
        full: List[str] = []
        final_sent = False
        async for delta in self.server.llm.generate(self.history, system_prompt, self.language):
            if self._barge.is_set():
                break
            buf += delta
            while True:
                piece = pop_sentence(buf)
                if piece is None:
                    break
                sentence, buf = piece
                await self._emit_sentence(sentence, final=False)
                full.append(sentence)
        if not self._barge.is_set():
            rest = buf.strip()
            if rest and re.search(r"\w", rest, re.UNICODE):
                await self._emit_sentence(rest, final=True)
                full.append(rest)
                final_sent = True
            if not final_sent:
                # tell the client the answer is complete
                await self.send_json({"type": "text", "value": "", "final": True})
                # cache the completion marker too, so a replay reproduces the
                # exact original sequence (text chunks -> completion marker).
                self._building.append(_Segment("", True, []))
            await self.set_state("idle")
        return " ".join(full).strip()

    async def _emit_sentence(self, sentence: str, final: bool = False) -> None:
        # Content filter on the OUTPUT too.
        verdict = self.filter.check_output(sentence)
        if not verdict.allowed:
            self.logger.log("system", f"blocked_output:{verdict.category}")
            sentence = _pick(DEFLECTIONS, self.language)
        self.logger.log("assistant", sentence, final=final)
        await self.send_json({"type": "text", "value": sentence, "final": final})
        frames: List[bytes] = []
        await self._play_audio(sentence, collector=frames)
        self._building.append(_Segment(sentence, final, frames))

    async def _speak_once(self, text: str, cache: bool = True) -> None:
        """One-shot message (deflection / break / error / idle): text + audio + idle.

        ``cache`` is False for the idle-timeout message, which must NOT become
        the replayable "last answer" — the retention policy clears the cache on
        idle timeout.
        """
        self.logger.log("assistant", text, final=True)
        await self.send_json({"type": "text", "value": text, "final": True})
        frames: List[bytes] = []
        await self._play_audio(text, collector=frames)
        if cache:
            self._building.append(_Segment(text, True, frames))
        if not self._barge.is_set():
            await self.set_state("idle")

    async def _play_audio(self, text: str, collector: Optional[List[bytes]] = None) -> None:
        """Synthesise ``text`` and stream the PCM frames + level messages.

        ``collector``, when given, receives every frame sent so the caller can
        retain the answer for ``repeat`` without a second synthesis pass.

        Sends are PACED to just ahead of real-time playback. The ESP32 buffers
        only ~1 s of PCM and its receive path uses a zero-timeout xQueueSend,
        so streaming an entire answer as fast as Piper can synthesise it
        overflows the queue and the firmware silently drops the rest of the
        reply - which sounds like the voice is "too fast" and cuts off.
        """
        await self.set_state("speaking")
        lead = float((self.cfg.get("audio") or {}).get("lead_s", 0.40))
        last_level = 0.0
        t_start = time.monotonic()
        sent_samples = 0
        try:
            async for chunk in self.server.tts.synthesize(text, self.language):
                if self._barge.is_set():
                    break
                for frame in frame_pcm(chunk):
                    if self._barge.is_set():
                        break
                    if collector is not None:
                        collector.append(frame)
                    await self.send_binary(frame)
                    sent_samples += FRAME_SAMPLES
                    now = time.monotonic()
                    if now - last_level >= 0.05:  # ~20 Hz
                        await self.send_json({"type": "level", "value": round(rms_level(frame), 3)})
                        last_level = now
                    # Flow control: stay at most `lead` seconds ahead of playback.
                    ahead = t_start + sent_samples / SAMPLE_RATE - now
                    if ahead > lead:
                        await asyncio.sleep(ahead - lead)
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            log.exception("tts failed: %s", exc)
            await self.send_error("tts_error", fatal=False)

    # ------------------------------------------------------------ watchdog #
    async def _idle_watchdog(self) -> None:
        timeout = self.cfg["safety"]["idle_timeout_s"]
        interval = max(1.0, min(15.0, timeout / 4.0))
        try:
            while not self._closed:
                await asyncio.sleep(interval)
                if self.phase in ("listening", "thinking", "speaking"):
                    continue
                if self.guard.is_idle() and not self._idle_announced:
                    log.info("idle timeout (%.0fs) — resetting session", timeout)
                    self.history.clear()
                    # Retention policy: the replay cache is dropped on idle
                    # timeout, and the idle message itself is not cached.
                    self._answer = None
                    self._building = []
                    self.logger.log("system", "idle_timeout")
                    self._idle_announced = True
                    await self._speak_once(_pick(IDLE_MESSAGES, self.language), cache=False)
                    self.guard.touch()
        except asyncio.CancelledError:
            pass

    async def _shutdown(self) -> None:
        self._closed = True
        if self._turn_task and not self._turn_task.done():
            self._barge.set()
            self._turn_task.cancel()
        if self._idle_task and not self._idle_task.done():
            self._idle_task.cancel()
        self.logger.close()
        log.info("connection closed (device=%s, turns=%d)", self.device, self.guard.turns)


class VoiceServer:
    def __init__(self, cfg: Dict[str, Any]):
        self.cfg = cfg
        self.stt, self.tts, self.llm = build_backends(cfg)
        self.system_prompt = system_prompt_for(cfg)
        self.content_filter = ContentFilter()
        # Live connections, in connect order.  Kept mainly for observability and
        # tests (e.g. asserting a `repeat` did not consume a turn).
        self.connections: List["VoiceConnection"] = []

    async def handler(self, ws) -> None:
        path = getattr(getattr(ws, "request", None), "path", "/voice")
        expected = self.cfg["server"].get("path", "/voice")
        if path != expected:
            log.warning("rejecting connection to unexpected path %r", path)
            await ws.close(code=1008, reason="bad_path")
            return
        conn = VoiceConnection(ws, self)
        self.connections.append(conn)
        try:
            await conn.run()
        finally:
            try:
                self.connections.remove(conn)
            except ValueError:
                pass


async def amain(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Han's AI Box voice server")
    parser.add_argument("--config", "-c", default=None, help="path to YAML config")
    parser.add_argument("--host", default=None)
    parser.add_argument("--port", type=int, default=None)
    parser.add_argument("--log-level", default="INFO")
    args = parser.parse_args(argv)

    logging.basicConfig(
        level=getattr(logging, args.log_level.upper(), logging.INFO),
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )
    cfg = load_config(args.config)
    if args.host:
        cfg["server"]["host"] = args.host
    if args.port:
        cfg["server"]["port"] = args.port

    server = VoiceServer(cfg)
    host = cfg["server"]["host"]
    port = cfg["server"]["port"]
    log.info("STT=%s  TTS=%s  LLM=%s  language=%s",
             cfg["stt"]["backend"], cfg["tts"]["backend"], cfg["llm"]["backend"], cfg.get("language"))

    stop = asyncio.Event()

    def _sig(*_a):
        stop.set()

    loop = asyncio.get_running_loop()
    for s in (signal.SIGINT, signal.SIGTERM):
        try:
            loop.add_signal_handler(s, _sig)
        except (NotImplementedError, ValueError):
            pass

    async with ws_serve(server.handler, host, port, max_size=2 * 1024 * 1024) as ws_server:
        log.info("listening on ws://%s:%d%s", host, port, cfg["server"].get("path", "/voice"))
        await stop.wait()
        log.info("shutting down")
        ws_server.close()
        await ws_server.wait_closed()
    return 0


def main() -> int:
    try:
        return asyncio.run(amain())
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
