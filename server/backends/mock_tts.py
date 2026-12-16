"""Mock TTS backend — synthesises a short sine tone as PCM16 @ 16 kHz.

Produces real, non-empty audio so the server's frame chunking, ``level``
messages and the client's playback path are all genuinely exercised.
"""

from __future__ import annotations

import asyncio
from typing import AsyncIterator

from audio_utils import FRAME_BYTES, tone_pcm


class MockTTS:
    def __init__(self, ms_per_char: float = 12.0, freq: float = 220.0):
        self._ms_per_char = ms_per_char
        self._freq = freq
        self.spoken: list[str] = []

    async def _gen(self, text: str, language: str) -> AsyncIterator[bytes]:
        self.spoken.append(text)
        # length proportional to text so different sentences differ in length
        seconds = max(0.08, min(2.0, len(text) * self._ms_per_char / 1000.0))
        pcm = tone_pcm(seconds, freq=self._freq)
        for i in range(0, len(pcm), FRAME_BYTES):
            chunk = pcm[i : i + FRAME_BYTES]
            if len(chunk) < FRAME_BYTES:
                chunk = chunk + b"\x00" * (FRAME_BYTES - len(chunk))
            yield chunk
            await asyncio.sleep(0)

    def synthesize(self, text: str, language: str = "en") -> AsyncIterator[bytes]:
        return self._gen(text, language)

    def close(self) -> None:
        pass
