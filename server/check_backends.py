"""Verify the live (non-mock) backends actually work on this machine.

Parsing config.yaml proves nothing: a backend can be selected, import cleanly,
and still fail on its first real call. This exercises each one for real, and
round-trips Piper's audio back through Whisper as an end-to-end check.

    cd server && ../.venv-tts/bin/python check_backends.py
"""

from __future__ import annotations

import asyncio
import os
import sys
import time
import wave

import config
from backends import build_backends
from backends.piper_tts import apply_pronunciation

WAV_OUT = "logs/piper_check.wav"


async def _drain(aiter) -> bytes:
    return b"".join([chunk async for chunk in aiter])


def _write_wav(path: str, pcm: bytes, rate: int = 16000) -> None:
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)


async def main() -> int:
    cfg = config.load_config("config.yaml")

    print("== selected backends ==")
    for key in ("stt", "tts", "llm"):
        print(f"  {key:4s}: {cfg[key]['backend']}")
    print(f"  tz  : {cfg['time']['tz_offset_min']} min")

    problems: list[str] = []
    stt, tts, llm = build_backends(cfg)

    # ---- TTS: synthesise for real, and prove the pronunciation map is wired in
    text = "Hello, I am Tuobi"
    fixed = apply_pronunciation(text)
    print(f"\n== TTS (piper) ==\n  pronunciation: {text!r} -> {fixed!r}")
    if "Tuobi" in fixed:
        problems.append("pronunciation map did not rewrite 'Tuobi'")

    t0 = time.time()
    pcm = await _drain(tts.synthesize(text))
    dt = time.time() - t0
    print(f"  {len(pcm)} bytes = {len(pcm) / 32000.0:.2f}s audio in {dt:.2f}s")
    if len(pcm) < 3200:
        problems.append("piper produced almost no audio")
    else:
        os.makedirs("logs", exist_ok=True)
        _write_wav(WAV_OUT, pcm)
        print(f"  wrote {WAV_OUT} - listen: should say 'Toby', not 'too-oh-bee'")

    # ---- STT: the real test is that the model loads and transcribes
    print("\n== STT (faster-whisper) ==")
    print("  loading model (first run downloads it) ...")
    t0 = time.time()
    try:
        clip = pcm[: 32000 * 3]          # first ~3 s of the clip above
        got = await stt.transcribe(clip, "en")
        print(f"  round-trip in {time.time() - t0:.1f}s: {got!r}")
        if not got:
            problems.append("whisper returned an empty transcript for known speech")
    except Exception as exc:  # noqa: BLE001 - report anything, never mask it
        problems.append(f"whisper failed: {type(exc).__name__}: {exc}")

    print("\n== LLM (hermes) ==")
    t0 = time.time()
    try:
        sys_prompt = config.system_prompt_for(cfg)
        reply = "".join(
            [
                tok
                async for tok in llm.generate(
                    [{"role": "user", "content": "Say hello to Han in one very short sentence."}],
                    sys_prompt,
                    cfg.get("language", "en"),
                )
            ]
        ).strip()
        print(f"  {time.time() - t0:.1f}s: {reply!r}")
        if not reply:
            problems.append("llm returned an empty reply")
        elif cfg.get("language") == "en" and any("\u4e00" <= ch <= "\u9fff" for ch in reply):
            problems.append("llm replied in Chinese despite language: en "
                            "(system prompt not reaching the model)")
    except Exception as exc:  # noqa: BLE001
        problems.append(f"llm failed: {type(exc).__name__}: {exc}")

    print("\n== result ==")
    if problems:
        for p in problems:
            print(f"  FAIL {p}")
        return 1
    print("  all backends OK")
    return 0


if __name__ == "__main__":
    os.chdir(os.path.dirname(os.path.abspath(__file__)))
    sys.exit(asyncio.run(main()))