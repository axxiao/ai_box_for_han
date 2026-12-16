#!/usr/bin/env python3
"""End-to-end self-test for Han's AI Box voice server.

Starts the real server with the mock backends and drives a fake ESP32-C3 client
through a complete session, asserting that every message in the protocol
(client->server AND server->client) is exercised — including the touch-UI
messages `repeat`, `cancel` (client->server) and `time` (server->client).

Run:  python run_selftest.py
Exit code 0 == all checks passed.
"""

from __future__ import annotations

import asyncio
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from audio_utils import FRAME_BYTES, tone_pcm  # noqa: E402
from fake_esp32 import FakeEsp32, InProcessServer, SlowTTS  # noqa: E402
from kid_safety import BREAK_MESSAGES  # noqa: E402

CLIENT_MSGS = ["hello", "audio_frame", "speech_start", "speech_end", "barge_in",
               "cancel", "repeat", "playback_done", "status"]
SERVER_MSGS = ["state:idle", "state:listening", "state:thinking", "state:speaking",
               "text", "audio_frame", "level", "time", "error"]

checks: list[tuple[str, bool, str]] = []


def check(name: str, ok: bool, detail: str = "") -> bool:
    checks.append((name, bool(ok), detail))
    mark = "PASS" if ok else "FAIL"
    print(f"  [{mark}] {name}" + (f"  ({detail})" if detail else ""))
    return bool(ok)


