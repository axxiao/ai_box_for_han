"""Backend interfaces for the Han AI Box voice server.

Every STT / TTS / LLM backend implements one of these small protocols, so the
server core never imports a heavy dependency directly.  The server only ever
talks to these interfaces, which is what makes the whole pipeline testable with
the zero-dependency mock backends in this package.

Audio contract (fixed across the whole project):
  * PCM16, little-endian, signed, mono
  * 16000 Hz sample rate
  * 512 samples (1024 bytes) per WebSocket frame == 32 ms
"""

from __future__ import annotations

from typing import AsyncIterator, Dict, List, Protocol, runtime_checkable

SAMPLE_RATE = 16000
FRAME_SAMPLES = 512
FRAME_BYTES = FRAME_SAMPLES * 2  # 16-bit mono


@runtime_checkable
class STTBackend(Protocol):
    """Speech-to-text.  Takes raw PCM16 @ 16 kHz, returns the transcript."""

    async def transcribe(self, pcm: bytes, language: str = "en") -> str:
        ...

    def close(self) -> None:
        ...


@runtime_checkable
class TTSBackend(Protocol):
    """Text-to-speech.  Yields raw PCM16 @ 16 kHz chunks (any length)."""

    def synthesize(self, text: str, language: str = "en") -> AsyncIterator[bytes]:
        ...

    def close(self) -> None:
        ...


@runtime_checkable
class LLMBackend(Protocol):
    """Chat backend.  Streams text deltas for the assistant reply."""

    def generate(
        self,
        messages: List[Dict[str, str]],
        system_prompt: str,
        language: str = "en",
    ) -> AsyncIterator[str]:
        ...

    def close(self) -> None:
        ...
