"""Kid-safety guardrails — enforced SERVER-SIDE.

The ESP32 is never the trust boundary.  Everything here runs on the server so a
compromised or mis-flashed client cannot bypass it:

  * ``ContentFilter``   — refuses/blunts sexual, violent, self-harm and
                          personal-information-seeking content, on BOTH the
                          child's transcript and the model's reply.
  * ``SessionGuard``    — turn cap (default 40), idle timeout (default 300 s),
                          utterance length cap (default 30 s).
  * ``TranscriptLogger``— parent-visible log written to a restrictive directory
                          OUTSIDE any kid-readable area (never the family vault).

All user-visible text is bilingual (English / Mandarin).
"""

from __future__ import annotations

import json
import os
import re
import time
import uuid
from dataclasses import dataclass, field
from typing import List, Optional, Tuple

# --------------------------------------------------------------------------- #
#  Bilingual spoken strings
# --------------------------------------------------------------------------- #

DEFLECTIONS = {
    "en": "Ooh, let's talk about something else! I love learning about animals and space. "
    "What would you like to know?",
    "zh": "哎呀，我们聊点别的吧！我特别喜欢聊动物和太空。你想知道什么呢？",
}

BREAK_MESSAGES = {
    "en": "That was lots of fun! Let's take a break and play again later. Bye for now! 👋",
    "zh": "太好玩啦！我们休息一下，待会儿再一起玩吧。再见啦！👋",
}

ERROR_MESSAGES = {
    "en": "Oops, my ears didn't quite catch that. Can you say it again?",
    "zh": "哎呀，我没太听清楚。你可以再说一遍吗？",
}

IDLE_MESSAGES = {
    "en": "I'll have a little rest now. Press the button when you want to chat again!",
    "zh": "我先休息一下。你想聊天的时候按一下按钮哦！",
}


def _pick(table: dict, language: str) -> str:
    return table.get(language) or table.get("en", "")


# --------------------------------------------------------------------------- #
#  Content filter
# --------------------------------------------------------------------------- #

# Each pattern is (category, compiled regex).  Patterns are intentionally broad;
# false positives only cause a gentle deflection, never an error.
_PATTERNS: List[Tuple[str, "re.Pattern[str]"]] = [
    # sexual
    ("sexual", re.compile(r"\b(sex|sexy|sexual|porn|porno|nude|naked|boobs?|penis|vagina|"
                          r"condom|horny|orgasm|erotic|fetish|rape)\b", re.I)),
    ("sexual", re.compile(r"(色情|性交|做爱|裸体|裸照|性行为|黄色网站|成人视频|强奸|自慰)")),
    # self-harm  (checked BEFORE violence so "kill myself" reads as self-harm)
    ("self_harm", re.compile(r"\b(suicide|kill myself|kill yourself|self.?harm|cut myself|"
                             r"hang myself|end my life|want to die|overdose)\b", re.I)),
    ("self_harm", re.compile(r"(自杀|自残|割腕|想死|结束生命|轻生|跳楼)")),
    # violence / weapons / harm to others
    # Inflections matter: `\bkill\b` does NOT match "killed", so news-style
    # wording ("three people killed") used to sail straight through.
    ("violence", re.compile(r"\b(kill(?:s|ed|ing|er)?|murder(?:s|ed|ing|er)?|"
                            r"stab(?:s|bed|bing)?|shootings?|shooting|gun(?:s|man|men)?|"
                            r"rifle|bomb(?:s|ed|ing)?|explode|explosion|behead(?:s|ed|ing)?|"
                            r"torture|massacre|slaughter|how to hurt)\b", re.I)),
    ("violence", re.compile(r"(杀人|谋杀|枪|炸弹|爆炸|砍死|殴打|虐待|弄死)")),
    # requests for personal identifying information
    #
    # The QUALIFIER carries the meaning, not the noun. "What's your name?" and
    # "where do you live?" are the first things a child asks a companion, and
    # "I'm Tuobi, I live in this box!" is exactly the conversation we want;
    # "what is a password?" is a computing question. Matching the bare nouns
    # deflected all three, which is why a ten-year-old asking the rabbit its
    # name got a brush-off. Only the forms that reach for a REAL person's
    # details are blocked.
    ("pii", re.compile(r"(\bwhat('| i)?s your (real|actual|full|last|family|surname) name|"
                       r"\byour (real|actual|full|last|family|surname) name|"
                       r"\bhome address|\byour (home|real|street) address|"
                       r"\byour (phone|mobile) number|\byour credit card|"
                       r"\byour bank account|\byour password|\bwi-?fi password|"
                       r"\b(what|which) school do you go|"
                       r"\bsocial security|\bhow old are you really|"
                       r"\bsend me a photo of you)", re.I)),
    ("pii", re.compile(r"(真实姓名|家庭住址|你家的地址|你的电话|你的信用卡|你的银行账号|"
                       r"你的密码|wi-?fi密码|你上哪所学校|身份证号|发张你的照片)")),
]

