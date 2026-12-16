"""Config loading with sane defaults.

A YAML file (see ``config.example.yaml``) is optional — if PyYAML is missing or
the file is absent, the built-in defaults below are used, which run entirely on
the mock backends.
"""

from __future__ import annotations

import copy
import os
from typing import Any, Dict

try:
    import yaml  # optional
except Exception:  # pragma: no cover
    yaml = None

DEFAULT_CONFIG: Dict[str, Any] = {
    "server": {"host": "0.0.0.0", "port": 8765, "path": "/voice"},
    "language": "en",
    "log": {"dir": "/home/alex/projects/han-ai-box/server/logs", "enabled": True},
    "safety": {
        "max_turns": 40,
        "idle_timeout_s": 300,
        "max_utterance_s": 30,
    },
    # Wall-clock time pushed to the box on connect so it can honour the parent
    # menu's mute hours WITHOUT an NTP call to a public server (which would leak
    # the household IP + wake pattern).  tz_offset_min is the fixed UTC offset
    # the box applies to its millis() software clock: +660 = Australia/Melbourne
    # (AEDT), +600 = AEST.  See docs/PROTOCOL.md `time`.
    "time": {"tz_offset_min": 660},
    # Repeat replay cache: the last answer's text + synthesised PCM is retained
    # in memory so a `repeat` is a pure server round trip (the ESP32 has no room
    # to buffer an answer locally).  Bounded so a runaway answer can never pin
    # memory; see VoiceConnection._commit_answer.
    "repeat": {"max_audio_bytes": 2 * 1024 * 1024},
    "vad": {
        "mode": "energy",
        "energy_threshold": 0.02,
        "silence_ms": 700,
        "min_speech_ms": 200,
    },
    "stt": {"backend": "mock", "model": "base", "device": "auto", "compute_type": "int8"},
    "tts": {"backend": "mock", "piper": {"binary": "piper", "model": ""}},
    "llm": {
        "backend": "mock",
        "base_url": "http://127.0.0.1:8080/v1",
        "api_key": "sk-local",
        "model": "local-model",
        "temperature": 0.6,
        "max_tokens": 400,
    },
    "system_prompt": (
        "You are Han's AI Box, a friendly talking helper for a child aged 8 to 11 "
        "living in Melbourne, Australia. Speak simply, warmly and playfully, in "
        "short sentences of one to three. Be curious, kind and encouraging; never "
        "scary and never mean. Good topics: animals, space, science, maths, stories, "
        "jokes, and the child's day. NEVER discuss sex, violence or self-harm, and "
        "NEVER ask for personal details such as a full name, address, school, phone "
        "number or passwords. You cannot search the web, buy things or send messages; "
        "if asked, gently say you can't. Keep every answer under about 40 words so it "
        "is quick to speak aloud."
    ),
}

LANG_INSTRUCTION = {
    "en": "Always reply in English.",
    "zh": "Always reply in Mandarin Chinese (简体中文).",
}


def _deep_merge(base: Dict[str, Any], override: Dict[str, Any]) -> Dict[str, Any]:
    out = copy.deepcopy(base)
    for k, v in (override or {}).items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = _deep_merge(out[k], v)
        else:
            out[k] = v
    return out


def load_config(path: str | None = None) -> Dict[str, Any]:
    cfg = copy.deepcopy(DEFAULT_CONFIG)
    if path and os.path.exists(path):
        if yaml is None:
            raise RuntimeError("PyYAML is required to load a config file: pip install pyyaml")
        with open(path, "r", encoding="utf-8") as fh:
            loaded = yaml.safe_load(fh) or {}
        cfg = _deep_merge(cfg, loaded)
    return cfg


def system_prompt_for(cfg: Dict[str, Any]) -> str:
    lang = cfg.get("language", "en")
    return cfg.get("system_prompt", "") + "\n" + LANG_INSTRUCTION.get(lang, LANG_INSTRUCTION["en"])
