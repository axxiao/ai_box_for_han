"""Real TTS backend: Piper (https://github.com/rhasspy/piper).

Runs the ``piper`` CLI, feeds it a sentence on stdin and reads raw 16-bit mono
PCM from stdout, resampling to the project's fixed 16 kHz rate.

Config keys (under ``tts.piper``):
  binary:      path/name of the piper executable (default "piper")
  model:       path to the voice ``.onnx`` file (e.g. en_US-lessac-medium.onnx)
  sample_rate: optional override; otherwise read from the ``.onnx.json`` sidecar
  speaker:     optional integer speaker id for multi-speaker voices
"""

from __future__ import annotations

import asyncio
import json
import os
import re
import shutil
from typing import AsyncIterator, Optional

from audio_utils import SAMPLE_RATE, frame_pcm, resample_pcm16

# Names Piper's phonemiser mangles. Verified against PiperVoice.phonemize():
#   "Tuobi" -> tʃ uː ˈoʊ b aɪ    (wrong - reads as "too-oh-bee")
#   "Toby"  -> t ˈoʊ b i         (the intended pronunciation)
# Applied to every utterance so the assistant says her own name correctly when
# the model happens to mention it.
PRONUNCIATION = {"Tuobi": "Toby"}

_PRON_LOWER = {k.lower(): v for k, v in PRONUNCIATION.items()}
_PRON_RE = re.compile(
    r"\b(" + "|".join(re.escape(k) for k in _PRON_LOWER) + r")\b", re.IGNORECASE
)


def apply_pronunciation(text: str) -> str:
    """Rewrite names in PRONUNCIATION, whole words only, any case."""
    return _PRON_RE.sub(lambda m: _PRON_LOWER[m.group(0).lower()], text)


class PiperTTS:
    def __init__(
        self,
        binary: str = "piper",
        model: str = "",
        sample_rate: Optional[int] = None,
        speaker: Optional[int] = None,
        length_scale: Optional[float] = None,
    ):
        self._binary = binary
        self._model = model
        self._sample_rate = sample_rate or self._read_sidecar_rate(model) or 22050
        self._speaker = speaker
        # Piper synthesises noticeably faster than natural speech at the
        # default 1.0 (~20 characters/second, where conversational English is
        # ~15). Anything > 1.0 stretches the phonemes and slows it down.
        self._length_scale = length_scale

    @staticmethod
    def _read_sidecar_rate(model: str) -> Optional[int]:
        for cand in (model + ".json", os.path.splitext(model)[0] + ".onnx.json"):
            try:
                with open(cand, "r", encoding="utf-8") as fh:
                    cfg = json.load(fh)
                rate = cfg.get("audio", {}).get("sample_rate")
                if rate:
                    return int(rate)
            except Exception:
                continue
        return None

    def _check(self) -> None:
        if not self._model:
            raise RuntimeError("piper.tts.piper.model is not configured (path to the .onnx voice)")
        if shutil.which(self._binary) is None and not os.path.exists(self._binary):
            raise RuntimeError(f"piper binary not found: {self._binary!r}")
        if not os.path.exists(self._model):
            raise RuntimeError(f"piper voice model not found: {self._model!r}")

    async def _gen(self, text: str, language: str) -> AsyncIterator[bytes]:
        self._check()
        cmd = [self._binary, "--model", self._model, "--output_raw"]
        if self._speaker is not None:
            cmd += ["--speaker", str(self._speaker)]
        if self._length_scale:
            cmd += ["--length-scale", f"{self._length_scale:g}"]
        proc = await asyncio.create_subprocess_exec(
            *cmd,
            stdin=asyncio.subprocess.PIPE,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL,
        )
        proc.stdin.write((apply_pronunciation(text.strip()) + "\n").encode("utf-8"))
        await proc.stdin.drain()
        proc.stdin.close()
        raw = await proc.stdout.read()
        await proc.wait()
        if self._sample_rate != SAMPLE_RATE:
            raw = resample_pcm16(raw, self._sample_rate, SAMPLE_RATE)
        for frame in frame_pcm(raw):
            yield frame

    def synthesize(self, text: str, language: str = "en") -> AsyncIterator[bytes]:
        return self._gen(text, language)

    def close(self) -> None:
        pass
