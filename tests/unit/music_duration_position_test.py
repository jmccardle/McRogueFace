"""Music.duration is the file's, and Music.position follows playback and seeks (#731 T3).

The web shim (SDL2_mixer) reported a duration of 0 and a position that never moved. This
holds the desktop behaviour (SFML's sf::Music) that the SDL3 backend must keep:

  * duration: the file's length, for WAV, Ogg Vorbis, FLAC and MP3;
  * position: advances in real time while playing, holds still while paused, is 0 after
    stop(); a seek while playing jumps there; a seek while stopped is where play() starts.

Measured on a silent device that plays in real time (OpenAL's null driver, SDL's dummy
driver). Runs itself again in a child with `--headless --audio-on`.
"""
import os
import subprocess
import sys
import tempfile
import time
import wave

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


def wait(seconds):
    time.sleep(seconds)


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
m.play()
wait(0.4)
p = m.position
check(m.playing and 0.2 < p < 0.8, "after 0.4 s of play it is about 0.4 s in: %.3f" % p)
m.position = 1.2
p = m.position
check(1.15 < p < 1.45, "a seek while playing jumps to 1.2: %.3f" % p)
wait(0.2)
check(m.position > p + 0.05, "and it plays on from there: %.3f" % m.position)
m.pause()
p1 = m.position
wait(0.25)
p2 = m.position
check(not m.playing and abs(p2 - p1) < 0.02, "paused, it holds still: %.3f -> %.3f" % (p1, p2))
m.play()
wait(0.2)
check(m.playing and m.position > p1 + 0.05, "play() resumes from there: %.3f" % m.position)
m.stop()
check(not m.playing and m.position == 0.0, "stop() rewinds to 0: %r" % m.position)

print("a seek while stopped is where play() starts")
m.position = 0.8
check(abs(m.position - 0.8) < 0.01, "the stopped Music reads back 0.8: %.3f" % m.position)
m.play()
wait(0.1)
p = m.position
check(m.playing and 0.8 <= p < 1.2, "play() starts there: %.3f" % p)
m.stop()

print("at the end of the file")
short = mcrfpy.Music("../tests/assets/audio/tone.flac")
short.play()
t0 = time.monotonic()
while short.playing and time.monotonic() - t0 < 3.0:
    time.sleep(0.005)
elapsed = time.monotonic() - t0
check(not short.playing and 0.15 < elapsed < 0.8, "a 0.25 s file stops by itself: %.3f s" % elapsed)
check(short.position == 0.0, "and is back at 0: %r" % short.position)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
