"""Standalone-process smoke test: start the real server binary, drive a client."""
import subprocess, sys, time, os, signal, asyncio

HERE = os.path.dirname(os.path.abspath(__file__))
proc = subprocess.Popen(
    [sys.executable, "voice_server.py", "--port", "8765", "--log-level", "INFO"],
    cwd=HERE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
)
time.sleep(2.5)
print("server pid:", proc.pid, "poll:", proc.poll())

sys.path.insert(0, HERE)
from fake_esp32 import FakeEsp32


async def main():
    async with FakeEsp32(8765) as box:
        await box.hello()
        await box.wait_for_state("idle", timeout=5)
        await box.utterance(0.7)
        await box.collect_turn(timeout=10, stop_on=("idle",))
        print("REPLY:", box.reply_text())
        print("audio frames:", len(box.audio), "levels:", len(box.levels), "states:", box.states)
        await box.playback_done()


asyncio.run(main())
time.sleep(0.3)
proc.send_signal(signal.SIGINT)
try:
    out, _ = proc.communicate(timeout=10)
except subprocess.TimeoutExpired:
    proc.kill()
    out, _ = proc.communicate()
print("--- SERVER STDOUT ---")
print(out)
print("--- logs dir ---")
print(subprocess.run(["ls", "-la", os.path.join(HERE, "logs")], capture_output=True, text=True).stdout)
logdir = os.path.join(HERE, "logs")
for f in sorted(os.listdir(logdir)):
    p = os.path.join(logdir, f)
    print("file:", p, "perms:", oct(os.stat(p).st_mode % 0o1000))
    print(open(p).read())