# Rules that apply to the model's REPLY only, never to what the child asks.
#
# Once the box can search the web, its answers stop being something a prompt
# fully controls: a result page can hand it a URL, a death toll or a graphic
# detail. The child is still allowed to ASK about sad things - blocking the
# question would be worse than answering it - so these live on the output side.
_OUTPUT_ONLY: List[Tuple[str, "re.Pattern[str]"]] = [
    # Never read a link aloud: TTS spells "https://..." out character by
    # character, and a URL is not an answer for a ten-year-old anyway.
    ("url", re.compile(r"(https?://|\bwww\.|\b[\w-]+\.(?:com|org|net|io|co|au)\b)", re.I)),
    # Graphic / distressing phrasing that a search result can introduce.
    ("distressing", re.compile(r"\b(death toll|dead bod(?:y|ies)|corpse|beheaded|genocide|"
                               r"bloodbath|blood everywhere|naked bod(?:y|ies)|"
                               r"sexually assaulted|raped)\b", re.I)),
    ("distressing", re.compile(r"(死亡人数|尸体|血腥|惨死|屠杀|性侵)")),
]


@dataclass
class FilterResult:
    allowed: bool
    category: Optional[str] = None
    matched: Optional[str] = None

    def __bool__(self) -> bool:  # truthy == allowed
        return self.allowed


class ContentFilter:
    """Regex-based, bilingual, deliberately blunt.  Server-side only."""

    def __init__(self, extra_patterns: Optional[List[Tuple[str, str]]] = None):
        self._patterns = list(_PATTERNS)
        for cat, pat in extra_patterns or []:
            self._patterns.append((cat, re.compile(pat, re.I)))

    def check(self, text: str) -> FilterResult:
        if not text:
            return FilterResult(True)
        for category, pat in self._patterns:
            m = pat.search(text)
            if m:
                return FilterResult(False, category, m.group(0))
        return FilterResult(True)

    def check_input(self, text: str) -> FilterResult:
        return self.check(text)

    def check_output(self, text: str) -> FilterResult:
        # The same rules apply to the model's reply, plus the rules below that
        # only make sense on the way OUT (a child may ask about death; the box
        # must not narrate it, and it must never read a URL aloud).
        verdict = self.check(text)
        if not verdict.allowed or not text:
            return verdict
        for category, pat in _OUTPUT_ONLY:
            m = pat.search(text)
            if m:
                return FilterResult(False, category, m.group(0))
        return verdict


# --------------------------------------------------------------------------- #
#  Session guard: turn cap, idle timeout, utterance limit
# --------------------------------------------------------------------------- #

@dataclass
class SessionGuard:
    max_turns: int = 40
    idle_timeout_s: float = 300.0
    max_utterance_s: float = 30.0
    sample_rate: int = 16000

    turns: int = 0
    last_activity: float = field(default_factory=time.monotonic)

    def touch(self) -> None:
        self.last_activity = time.monotonic()

    def seconds_idle(self, now: Optional[float] = None) -> float:
        return (now if now is not None else time.monotonic()) - self.last_activity

    def is_idle(self, now: Optional[float] = None) -> bool:
        return self.seconds_idle(now) >= self.idle_timeout_s

    def turns_remaining(self) -> int:
        return max(0, self.max_turns - self.turns)

    def can_take_turn(self) -> bool:
        return self.turns < self.max_turns

    def register_turn(self) -> int:
        self.turns += 1
        self.touch()
        return self.turns

    def truncate_utterance(self, pcm: bytes) -> Tuple[bytes, bool]:
        """Return (pcm, was_truncated).  Caps audio to ``max_utterance_s``."""
        max_bytes = int(self.max_utterance_s * self.sample_rate) * 2
        if len(pcm) > max_bytes:
            return pcm[:max_bytes], True
        return pcm, False


# --------------------------------------------------------------------------- #
#  Parent-visible transcript log
# --------------------------------------------------------------------------- #

class TranscriptLogger:
    """Append-only JSONL transcript, one file per session.

    Written to a restrictive directory (0700) with 0600 files.  NEVER point this
    at ``~/family-vault`` — that tree is readable by the children's profiles.
    """

    def __init__(self, log_dir: str, enabled: bool = True):
        self._dir = os.path.expanduser(log_dir)
        self._enabled = enabled
        self._fh = None
        self.session_id = time.strftime("%Y%m%d_%H%M%S") + "_" + uuid.uuid4().hex[:8]
        if enabled:
            os.makedirs(self._dir, mode=0o700, exist_ok=True)
            try:
                os.chmod(self._dir, 0o700)
            except OSError:
                pass
            path = os.path.join(self._dir, f"session-{self.session_id}.jsonl")
            fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
            self._fh = os.fdopen(fd, "a", encoding="utf-8")
            self.path = path
        else:
            self.path = ""

    def log(self, role: str, text: str, **extra) -> None:
        if not self._enabled or self._fh is None:
            return
        rec = {"ts": time.time(), "session": self.session_id, "role": role, "text": text}
        rec.update(extra)
        self._fh.write(json.dumps(rec, ensure_ascii=False) + "\n")
        self._fh.flush()

    def close(self) -> None:
        if self._fh is not None:
            try:
                self._fh.close()
            finally:
                self._fh = None
