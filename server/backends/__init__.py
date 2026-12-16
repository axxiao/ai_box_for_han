"""Backend package + factory.

``build_backends(config)`` reads a config dict and returns ``(stt, tts, llm)``.
Every backend is selected by name; the mocks require no heavy dependencies so
the server always runs, even on a bare Python install.
"""

from __future__ import annotations

from typing import Any, Dict, Tuple

from .base import FRAME_BYTES, FRAME_SAMPLES, SAMPLE_RATE, LLMBackend, STTBackend, TTSBackend

__all__ = [
    "SAMPLE_RATE",
    "FRAME_SAMPLES",
    "FRAME_BYTES",
    "STTBackend",
    "TTSBackend",
    "LLMBackend",
    "build_backends",
]


def _stt(cfg: Dict[str, Any]) -> STTBackend:
    name = cfg.get("backend", "mock")
    if name == "mock":
        from .mock_stt import MockSTT

        return MockSTT(script=cfg.get("script"), default=cfg.get("default", "What is a fact about rabbits?"))
    if name in ("faster_whisper", "whisper", "auto"):
        from .whisper_stt import WhisperSTT

        return WhisperSTT(
            model=cfg.get("model", "base"),
            device=cfg.get("device", "auto"),
            compute_type=cfg.get("compute_type", "int8"),
            engine=name if name != "auto" else cfg.get("engine", "auto"),
        )
    raise ValueError(f"unknown stt backend: {name!r}")


def _tts(cfg: Dict[str, Any]) -> TTSBackend:
    name = cfg.get("backend", "mock")
    if name == "mock":
        from .mock_tts import MockTTS

        return MockTTS(freq=cfg.get("freq", 220.0))
    if name == "piper":
        from .piper_tts import PiperTTS

        p = cfg.get("piper", {}) or {}
        return PiperTTS(
            binary=p.get("binary", "piper"),
            model=p.get("model", ""),
            sample_rate=p.get("sample_rate"),
            speaker=p.get("speaker"),
            length_scale=p.get("length_scale"),
        )
    raise ValueError(f"unknown tts backend: {name!r}")


def _llm(cfg: Dict[str, Any]) -> LLMBackend:
    name = cfg.get("backend", "mock")
    if name == "mock":
        from .mock_llm import MockLLM

        return MockLLM(default=cfg.get("default", MockLLM()._default))
    if name == "openai":
        from .openai_llm import OpenAICompatLLM

        return OpenAICompatLLM(
            base_url=cfg.get("base_url", "http://127.0.0.1:8080/v1"),
            api_key=cfg.get("api_key", "sk-local"),
            model=cfg.get("model", "local-model"),
            temperature=cfg.get("temperature", 0.6),
            max_tokens=cfg.get("max_tokens", 400),
            timeout=cfg.get("timeout", 60.0),
        )
    if name == "hermes":
        from .hermes_cli import HermesCliLLM

        return HermesCliLLM(
            binary=cfg.get("binary", "hermes"),
            profile=cfg.get("profile", "han"),
            timeout=cfg.get("timeout", 120.0),
        )
    raise ValueError(f"unknown llm backend: {name!r}")


def build_backends(config: Dict[str, Any]) -> Tuple[STTBackend, TTSBackend, LLMBackend]:
    return _stt(config.get("stt", {}) or {}), _tts(config.get("tts", {}) or {}), _llm(config.get("llm", {}) or {})
