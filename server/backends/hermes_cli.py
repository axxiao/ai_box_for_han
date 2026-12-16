"""Optional LLM backend: drive the local ``hermes`` CLI one-shot.

This lets the box talk to a real Hermes agent *profile* (e.g. ``han``) directly,
instead of going through an OpenAI-compatible endpoint.  It is a convenience
backend — the recommended production path is still an OpenAI-compatible server
(``llm.backend: openai``) pointed at a local model or at ``hermes proxy``.

Config keys (under ``llm``):
  binary:   path to the hermes executable (default "hermes")
  profile:  Hermes profile to run under (default "han")  -> HERMES_SESSION_PROFILE
  timeout:  seconds to allow one turn

NOTE: this shells out to an external agent and is NOT exercised by the bundled
self-test (which uses the mock backends). Treat it as best-effort glue.
"""

from __future__ import annotations

import asyncio
import os
import shutil
from typing import AsyncIterator, Dict, List


class HermesCliLLM:
    def __init__(self, binary: str = "hermes", profile: str = "han", timeout: float = 120.0):
        self._binary = binary
        self._profile = profile
        self._timeout = timeout

    def _check(self) -> None:
        if shutil.which(self._binary) is None and not os.path.exists(self._binary):
            raise RuntimeError(f"hermes binary not found: {self._binary!r}")

    @staticmethod
    def _compose(messages, system_prompt: str) -> str:
        """Build the one-shot prompt.

        A one-shot CLI has no session memory of its own, and the server is the
        trust boundary (see README "Safety model"), so the kid-safety prompt and
        the language instruction MUST travel with the request. Passing only the
        last user message silently dropped both - which is how an `en` box
        answered in Chinese.
        """
        bits = []
        if system_prompt and system_prompt.strip():
            bits.append(system_prompt.strip())
        history = [
            m for m in (messages or []) if m.get("role") in ("user", "assistant")
        ]
        for m in history[-6:]:                    # a few turns of context
            who = "Han" if m.get("role") == "user" else "You"
            bits.append(f"{who}: {str(m.get('content', '')).strip()}")
        bits.append("Reply as the box, in one to three short spoken sentences.")
        return "\n\n".join(bits)

    async def _gen(self, messages, system_prompt, language) -> AsyncIterator[str]:
        self._check()
        prompt = self._compose(messages, system_prompt)
        env = dict(os.environ)
        env["HERMES_SESSION_PROFILE"] = self._profile
        env["HERMES_PROFILE"] = self._profile
        proc = await asyncio.create_subprocess_exec(
            self._binary,
            "-z",
            prompt,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL,
            env=env,
        )
        try:
            out, _ = await asyncio.wait_for(proc.communicate(), timeout=self._timeout)
        except asyncio.TimeoutError:
            proc.kill()
            yield "Hmm, that one took me too long. Let's try something else!"
            return
        text = (out or b"").decode("utf-8", "replace").strip() or "I'm not sure what to say."
        for tok in text.split(" "):
            yield tok + " "

    def generate(self, messages, system_prompt, language="en") -> AsyncIterator[str]:
        return self._gen(messages, system_prompt, language)

    def close(self) -> None:
        pass
