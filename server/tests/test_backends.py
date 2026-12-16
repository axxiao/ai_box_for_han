import asyncio
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import audio_utils  # noqa: E402
from backends import build_backends  # noqa: E402
from backends.base import FRAME_BYTES  # noqa: E402


class TestAudioUtils(unittest.TestCase):
    def test_frame_pcm_pads_last(self):
        frames = list(audio_utils.frame_pcm(b"\x01\x00" * 513))
        self.assertEqual(len(frames[0]), FRAME_BYTES)
        self.assertEqual(len(frames[-1]), FRAME_BYTES)  # padded

    def test_rms_silence_and_tone(self):
        self.assertEqual(audio_utils.rms_level(b"\x00\x00" * 512), 0.0)
        tone = audio_utils.tone_pcm(0.05, amplitude=0.5)
        self.assertGreater(audio_utils.rms_level(tone), 0.2)
        self.assertLess(audio_utils.rms_level(tone), 0.5)

    def test_resample_changes_length(self):
        src = audio_utils.tone_pcm(0.1, freq=200, sample_rate=22050)
        out = audio_utils.resample_pcm16(src, 22050, 16000)
        self.assertAlmostEqual(len(out) / 2, 1600, delta=20)

    def test_resample_identity(self):
        src = b"\x10\x00" * 100
        self.assertEqual(audio_utils.resample_pcm16(src, 16000, 16000), src)


class TestMockBackends(unittest.IsolatedAsyncioTestCase):
    async def test_mock_stt_script(self):
        stt, _, _ = build_backends({"stt": {"backend": "mock", "script": ["a", "b"]}})
        self.assertEqual(await stt.transcribe(b"\x00\x00" * 512), "a")
        self.assertEqual(await stt.transcribe(b"\x00\x00" * 512), "b")
        self.assertEqual(await stt.transcribe(b"\x00\x00" * 512), "What is a fact about rabbits?")

    async def test_mock_tts_yields_frames(self):
        _, tts, _ = build_backends({"tts": {"backend": "mock"}})
        frames = [f async for f in tts.synthesize("Hello there friend.")]
        self.assertGreater(len(frames), 0)
        for f in frames:
            self.assertEqual(len(f), FRAME_BYTES)

    async def test_mock_llm_streams_words(self):
        _, _, llm = build_backends({"llm": {"backend": "mock"}})
        toks = [t async for t in llm.generate([{"role": "user", "content": "tell me about a rabbit"}], "sys")]
        text = "".join(toks)
        self.assertIn("rabbit", text.lower())

    def test_factory_unknown_raises(self):
        with self.assertRaises(ValueError):
            build_backends({"stt": {"backend": "nope"}})

    def test_factory_real_backends_construct(self):
        # Constructing the real backends must not require the heavy deps.
        stt, tts, llm = build_backends({
            "stt": {"backend": "whisper", "model": "base"},
            "tts": {"backend": "piper", "piper": {"model": "/x.onnx"}},
            "llm": {"backend": "openai", "base_url": "http://x/v1", "model": "m"},
        })
        self.assertIsNotNone(stt)
        self.assertIsNotNone(tts)
        self.assertIsNotNone(llm)


if __name__ == "__main__":
    unittest.main(verbosity=2)
