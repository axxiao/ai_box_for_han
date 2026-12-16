"""Small audio helpers shared by the server and the real backends.

numpy is used when available (it makes resampling and level metering cheap) but
every function here has a pure-stdlib fallback, so the server runs with no heavy
dependencies at all.
"""

from __future__ import annotations

import array
import math
from typing import Iterable, Iterator, List

try:  # optional fast path
    import numpy as _np
except Exception:  # pragma: no cover - exercised only when numpy is absent
    _np = None

SAMPLE_RATE = 16000
FRAME_SAMPLES = 512
FRAME_BYTES = FRAME_SAMPLES * 2


def has_numpy() -> bool:
    return _np is not None


def frame_pcm(pcm: bytes, frame_bytes: int = FRAME_BYTES) -> Iterator[bytes]:
    """Split a PCM16 byte string into fixed-size frames (last one padded)."""
    for i in range(0, len(pcm), frame_bytes):
        chunk = pcm[i : i + frame_bytes]
        if len(chunk) < frame_bytes:
            chunk = chunk + b"\x00" * (frame_bytes - len(chunk))
        yield chunk


def rms_level(pcm: bytes) -> float:
    """Return the RMS of PCM16 samples normalised to 0.0-1.0.

    Used both for the mouth-animation ``level`` messages and for the
    authoritative energy VAD.
    """
    if not pcm:
        return 0.0
    if _np is not None:
        a = _np.frombuffer(pcm, dtype=_np.int16).astype(_np.float32)
        if a.size == 0:
            return 0.0
        rms = float(_np.sqrt(_np.mean(a * a))) / 32768.0
        return min(1.0, rms)

    samples = array.array("h")
    samples.frombytes(pcm[: len(pcm) - (len(pcm) % 2)])
    if len(samples) == 0:
        return 0.0
    acc = 0.0
    for s in samples:
        acc += float(s) * float(s)
    rms = math.sqrt(acc / len(samples)) / 32768.0
    return min(1.0, rms)


def duration_s(pcm: bytes, sample_rate: int = SAMPLE_RATE) -> float:
    n = len(pcm) // 2
    return n / float(sample_rate)


def silence_pcm(seconds: float, sample_rate: int = SAMPLE_RATE) -> bytes:
    n = int(seconds * sample_rate)
    return b"\x00\x00" * n


def tone_pcm(
    seconds: float,
    freq: float = 220.0,
    sample_rate: int = SAMPLE_RATE,
    amplitude: float = 0.2,
) -> bytes:
    """A simple sine tone as PCM16 — handy for mock TTS / test fixtures."""
    n = int(seconds * sample_rate)
    amp = int(max(0.0, min(1.0, amplitude)) * 32767)
    out = bytearray()
    for i in range(n):
        v = int(amp * math.sin(2 * math.pi * freq * i / sample_rate))
        out += int(v).to_bytes(2, "little", signed=True)
    return bytes(out)


def resample_pcm16(pcm: bytes, src_rate: int, dst_rate: int) -> bytes:
    """Linear-interpolation resample of mono PCM16.  Identity if rates equal."""
    if src_rate == dst_rate or not pcm:
        return pcm

    if _np is not None:
        a = _np.frombuffer(pcm, dtype=_np.int16).astype(_np.float32)
        if a.size == 0:
            return b""
        n_out = int(round(a.size * dst_rate / src_rate))
        if n_out <= 0:
            return b""
        x_old = _np.arange(a.size, dtype=_np.float32)
        x_new = _np.linspace(0, a.size - 1, n_out, dtype=_np.float32)
        b = _np.interp(x_new, x_old, a)
        return _np.clip(_np.round(b), -32768, 32767).astype(_np.int16).tobytes()

    samples = array.array("h")
    samples.frombytes(pcm[: len(pcm) - (len(pcm) % 2)])
    n_in = len(samples)
    if n_in == 0:
        return b""
    n_out = int(round(n_in * dst_rate / src_rate))
    out = array.array("h")
    for i in range(n_out):
        pos = i * (n_in - 1) / max(1, n_out - 1)
        i0 = int(math.floor(pos))
        i1 = min(n_in - 1, i0 + 1)
        frac = pos - i0
        v = samples[i0] * (1 - frac) + samples[i1] * frac
        out.append(int(max(-32768, min(32767, round(v)))))
    return out.tobytes()
