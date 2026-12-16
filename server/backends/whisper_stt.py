"""Real STT backend: faster-whisper (preferred) or openai-whisper.

Both are OPTIONAL heavy dependencies.  The model is loaded lazily on first use
and inference runs in a thread executor so it never blocks the event loop.

Config keys (under ``stt``):
  engine:        "faster_whisper" | "whisper" | "auto"   (default auto)
  model:         "tiny" | "base" | "small" | "medium" | "large-v3"  (default base)
  device:        "auto" | "cpu" | "cuda"                 (default auto)
  compute_type:  "int8" | "int8_float16" | "float16" | "float32"  (default int8)
"""

from __future__ import annotations

import asyncio
from typing import Optional


class WhisperSTT:
    def __init__(
        self,
        model: str = "base",
        device: str = "auto",
        compute_type: str = "int8",
        engine: str = "auto",
    ):
        self._model_name = model
        self._device = device
        self._compute_type = compute_type
        self._engine = engine
        self._model = None
        self._lock = asyncio.Lock()

    def _load(self):
        if self._model is not None:
            return
        import numpy  # noqa: F401  (required by both engines)

        if self._engine in ("faster_whisper", "auto"):
            try:
                from faster_whisper import WhisperModel

                device = "cpu" if self._device == "auto" else self._device
                self._model = ("faster", WhisperModel(self._model_name, device=device, compute_type=self._compute_type))
                return
            except ImportError:
                if self._engine == "faster_whisper":
                    raise

        import whisper  # openai-whisper

        self._model = ("openai", whisper.load_model(self._model_name))

    def _run(self, pcm: bytes, language: str) -> str:
        import numpy as np

        self._load()
        audio = np.frombuffer(pcm, dtype=np.int16).astype(np.float32) / 32768.0
        kind, model = self._model
        lang = None if language in ("auto", "") else language
        if kind == "faster":
            segments, _info = model.transcribe(audio, language=lang, vad_filter=True)
            return "".join(seg.text for seg in segments).strip()
        result = model.transcribe(audio, language=lang, fp16=False)
        return str(result.get("text", "")).strip()

    async def transcribe(self, pcm: bytes, language: str = "en") -> str:
        async with self._lock:  # whisper is not re-entrant on one model
            loop = asyncio.get_running_loop()
            return await loop.run_in_executor(None, self._run, pcm, language)

    def close(self) -> None:
        self._model = None
