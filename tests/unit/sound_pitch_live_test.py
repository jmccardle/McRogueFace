"""Sound.pitch changes the playback rate, and applies live (#731 T1).

The web shim (SDL2_mixer) stored pitch and never used it. OpenAL (SFML) and SDL_mixer 3
(MIX_SetTrackFrequencyRatio) both resample: pitch 2 plays twice as fast, so a sound
finishes in half the time. That is what this measures, by the wall clock of a silent
device that plays in real time (OpenAL's null driver, SDL's dummy driver).

Also: the pitch range is SDL_mixer's, 0.01 to 100, and Sound.pitch refuses anything
outside it (ValueError) instead of clamping it unseen.

Runs itself again in a child with `--headless --audio-on`, as cookbook_audio_test.py does.
"""
import math
import os
import subprocess
import sys
import time

import mcrfpy

if not mcrfpy.config.audio_enabled:
    env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy")
    run = subprocess.run([sys.executable, "--headless", "--audio-on", "--exec", os.path.abspath(__file__)],
                         capture_output=True, text=True, timeout=120, env=env)
    sys.stdout.write(run.stdout[-4000:])
    sys.stderr.write(run.stderr[-3000:])
    if run.returncode != 0:
        print("FAIL: the --audio-on child exited %d" % run.returncode)
        sys.exit(1)
    sys.exit(0)

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


SECONDS = 0.8
buf = mcrfpy.SoundBuffer.tone(440, SECONDS)


def time_to_finish(pitch, change_at=None, change_to=None):
    """Wall-clock seconds from play() until the sound stops."""
    s = mcrfpy.Sound(buf)
    s.pitch = pitch
    t0 = time.monotonic()
    s.play()
    started = s.playing
    changed = False
    while s.playing and time.monotonic() - t0 < 10.0:
        if change_at is not None and not changed and time.monotonic() - t0 >= change_at:
            s.pitch = change_to
            changed = True
        time.sleep(0.002)
    return started, time.monotonic() - t0


print("pitch 1, 2 and 0.5")
ok1, t1 = time_to_finish(1.0)
ok2, t2 = time_to_finish(2.0)
ok05, t05 = time_to_finish(0.5)
check(ok1 and ok2 and ok05, "each sound reports playing right after play()")
check(0.6 < t1 < 1.3, "pitch 1 plays the %.1f s buffer in about %.1f s: %.3f" % (SECONDS, SECONDS, t1))
check(0.4 < t2 / t1 < 0.62, "pitch 2 finishes in half the time: %.3f s (ratio %.2f)" % (t2, t2 / t1))
check(1.7 < t05 / t1 < 2.4, "pitch 0.5 takes twice as long: %.3f s (ratio %.2f)" % (t05, t05 / t1))

print("a live change")
# 0.2 s at pitch 1, then the remaining 0.6 s of audio at pitch 4: about 0.35 s in all.
okl, tl = time_to_finish(1.0, change_at=0.2, change_to=4.0)
check(okl and tl < 0.6 * t1, "pitch 4 set while playing speeds up the rest: %.3f s vs %.3f" % (tl, t1))

print("the range is 0.01 to 100")
s = mcrfpy.Sound(buf)
for good in (0.01, 1.0, 100.0):
    s.pitch = good
    check(abs(s.pitch - good) < 1e-6, "pitch %r is accepted" % good)
for bad in (0.0, 0.009, -1.0, 100.5, 1e9, math.nan, math.inf):
    before = s.pitch
    try:
        s.pitch = bad
        check(False, "pitch %r raises ValueError" % bad)
    except ValueError:
        check(s.pitch == before, "pitch %r raises ValueError and keeps %r" % (bad, before))
s.pitch = 100.0
drawn, _ = s.play_varied(pitch_range=5.0)
check(0.01 <= drawn <= 100.0, "play_varied keeps its draw within the range: %r" % drawn)
s.stop()

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
