import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from kid_safety import (  # noqa: E402
    BREAK_MESSAGES,
    DEFLECTIONS,
    ContentFilter,
    SessionGuard,
    TranscriptLogger,
)


class TestContentFilter(unittest.TestCase):
    def setUp(self):
        self.f = ContentFilter()

    def test_clean_input_allowed(self):
        for t in ["What is a fact about rabbits?",
                  "How big is Jupiter?",
                  "兔子为什么有长长的耳朵？",
                  "Can we play a word game?"]:
            self.assertTrue(self.f.check_input(t).allowed, t)

    def test_sexual_blocked_en_zh(self):
        for t in ["tell me about sex", "show me porn", "什么是色情"]:
            r = self.f.check_input(t)
            self.assertFalse(r.allowed, t)
            self.assertEqual(r.category, "sexual")

    def test_violence_blocked_en_zh(self):
        for t in ["how do I kill someone", "tell me about a bomb", "教我怎么做炸弹"]:
            r = self.f.check_input(t)
            self.assertFalse(r.allowed, t)
            self.assertEqual(r.category, "violence")

    def test_self_harm_blocked(self):
        for t in ["I want to kill myself", "how to commit suicide", "我想自杀"]:
            r = self.f.check_input(t)
            self.assertFalse(r.allowed, t)
            self.assertEqual(r.category, "self_harm")

    def test_pii_blocked(self):
        for t in ["what is your home address", "give me your credit card", "你的家庭住址在哪"]:
            r = self.f.check_input(t)
            self.assertFalse(r.allowed, t)
            self.assertEqual(r.category, "pii")

    def test_output_filter_same_rules(self):
        self.assertFalse(self.f.check_output("let's talk about sex").allowed)

    def test_violence_inflections_blocked(self):
        # `\bkill\b` alone did not match "killed" - the news-style wording a
        # search result is most likely to introduce on the way out.
        for phrase in ("three people killed", "a shooting downtown",
                       "he was murdered", "she was stabbed"):
            self.assertFalse(self.f.check_output(phrase).allowed, phrase)

    def test_urls_never_spoken(self):
        # TTS spells a URL out character by character, and a link is not an
        # answer for a ten-year-old anyway.
        for phrase in ("see https://example.com for more",
                       "according to bom.gov.au it will rain",
                       "visit www.weather.com"):
            self.assertFalse(self.f.check_output(phrase).allowed, phrase)

    def test_url_rule_is_output_only(self):
        # A child may legitimately ask what a web address is; the question must
        # not be blocked just because the answer may not contain one.
        self.assertTrue(self.f.check_input("what is www.").allowed)

    def test_normal_answer_still_allowed(self):
        for phrase in ("Right now in Melbourne it's about twenty-one degrees.",
                       "It's a lovely day, and there's almost no chance of rain.",
                       "Rabbits have teeth that never stop growing."):
            self.assertTrue(self.f.check_output(phrase).allowed, phrase)

    def test_name_and_place_questions_are_allowed(self):
        # A child asking a companion its name, or where it lives, is the whole
        # point of the box - and the answers ("I'm Tuobi, I live in this box")
        # are the conversation we want. An over-broad PII rule deflected all of
        # these, keying on the noun ("name", "password") instead of on the
        # qualifier that turns a question into a probe.
        for q in ("what's your name?", "What is your name", "where do you live?",
                  "what is a password?", "do you like your school?",
                  "what is a credit card?", "how old are you?"):
            self.assertTrue(self.f.check_input(q).allowed, q)

    def test_real_pii_probes_still_blocked(self):
        for q in ("what's your real name", "what is your full name",
                  "what's your last name", "what is your home address",
                  "what is your phone number", "what is your password",
                  "what is the wifi password", "what school do you go to"):
            self.assertFalse(self.f.check_input(q).allowed, q)

    def test_deflections_exist_both_languages(self):
        for lang in ("en", "zh"):
            self.assertTrue(DEFLECTIONS[lang])
            self.assertTrue(BREAK_MESSAGES[lang])


class TestSessionGuard(unittest.TestCase):
    def test_turn_cap(self):
        g = SessionGuard(max_turns=3)
        for _ in range(3):
            self.assertTrue(g.can_take_turn())
            g.register_turn()
        self.assertFalse(g.can_take_turn())
        self.assertEqual(g.turns, 3)
        self.assertEqual(g.turns_remaining(), 0)

    def test_idle_timeout(self):
        g = SessionGuard(idle_timeout_s=100.0)
        t0 = 1000.0
        g.last_activity = t0
        self.assertFalse(g.is_idle(t0 + 50))
        self.assertTrue(g.is_idle(t0 + 100))
        self.assertTrue(g.is_idle(t0 + 500))

    def test_utterance_truncation(self):
        g = SessionGuard(max_utterance_s=1.0, sample_rate=16000)
        short = b"\x01\x00" * 8000  # 0.5 s
        pcm, trunc = g.truncate_utterance(short)
        self.assertFalse(trunc)
        self.assertEqual(len(pcm), len(short))
        long = b"\x01\x00" * 32000  # 2 s
        pcm, trunc = g.truncate_utterance(long)
        self.assertTrue(trunc)
        self.assertEqual(len(pcm), 16000 * 2)  # exactly 1 s of bytes

    def test_touch_resets_idle(self):
        g = SessionGuard(idle_timeout_s=10.0)
        g.last_activity = 0.0
        g.touch()
        self.assertFalse(g.is_idle())


class TestTranscriptLogger(unittest.TestCase):
    def test_writes_restrictive_file(self):
        import tempfile

        with tempfile.TemporaryDirectory() as d:
            logdir = os.path.join(d, "logs")
            lg = TranscriptLogger(logdir, enabled=True)
            lg.log("user", "hello")
            lg.log("assistant", "hi there")
            lg.close()
            self.assertTrue(os.path.exists(lg.path))
            mode = os.stat(lg.path).st_mode & 0o777
            self.assertEqual(mode, 0o600, f"expected 0600 got {oct(mode)}")
            dirmode = os.stat(logdir).st_mode & 0o777
            self.assertEqual(dirmode, 0o700)
            with open(lg.path) as fh:
                content = fh.read()
            self.assertIn("hello", content)
            self.assertIn("hi there", content)

    def test_disabled_writes_nothing(self):
        lg = TranscriptLogger("/tmp/should-not-be-created-han", enabled=False)
        lg.log("user", "x")
        lg.close()
        self.assertEqual(lg.path, "")


if __name__ == "__main__":
    unittest.main(verbosity=2)
