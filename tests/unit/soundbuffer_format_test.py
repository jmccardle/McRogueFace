"""A SoundBuffer's channels and sample rate are its own, from a file and on the device (#731 T4).

The web shim (SDL2_mixer) made every device buffer mono at 44100 Hz, whatever it was
given, and decoded a file to silence of the right length. This holds what SFML does and
the SDL3 backend must do:

  * SoundBuffer(path) reports the file's channels and rate (WAV, FLAC, MP3, Ogg Vorbis),
    and its duration follows from them;
  * a buffer made from samples keeps the channels and rate it was given, and on a real
    (silent) device it plays for its duration: 2 channels at 22050 Hz and 1 channel at
    11025 Hz both play their 0.6 s, not 0.6 s re-read as mono 44100 Hz (0.6 and 0.15 s);
  * a decoded file has all of its samples (their values cannot be read from Python).

Runs itself again in a child with `--headless --audio-on` (OpenAL's null driver, SDL's
dummy driver: silent devices that play in real time).
"""
import os
import struct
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


tmp = tempfile.mkdtemp()
STEREO_WAV = os.path.join(tmp, "stereo_22050.wav")
RAMP = [(i * 37) % 2000 - 1000 for i in range(22050 // 2)]   # 0.5 s, left; right is -left
with wave.open(STEREO_WAV, "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(22050)
    w.writeframes(b"".join(struct.pack("<hh", v, -v) for v in RAMP))

print("SoundBuffer(path) is the file's format")
for path, channels, rate, seconds in ((STEREO_WAV, 2, 22050, 0.5),
                                      ("../tests/assets/audio/tone.flac", 1, 22050, 0.25),
                                      ("../tests/assets/audio/tone.mp3", 1, 22050, 0.25)):
    b = mcrfpy.SoundBuffer(path)
    check(b.channels == channels and b.sample_rate == rate,
          "%s: %d ch at %d Hz (want %d at %d)" % (os.path.basename(path), b.channels, b.sample_rate, channels, rate))
    # MP3 frames pad the stream: allow one frame (1152 samples at 22050 Hz) and a bit.
    check(abs(b.duration - seconds) < 0.08, "%s: %.3f s (want %.2f)" % (os.path.basename(path), b.duration, seconds))
ogg = mcrfpy.SoundBuffer("assets/sfx/splat1.ogg")
check(ogg.channels in (1, 2) and ogg.sample_rate >= 8000, "splat1.ogg: %d ch at %d Hz" % (ogg.channels, ogg.sample_rate))
check(abs(ogg.duration - mcrfpy.Sound("assets/sfx/splat1.ogg").duration) < 0.02,
      "splat1.ogg: SoundBuffer and Sound agree on %.3f s" % ogg.duration)

print("a decoded file is all of its samples")
# (SoundBuffer has no read-back of its samples, so their values are not checked here.)
b = mcrfpy.SoundBuffer(STEREO_WAV)
check(b.sample_count == 2 * len(RAMP), "every sample is there: %d of %d" % (b.sample_count, 2 * len(RAMP)))

print("a buffer made from samples keeps its format, and plays for its duration")
for channels, rate in ((2, 22050), (1, 11025)):
    frames = int(0.6 * rate)
    n = frames * channels
    data = struct.pack("<%dh" % n, *[800 if i % 2 else -800 for i in range(n)])
    b = mcrfpy.SoundBuffer.from_samples(data, channels, rate)
    check(b.channels == channels and b.sample_rate == rate and abs(b.duration - 0.6) < 0.001,
          "from_samples(%d ch, %d Hz): reports %d ch, %d Hz, %.3f s"
          % (channels, rate, b.channels, b.sample_rate, b.duration))
    s = mcrfpy.Sound(b)
    check(abs(s.duration - 0.6) < 0.001, "its Sound says %.3f s" % s.duration)
    t0 = time.monotonic()
    s.play()
    started = s.playing
    while s.playing and time.monotonic() - t0 < 5.0:
        time.sleep(0.002)
    elapsed = time.monotonic() - t0
    check(started and 0.45 < elapsed < 0.95, "and plays for about 0.6 s: %.3f s" % elapsed)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
