import asyncio
import json
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from audio_utils import FRAME_BYTES, tone_pcm  # noqa: E402
from fake_esp32 import FakeEsp32, InProcessServer, SlowTTS  # noqa: E402


class ProtocolTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.srv = InProcessServer()
        self.port = await self.srv.start()

    async def asyncTearDown(self):
        await self.srv.stop()

    async def test_hello_then_full_turn(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            self.assertTrue(await box.wait_for_state("idle", timeout=5))
            await box.utterance(0.6)
            await box.collect_turn(timeout=10, stop_on=("idle",))
            self.assertIn("thinking", box.states)
            self.assertIn("speaking", box.states)
            self.assertTrue(any(t.get("final") is True for t in box.texts))
            self.assertGreater(len(box.audio), 0)
            self.assertTrue(all(len(f) == FRAME_BYTES for f in box.audio))

    async def test_binary_before_hello_is_rejected(self):
        async with FakeEsp32(self.port) as box:
            await box.send_audio(tone_pcm(0.1))
            await asyncio.sleep(0.3)
            await box.recv_one(timeout=2)
            self.assertTrue(any(e.get("value") == "hello_required" for e in box.errors),
                            f"errors={box.errors}")

    async def test_bad_path_closed(self):
        async with FakeEsp32(self.port, path="/nope") as box:
            # The server rejects the path and closes immediately; sending may
            # raise because the close races the send.
            try:
                await box.hello()
            except Exception:
                pass
            await asyncio.sleep(0.3)
            try:
                await box.recv_one(timeout=2)
            except Exception:
                pass
            self.assertNotEqual(box.ws.state.name, "OPEN")

    async def test_barge_in_returns_to_listening(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.utterance(1.5)
            self.assertTrue(await box.wait_for_state("speaking", timeout=10))
            await box.barge_in()
            self.assertTrue(await box.wait_for_state("listening", timeout=5))

    async def test_playback_done_goes_idle(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.playback_done()
            await asyncio.sleep(0.2)
            self.assertEqual(box.states[-1], "idle")


class IdleTimeoutTests(unittest.IsolatedAsyncioTestCase):
    async def test_idle_timeout_resets_session(self):
        srv = InProcessServer({"safety": {"max_turns": 40, "idle_timeout_s": 1, "max_utterance_s": 30}})
        port = await srv.start()
        try:
            async with FakeEsp32(port) as box:
                await box.hello()
                await box.wait_for_state("idle", timeout=5)
                # wait for the watchdog to fire and speak the idle message
                await box.collect_turn(timeout=6, stop_on=("speaking", "idle"))
                await asyncio.sleep(1.5)
                for _ in range(20):
                    if await box.recv_one(timeout=0.5) is None:
                        break
                self.assertGreater(len(box.texts), 0, "expected an idle 'rest' message")
        finally:
            await srv.stop()


class TouchProtocolTests(unittest.IsolatedAsyncioTestCase):
    """`repeat`, `cancel` and the connect-time `time` message."""

    async def asyncSetUp(self):
        self.srv = InProcessServer()
        self.port = await self.srv.start()

    async def asyncTearDown(self):
        await self.srv.stop()

    # ------------------------------------------------------------------ time #
    async def test_time_message_sent_on_connect(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            self.assertTrue(box.times, f"no `time` message; events={box.events}")
            t = box.times[0]
            self.assertEqual(t["tz_offset_min"], 660)  # default AEDT
            self.assertGreater(t["epoch"], 1_600_000_000)

    async def test_time_offset_is_configurable(self):
        srv = InProcessServer({"time": {"tz_offset_min": 600}})
        port = await srv.start()
        try:
            async with FakeEsp32(port) as box:
                await box.hello()
                await box.wait_for_state("idle", timeout=5)
                self.assertTrue(box.times)
                self.assertEqual(box.times[0]["tz_offset_min"], 600)  # AEST
        finally:
            await srv.stop()

    # ---------------------------------------------------------------- repeat #
    async def test_repeat_replays_cached_answer_without_llm(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.utterance(0.6)
            await box.collect_turn(timeout=10, stop_on=("idle",))
            original_text = box.reply_text()
            self.assertTrue(original_text, "turn produced no text to repeat")
            llm_calls_before = len(self.srv.voice.llm.seen)
            # forget what we received, then ask the server to replay it
            box.texts.clear()
            box.audio.clear()
            await box.repeat()
            await box.collect_turn(timeout=10, stop_on=("idle",))
            self.assertEqual(box.reply_text(), original_text)
            self.assertGreater(len(box.audio), 0, "repeat resent no audio")
            self.assertTrue(all(len(f) == FRAME_BYTES for f in box.audio))
            self.assertEqual(len(self.srv.voice.llm.seen), llm_calls_before,
                             "repeat must NOT re-invoke the LLM")
            self.assertEqual(box.states[-1], "idle")

    async def test_repeat_without_history_returns_nothing_to_repeat(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.repeat()
            await asyncio.sleep(0.3)
            await box.recv_one(timeout=2)
            self.assertTrue(any(e.get("value") == "nothing_to_repeat" for e in box.errors),
                            f"errors={box.errors}")
            self.assertEqual(box.states[-1], "idle")
            self.assertFalse(any(e.get("fatal") for e in box.errors))

    async def test_repeat_does_not_consume_a_turn(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.utterance(0.6)
            await box.collect_turn(timeout=10, stop_on=("idle",))
            turns_after_turn = self.srv.voice.connections[-1].guard.turns
            self.assertEqual(turns_after_turn, 1)
            await box.repeat()
            await box.collect_turn(timeout=10, stop_on=("idle",))
            self.assertEqual(self.srv.voice.connections[-1].guard.turns, turns_after_turn,
                             "a repeat must not consume one of the 40 turns")

    # ---------------------------------------------------------------- cancel #
    async def test_cancel_mid_utterance_discards_turn_and_idles(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.send_json({"type": "speech_start"})
            await box.wait_for_state("listening", timeout=5)
            await box.send_audio(tone_pcm(0.5, freq=300, amplitude=0.4))
            await box.cancel()
            self.assertTrue(await box.wait_for_state("idle", timeout=5))
            await asyncio.sleep(0.3)
            await box.recv_one(timeout=1)
            self.assertNotIn("thinking", box.states, "cancel must discard the turn")
            self.assertEqual(self.srv.voice.connections[-1].guard.turns, 0,
                             "a cancelled-before-STT turn must not consume a turn")

    async def test_cancel_during_playback_stops_audio_and_idles(self):
        # Deterministic: swap in a slow TTS so cancel lands mid-stream.
        self.srv.voice.tts = SlowTTS(total_frames=60, delay=0.03)
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.utterance(0.6)
            self.assertTrue(await box.wait_for_state("speaking", timeout=5))
            # wait until the slow stream is genuinely underway (>=3 frames) so we
            # really cancel *mid-stream*, not before the first frame
            for _ in range(100):
                if len(box.audio) >= 3:
                    break
                await box.recv_one(timeout=0.1)
            self.assertGreaterEqual(len(box.audio), 3, "stream never started")
            await box.cancel()
            self.assertTrue(await box.wait_for_state("idle", timeout=5))
            # let anything already in flight drain, then take a settled snapshot
            await asyncio.sleep(0.3)
            for _ in range(20):
                if await box.recv_one(timeout=0.2) is None:
                    break
            frames_settled = len(box.audio)
            texts_settled = len(box.texts)
            # nothing more must arrive now that we are idle
            await asyncio.sleep(0.4)
            for _ in range(20):
                if await box.recv_one(timeout=0.2) is None:
                    break
            self.assertEqual(len(box.audio), frames_settled, "audio kept streaming after cancel")
            self.assertTrue(3 <= frames_settled < 60,
                            f"cancel did not cut playback mid-stream (frames={frames_settled})")
            self.assertEqual(len(box.texts), texts_settled, "cancel emitted a new text chunk")
            self.assertEqual(box.states[-1], "idle")

    async def test_cancel_when_idle_is_harmless(self):
        async with FakeEsp32(self.port) as box:
            await box.hello()
            await box.wait_for_state("idle", timeout=5)
            await box.cancel()
            await asyncio.sleep(0.2)
            await box.recv_one(timeout=1)
            self.assertEqual(box.states[-1], "idle")
            self.assertFalse(any(e.get("fatal") for e in box.errors))


if __name__ == "__main__":
    unittest.main(verbosity=2)
