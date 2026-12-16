"""A fake ESP32-C3 client + in-process server harness.

Used by both ``run_selftest.py`` and ``tests/test_protocol.py``.  It speaks the
exact wire protocol from ``docs/PROTOCOL.md`` so the server is driven the same
way the real firmware will drive it.
"""

from __future__ import annotations

import asyncio
import json
import os
import sys
from typing import Any, Dict, List, Optional

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from websockets.asyncio.client import connect  # noqa: E402
from websockets.asyncio.server import serve as ws_serve  # noqa: E402

from audio_utils import FRAME_BYTES, tone_pcm  # noqa: E402
from config import load_config  # noqa: E402
from voice_server import VoiceServer  # noqa: E402


class InProcessServer:
    """Runs the real VoiceServer on an ephemeral loopback port."""

    def __init__(self, cfg_overrides: Optional[Dict[str, Any]] = None):
        self.cfg = load_config(None)
        if cfg_overrides:
            self.cfg.update(cfg_overrides)
        self.cfg["server"]["host"] = "127.0.0.1"
        self.port: Optional[int] = None
        self._server = None
        self.voice: Optional[VoiceServer] = None

    async def start(self) -> int:
        vs = VoiceServer(self.cfg)
        self.voice = vs
        self._server = await ws_serve(vs.handler, "127.0.0.1", 0, max_size=2 * 1024 * 1024)
        self.port = self._server.sockets[0].getsockname()[1]
        return self.port

    async def stop(self) -> None:
        if self._server is not None:
            self._server.close()
            await self._server.wait_closed()


class FakeEsp32:
    def __init__(self, port: int, path: str = "/voice", device: str = "han-box-01"):
        self.uri = f"ws://127.0.0.1:{port}{path}"
        self.device = device
        self.ws = None
        # everything the server sent us, in order
        self.states: List[str] = []
        self.texts: List[Dict[str, Any]] = []
        self.levels: List[float] = []
        self.audio: List[bytes] = []
        self.errors: List[Dict[str, Any]] = []
        self.times: List[Dict[str, Any]] = []
        self.events: List[str] = []
        self.seen_types: set = set()

    async def __aenter__(self):
        self.ws = await connect(self.uri, max_size=2 * 1024 * 1024)
        return self

    async def __aexit__(self, *exc):
        if self.ws is not None:
            await self.ws.close()

    # ---- sending ----
    async def send_json(self, obj: Dict[str, Any]) -> None:
        await self.ws.send(json.dumps(obj))

    async def hello(self, fw: str = "0.1.0", rate: int = 16000) -> None:
        await self.send_json({"type": "hello", "device": self.device, "fw": fw, "rate": rate})

    async def send_status(self) -> None:
        await self.send_json({"type": "status", "rssi": -54, "vbat_mv": 3870, "heap": 98232, "uptime_s": 4210})

    async def send_raw_text(self, text: str) -> None:
        await self.ws.send(text)

    async def send_audio(self, pcm: bytes) -> None:
        for i in range(0, len(pcm), FRAME_BYTES):
            chunk = pcm[i : i + FRAME_BYTES]
            if len(chunk) < FRAME_BYTES:
                chunk = chunk + b"\x00" * (FRAME_BYTES - len(chunk))
            await self.ws.send(chunk)

    async def utterance(self, seconds: float = 0.8, amplitude: float = 0.4, with_vad_markers: bool = True) -> None:
        """Send one spoken utterance (loud tone) as 512-sample frames."""
        if with_vad_markers:
            await self.send_json({"type": "speech_start"})
        await self.send_audio(tone_pcm(seconds, freq=300, amplitude=amplitude))
        if with_vad_markers:
            await self.send_json({"type": "speech_end"})

    async def barge_in(self) -> None:
        await self.send_json({"type": "barge_in"})

    async def cancel(self) -> None:
        await self.send_json({"type": "cancel"})

    async def repeat(self) -> None:
        await self.send_json({"type": "repeat"})

    async def playback_done(self) -> None:
        await self.send_json({"type": "playback_done"})

    # ---- receiving ----
    def _handle(self, msg: Any) -> None:
        if isinstance(msg, (bytes, bytearray)):
            self.audio.append(bytes(msg))
            self.seen_types.add("audio_frame")
            return
        try:
            obj = json.loads(msg)
        except Exception:
            return
        t = obj.get("type")
        self.seen_types.add(t)
        if t == "state":
            self.states.append(obj["value"])
        elif t == "text":
            self.texts.append(obj)
        elif t == "level":
            self.levels.append(obj["value"])
        elif t == "error":
            self.errors.append(obj)
        elif t == "time":
            self.times.append(obj)
        self.events.append(t)

    async def recv_one(self, timeout: float = 5.0) -> Optional[Any]:
        try:
            msg = await asyncio.wait_for(self.ws.recv(), timeout=timeout)
        except asyncio.TimeoutError:
            return None
        self._handle(msg)
        return msg

    async def collect_turn(self, timeout: float = 10.0, stop_on=("idle",)) -> None:
        """Read messages until a terminal state is seen (or timeout)."""
        loop = asyncio.get_running_loop()
        deadline = loop.time() + timeout
        while loop.time() < deadline:
            msg = await self.recv_one(timeout=max(0.1, deadline - loop.time()))
            if msg is None:
                break
            if isinstance(msg, (bytes, bytearray)):
                continue
            try:
                obj = json.loads(msg)
            except Exception:
                continue
            if obj.get("type") == "state" and obj.get("value") in stop_on:
                return

    async def wait_for_state(self, value: str, timeout: float = 10.0) -> bool:
        loop = asyncio.get_running_loop()
        deadline = loop.time() + timeout
        if value in self.states:
            return True
        while loop.time() < deadline:
            msg = await self.recv_one(timeout=max(0.1, deadline - loop.time()))
            if msg is None:
                return False
            if isinstance(msg, (bytes, bytearray)):
                continue
            try:
                obj = json.loads(msg)
            except Exception:
                continue
            if obj.get("type") == "state" and obj.get("value") == value:
                return True
        return False

    def reply_text(self) -> str:
        return " ".join(t["value"] for t in self.texts if t.get("value"))


class SlowTTS:
    """A deterministic, *slow* TTS used to make cancel-during-playback race-free.

    Emits a fixed number of 512-sample frames with a delay between them, so a
    test can cancel mid-stream and observe that the stream really stopped.
    """

    def __init__(self, total_frames: int = 60, delay: float = 0.03, freq: float = 220.0):
        self.total_frames = total_frames
        self.delay = delay
        self.freq = freq
        self.spoken: List[str] = []

    async def _gen(self, text: str, language: str):
        self.spoken.append(text)
        for _ in range(self.total_frames):
            yield tone_pcm(512 / 16000.0, freq=self.freq)  # 512 samples = 1 frame
            await asyncio.sleep(self.delay)

    def synthesize(self, text: str, language: str = "en"):
        return self._gen(text, language)

    def close(self) -> None:
        pass
