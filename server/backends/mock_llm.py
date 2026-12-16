"""Mock LLM backend — a tiny canned kid-safe responder.

Streams its reply token-by-token so the server's sentence chunking and
streaming TTS path are exercised exactly as with a real model.
"""

from __future__ import annotations

import asyncio
from typing import AsyncIterator, Dict, List

# Canned replies keyed by a substring of the user's message.  Bilingual.
_CANNED = [
    (("rabbit", "兔子"), "A rabbit's teeth never stop growing. They nibble all day! 🐰"),
    (("cat", "猫"), "Cats have tiny sandpaper tongues. That's how they stay so clean! 🐱"),
    (("space", "太空", "star", "星"), "Space is very quiet, because there is no air to carry sound! 🚀"),
    (("dinosaur", "恐龙"), "Some dinosaurs were as tall as a three-storey building! 🦕"),
    (("你好", "hello", "hi"), "Hello Han! It's lovely to talk with you today. 😊"),
]

_DEFAULT = "That's a great question! Let's find out together, one small step at a time. 🌟"


class MockLLM:
    def __init__(self, default: str = _DEFAULT):
        self._default = default
        self.seen: List[List[Dict[str, str]]] = []

    async def _gen(self, messages: List[Dict[str, str]], system_prompt: str, language: str) -> AsyncIterator[str]:
        self.seen.append(messages)
        last_user = ""
        for m in reversed(messages):
            if m.get("role") == "user":
                last_user = m.get("content", "")
                break
        low = last_user.lower()
        reply = self._default
        for keys, canned in _CANNED:
            if any(k in low for k in keys):
                reply = canned
                break
        for tok in reply.split(" "):
            yield tok + " "
            await asyncio.sleep(0)

    def generate(
        self, messages: List[Dict[str, str]], system_prompt: str, language: str = "en"
    ) -> AsyncIterator[str]:
        return self._gen(messages, system_prompt, language)

    def close(self) -> None:
        pass
