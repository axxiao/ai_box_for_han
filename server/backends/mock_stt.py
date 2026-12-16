"""Mock STT backend — no heavy dependencies.

It does not really recognise speech; it produces a deterministic transcript so
the rest of the pipeline (safety filter, LLM, TTS, protocol) can be exercised
end to end.  The transcript can be scripted via the ``script`` config so tests
can drive specific safety scenarios.
"""

from __future__ import annotations

import asyncio
from typing import List, Optional


class MockSTT:
    def __init__(self, script: Optional[List[str]] = None, default: str = "What is a fact about rabbits?"):
        self._script: List[str] = list(script) if script else []
        self._default = default
        self._i = 0
        self.calls: List[bytes] = []

    async def transcribe(self, pcm: bytes, language: str = "en") -> str:
        self.calls.append(pcm)
        await asyncio.sleep(0)  # yield, model real async work
        if self._i < len(self._script):
            text = self._script[self._i]
            self._i += 1
            return text
        return self._default

    def close(self) -> None:
        pass
