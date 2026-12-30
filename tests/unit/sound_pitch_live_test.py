"""Sound.pitch changes the playback rate, and applies live (#731 T1).

The web shim (SDL2_mixer) stored pitch and never used it. SDL_mixer 3 resamples
(MIX_SetTrackFrequencyRatio): at pitch 2 a sound is half as long. The device here is one the
test clocks and listens to (_audio_pipe.py), so "how long" is the number of frames of sound the
mixer produced, not seconds of anyone's clock (#833).

Also: the pitch range is SDL_mixer's, 0.01 to 100, and Sound.pitch refuses anything
outside it (ValueError) instead of clamping it unseen.
"""
import math
import struct
import sys

import mcrfpy

import _audio_pipe
from _audio_pipe import IN_FLIGHT, PERIOD, RATE

device = _audio_pipe.open_device(__file__)
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


FRAMES = 35280   # of the device: 0.8 s
EDGE = 64        # frames the resampler may add or drop at a sound's ends
# A constant, so every frame of it is told from silence.
buf = mcrfpy.SoundBuffer.from_samples(struct.pack("<h", 8000) * (FRAMES // 2), 1, RATE // 2)


def frames_heard(pitch):
    s = mcrfpy.Sound(buf)
    s.pitch = pitch
    s.play()
    check(s.playing, "pitch %r: playing right after play()" % pitch)
    heard = device.finish(s, limit=8 * FRAMES)
    check(not s.playing, "pitch %r: it stops by itself" % pitch)
    return heard


print("pitch 1, 2 and 0.5")
for pitch in (1.0, 2.0, 0.5):
    want = FRAMES / pitch
    heard = frames_heard(pitch)
    check(abs(heard - want) <= EDGE, "pitch %r plays %d frames of sound, want %d" % (pitch, heard, want))

print("a live change")
s = mcrfpy.Sound(buf)
s.play()
before = 0
while before < FRAMES // 4:
    before += device.play(PERIOD)
s.pitch = 4.0
heard = before + device.finish(s, limit=8 * FRAMES)
# `before` frames were read at pitch 1; up to IN_FLIGHT more had been mixed at pitch 1 when it
# changed; the rest of the sound went four times as fast.
least = before + (FRAMES - before) / 4
most = before + IN_FLIGHT + (FRAMES - before - IN_FLIGHT) / 4
check(least - EDGE <= heard <= most + EDGE,
      "pitch 4 set while playing speeds up the rest: %d frames, want %d to %d" % (heard, least, most))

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