async def main() -> int:
    print("=" * 70)
    print("Han's AI Box — voice server self-test (mock backends)")
    print("=" * 70)

    srv = InProcessServer()
    port = await srv.start()
    print(f"server listening on ws://127.0.0.1:{port}/voice\n")

    client_sent: set[str] = set()
    server_seen: set[str] = set()

    try:
        # ---------------- Phase A: full happy-path session ---------------- #
        print("Phase A — complete session (hello -> time -> speech -> reply -> repeat -> cancel)")
        async with FakeEsp32(port) as box:
            # hello + connect-time clock
            await box.hello()
            client_sent.add("hello")
            got_idle = await box.wait_for_state("idle", timeout=5)
            check("server replies to hello with state:idle", got_idle, f"states={box.states}")
            check("server sends `time` on connect", len(box.times) >= 1, f"times={box.times}")
            if box.times:
                t = box.times[0]
                check("`time` carries the configured tz offset (+660 AEDT)", t.get("tz_offset_min") == 660,
                      f"tz_offset_min={t.get('tz_offset_min')}")
                check("`time` epoch is a real wall clock", t.get("epoch", 0) > 1_600_000_000,
                      f"epoch={t.get('epoch')}")

            # repeat before any answer -> non-fatal nothing_to_repeat, stays idle
            await box.repeat()
            client_sent.add("repeat")
            await asyncio.sleep(0.3)
            await box.recv_one(timeout=2)
            check("repeat with no history -> nothing_to_repeat (non-fatal)",
                  any(e.get("value") == "nothing_to_repeat" and not e.get("fatal") for e in box.errors),
                  f"errors={box.errors}")
            check("server stays idle after nothing_to_repeat", box.states[-1] == "idle")

            # status
            await box.send_status()
            client_sent.add("status")

            # malformed JSON -> error
            await box.send_raw_text("{not valid json")
            await asyncio.sleep(0.3)
            await box.recv_one(timeout=2)
            check("malformed JSON produces an 'error' message",
                  any(e.get("value") == "bad_json" for e in box.errors), f"errors={box.errors}")

            # turn 1: speech_start + audio + speech_end
            await box.send_json({"type": "speech_start"})
            client_sent.add("speech_start")
            listening = await box.wait_for_state("listening", timeout=5)
            check("speech_start -> state:listening", listening)

            await box.send_audio(tone_pcm(0.8, freq=300, amplitude=0.4))
            client_sent.add("audio_frame")
            await box.send_json({"type": "speech_end"})
            client_sent.add("speech_end")

            await box.collect_turn(timeout=10, stop_on=("idle",))
            check("turn 1 reached state:thinking", "thinking" in box.states)
            check("turn 1 reached state:speaking", "speaking" in box.states)
            check("turn 1 produced chunked text (final:false)", any(t.get("final") is False for t in box.texts),
                  f"texts={box.texts}")
            check("turn 1 produced a final text (final:true)", any(t.get("final") is True for t in box.texts))
            check("turn 1 streamed TTS audio frames", len(box.audio) > 0, f"{len(box.audio)} frames")
            check("TTS frames are 512 samples (1024 bytes)",
                  all(len(f) == FRAME_BYTES for f in box.audio), f"sizes={sorted({len(f) for f in box.audio})}")
            check("server emitted 'level' messages for the mouth animation", len(box.levels) > 0, f"{len(box.levels)} levels")
            check("level values are within 0.0-1.0", all(0.0 <= v <= 1.0 for v in box.levels))
            check("turn 1 returned to state:idle", box.states[-1] == "idle", f"last={box.states[-1] if box.states else None}")
            print(f"        reply: {box.reply_text()!r}")

            # repeat: replay the cached answer, WITHOUT re-invoking the LLM
            original = box.reply_text()
            llm_calls = len(srv.voice.llm.seen)
            turns_after = srv.voice.connections[-1].guard.turns
            box.texts.clear()
            box.audio.clear()
            box.levels.clear()
            await box.repeat()
            await box.collect_turn(timeout=10, stop_on=("idle",))
            check("repeat replays the SAME answer text", box.reply_text() == original and bool(original),
                  f"replayed={box.reply_text()!r}")
            check("repeat replays the cached audio frames", len(box.audio) > 0, f"{len(box.audio)} frames")
            check("repeat re-emits 'level' for the mouth", len(box.levels) > 0)
            check("repeat did NOT re-invoke the LLM backend", len(srv.voice.llm.seen) == llm_calls,
                  f"llm calls before={llm_calls} after={len(srv.voice.llm.seen)}")
            check("repeat did NOT consume a turn (kid-safety cap untouched)",
                  srv.voice.connections[-1].guard.turns == turns_after,
                  f"turns before={turns_after} after={srv.voice.connections[-1].guard.turns}")
            check("repeat returned to state:idle", box.states[-1] == "idle")

            # playback_done
            await box.playback_done()
            client_sent.add("playback_done")
            await asyncio.sleep(0.2)

            # turn 2: barge_in while speaking (behaviour must be unchanged)
            box.audio.clear()
            await box.send_json({"type": "speech_start"})
            await box.send_audio(tone_pcm(1.2, freq=300, amplitude=0.4))
            await box.send_json({"type": "speech_end"})
            speaking = await box.wait_for_state("speaking", timeout=10)
            check("turn 2 started speaking", speaking)
            await box.barge_in()
            client_sent.add("barge_in")
            back = await box.wait_for_state("listening", timeout=5)
            check("barge_in aborts TTS and returns to state:listening", back)

            # cancel mid-utterance: discard the turn, return to idle (NOT listening)
            await box.send_json({"type": "speech_start"})
            await box.send_audio(tone_pcm(0.5, freq=300, amplitude=0.4))
            states_before_cancel = list(box.states)
            await box.cancel()
            client_sent.add("cancel")
            check("cancel returns to state:idle", await box.wait_for_state("idle", timeout=5))
            await asyncio.sleep(0.3)
            await box.recv_one(timeout=1)
            check("cancel mid-utterance discarded the turn (no thinking)",
                  "thinking" not in box.states[len(states_before_cancel):], f"states={box.states}")

            # cancel during playback: stop the audio stream immediately
            srv.voice.tts = SlowTTS(total_frames=60, delay=0.03)
            box.audio.clear()
            await box.send_json({"type": "speech_start"})
            await box.send_audio(tone_pcm(0.6, freq=300, amplitude=0.4))
            await box.send_json({"type": "speech_end"})
            check("slow-TTS turn started speaking", await box.wait_for_state("speaking", timeout=5))
            # wait until the slow stream is underway so cancel lands mid-stream
            for _ in range(100):
                if len(box.audio) >= 3:
                    break
                await box.recv_one(timeout=0.1)
            await box.cancel()
            check("cancel during playback returns to idle", await box.wait_for_state("idle", timeout=5))
            await asyncio.sleep(0.3)
            for _ in range(20):
                if await box.recv_one(timeout=0.2) is None:
                    break
            frames_settled = len(box.audio)
            await asyncio.sleep(0.4)
            for _ in range(20):
                if await box.recv_one(timeout=0.2) is None:
                    break
            check("cancel stopped the audio stream mid-playback (cut short, then silent)",
                  3 <= frames_settled < 60 and len(box.audio) == frames_settled,
                  f"frames settled={frames_settled}, later={len(box.audio)}")

            # finish phase A
            await box.playback_done()

            # coverage (from the client's own record of everything received)
            for st in box.states:
                server_seen.add(f"state:{st}")
            server_seen |= box.seen_types
            if box.texts:
                server_seen.add("text")
            if box.errors:
                server_seen.add("error")

        missing_c = [m for m in CLIENT_MSGS if m not in client_sent]
        missing_s = [m for m in SERVER_MSGS if m not in server_seen]
        print()
        check("every CLIENT->SERVER message type was exercised", not missing_c, f"missing={missing_c}")
        check("every SERVER->CLIENT message type was exercised", not missing_s, f"missing={missing_s}")
        check("all five state values were seen",
              all(f"state:{s}" in server_seen for s in ("idle", "listening", "thinking", "speaking")),
              f"seen={sorted(x for x in server_seen if x.startswith('state'))}")

        # ---------------- Phase B: turn cap ends the session ---------------- #
        print("\nPhase B — turn cap (max_turns=1) ends the session with a break message")
        cap_srv = InProcessServer({"safety": {"max_turns": 1, "idle_timeout_s": 300, "max_utterance_s": 30}})
        cap_port = await cap_srv.start()
        try:
            async with FakeEsp32(cap_port, device="han-box-02") as box2:
                await box2.hello()
                await box2.wait_for_state("idle", timeout=5)
                # turn 1 (allowed)
                await box2.utterance(0.6)
                await box2.collect_turn(timeout=10, stop_on=("idle",))
                # turn 2 (over cap -> break + close)
                await box2.utterance(0.6)
                await box2.collect_turn(timeout=10, stop_on=("idle",))
                # read any trailing close (a ConnectionClosed here is expected)
                for _ in range(3):
                    try:
                        await box2.recv_one(timeout=1)
                    except Exception:
                        break
                text = box2.reply_text()
                check("turn-cap break message delivered", BREAK_MESSAGES["en"].split("!")[0] in text or "take a break" in text,
                      f"reply={text!r}")
                closed = box2.ws.state.name != "OPEN"
                check("server closed the session after the cap", closed, f"ws.state={box2.ws.state.name}")
        finally:
            await cap_srv.stop()
    finally:
        await srv.stop()

    # ---------------- summary ---------------- #
    passed = sum(1 for _, ok, _ in checks if ok)
    total = len(checks)
    print("\n" + "=" * 70)
    print(f"RESULT: {passed}/{total} checks passed")
    if passed != total:
        print("FAILED checks:")
        for name, ok, detail in checks:
            if not ok:
                print(f"  - {name} {detail}")
        print("SELF-TEST FAILED")
        return 1
    print("SELF-TEST PASSED ✅")
    return 0


if __name__ == "__main__":
    raise SystemExit(asyncio.run(main()))
