"""Music.duration is the file's, and Music.position follows playback and seeks (#731 T3).

The web shim (SDL2_mixer) reported a duration of 0 and a position that never moved:

  * duration: the file's length, for WAV, Ogg Vorbis, FLAC and MP3;
  * position: advances by what the device plays, holds still while paused, is 0 after
    stop(); a seek while playing jumps there; a seek while stopped is where play() starts.

The device is one the test clocks (_audio_pipe.py): position is compared with the number of
frames the device played, never with elapsed time (#833).
"""
import os
import sys
import tempfile
import wave

import mcrfpy

import _audio_pipe
from _audio_pipe import IN_FLIGHT, PERIOD, RATE

device = _audio_pipe.open_device(__file__)
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


AHEAD = IN_FLIGHT / RATE   # seconds the device may be ahead of what the test has read
EDGE = 64 / RATE           # the resampler's


def play_seconds(seconds):
    device.play(round(seconds * RATE))


def follows(m, start, seconds, msg):
    """`m` was at `start`; the device then played `seconds`: it is that much further on, plus
    at most what is mixed and not read yet. What was in flight before (AHEAD) had none of it."""
    p = m.position
    low, high = start + seconds - AHEAD - EDGE, start + seconds + AHEAD + EDGE
    check(m.playing and low <= p <= high, "%s: %.3f, want %.3f to %.3f" % (msg, p, low, high))
    return p


tmp = tempfile.mkdtemp()
WAV = os.path.join(tmp, "two_seconds.wav")
with wave.open(WAV, "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(22050)
    w.writeframes(b"\x00\x08\x00\xf8" * (2 * 22050))

print("duration is the file's")
for path, seconds in ((WAV, 2.0), ("../tests/assets/audio/tone.flac", 0.25),
                      ("../tests/assets/audio/tone.mp3", 0.25), ("assets/sfx/splat1.ogg", None)):
    m = mcrfpy.Music(path)
    if seconds is None:   # the OGG: whatever a Sound of it says, and not nothing
        seconds = mcrfpy.Sound(path).duration
        check(seconds > 0.05, "%s: Sound says %.3f s" % (path, seconds))
    # MP3 frames pad the stream: allow one frame (1152 samples at 22050 Hz) and a bit.
    check(abs(m.duration - seconds) < 0.08, "%s: Music.duration %.3f, file %.3f" % (path, m.duration, seconds))

print("position while playing, paused and stopped")
m = mcrfpy.Music(WAV)
check(m.position == 0.0, "a new Music is at 0: %r" % m.position)
play_seconds(0.2)
check(m.position == 0.0, "and stays there until play(): %r" % m.position)
m.play()
last = 0.0
for step in range(1, 5):
    play_seconds(0.1)
    p = follows(m, 0.0, 0.1 * step, "%.1f s played" % (0.1 * step))
    check(p > last, "and it went forward: %.3f -> %.3f" % (last, p))
    last = p
m.position = 1.2
follows(m, 1.2, 0.0, "a seek while playing jumps to 1.2")
play_seconds(0.3)
follows(m, 1.2, 0.3, "and it plays on from there")
m.pause()
p1 = m.position
play_seconds(0.25)
p2 = m.position
check(not m.playing and p1 == p2, "paused, it holds still: %.3f -> %.3f" % (p1, p2))
m.play()
play_seconds(0.2)
follows(m, p1, 0.2, "play() resumes from there")
m.stop()
check(not m.playing and m.position == 0.0, "stop() rewinds to 0: %r" % m.position)
play_seconds(0.2)
check(m.position == 0.0, "and it stays there: %r" % m.position)

print("a seek while stopped is where play() starts")
m.position = 0.8
check(abs(m.position - 0.8) < 0.001, "the stopped Music reads back 0.8: %.3f" % m.position)
m.play()
play_seconds(0.1)
follows(m, 0.8, 0.1, "play() starts there")
heard = device.finish(m, limit=4 * RATE)
# 2.0 - 0.8 = 1.2 s in all; the 0.1 s read above held at least 0.1 - AHEAD of it.
check(1.1 - EDGE <= heard / RATE <= 1.1 + AHEAD + EDGE,
      "and plays the rest of the file: %.3f s of sound" % (heard / RATE))

print("at the end of the file")
short = mcrfpy.Music("../tests/assets/audio/tone.flac")
short.play()
check(short.playing, "a 0.25 s file plays")
start = device.played
device.finish(short, limit=4 * RATE)
check(not short.playing, "and stops by itself")
ran = (device.played - start - IN_FLIGHT) / RATE
check(0.25 - AHEAD - EDGE <= ran <= 0.25 + AHEAD + EDGE + PERIOD / RATE,
      "after the device played its length: %.3f s" % ran)
check(short.position == 0.0, "and is back at 0: %r" % short.position)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
