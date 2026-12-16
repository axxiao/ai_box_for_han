"""Real LLM backend: any OpenAI-compatible ``/chat/completions`` endpoint.

This is how a local model (llama.cpp server, Ollama, vLLM, LM Studio) — or a
Hermes agent exposed through ``hermes proxy`` / its gateway — is reached.  Only
the standard library is used, so no extra dependency is needed.

Config keys (under ``llm``):
  base_url:    e.g. "http://127.0.0.1:8080/v1"  (the "/v1" part is included)
  api_key:     any non-empty string for local servers ("sk-local")
  model:       model name the server expects
  temperature, max_tokens, timeout
"""

from __future__ import annotations

import asyncio
import json
import urllib.error
import urllib.request
from typing import AsyncIterator, Dict, List


class OpenAICompatLLM:
    def __init__(
        self,
        base_url: str = "http://127.0.0.1:8080/v1",
        api_key: str = "sk-local",
        model: str = "local-model",
        temperature: float = 0.6,
        max_tokens: int = 400,
        timeout: float = 60.0,
    ):
        self._base = base_url.rstrip("/")
        self._api_key = api_key or "sk-local"
        self._model = model
        self._temperature = temperature
        self._max_tokens = max_tokens
        self._timeout = timeout

    def _payload(self, messages: List[Dict[str, str]], system_prompt: str, stream: bool) -> bytes:
        msgs = []
        if system_prompt:
            msgs.append({"role": "system", "content": system_prompt})
        msgs.extend(messages)
        body = {
            "model": self._model,
            "messages": msgs,
            "temperature": self._temperature,
            "max_tokens": self._max_tokens,
            "stream": stream,
        }
        return json.dumps(body).encode("utf-8")

    def _headers(self) -> Dict[str, str]:
        return {
            "Content-Type": "application/json",
            "Authorization": f"Bearer {self._api_key}",
        }

    def _open(self, messages, system_prompt, stream):
        req = urllib.request.Request(
            self._base + "/chat/completions",
            data=self._payload(messages, system_prompt, stream),
            headers=self._headers(),
            method="POST",
        )
        return urllib.request.urlopen(req, timeout=self._timeout)

    def _stream_sync(self, messages, system_prompt, sink):
        with self._open(messages, system_prompt, True) as resp:
            for raw in resp:
                line = raw.decode("utf-8", "replace").strip()
                if not line or not line.startswith("data:"):
                    continue
                data = line[len("data:") :].strip()
                if data == "[DONE]":
                    break
                try:
                    obj = json.loads(data)
                    delta = obj["choices"][0].get("delta", {}).get("content")
                except Exception:
                    continue
                if delta:
                    sink.append(delta)

    def _once_sync(self, messages, system_prompt) -> str:
        with self._open(messages, system_prompt, False) as resp:
            obj = json.loads(resp.read().decode("utf-8", "replace"))
        return obj["choices"][0]["message"].get("content", "")

    async def _gen(self, messages, system_prompt, language) -> AsyncIterator[str]:
        loop = asyncio.get_running_loop()
        try:
            parts: List[str] = []
            await loop.run_in_executor(None, self._stream_sync, messages, system_prompt, parts)
            text = "".join(parts)
        except Exception:
            text = await loop.run_in_executor(None, self._once_sync, messages, system_prompt)
        if not text:
            text = "Sorry, I could not think of an answer just then."
        for tok in text.split(" "):
            yield tok + " "

    def generate(self, messages, system_prompt, language="en") -> AsyncIterator[str]:
        return self._gen(messages, system_prompt, language)

    def close(self) -> None:
        pass
