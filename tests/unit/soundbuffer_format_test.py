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

The device is one the test clocks and listens to (_audio_pipe.py): how long a buffer plays is
counted in frames of sound, not timed (#833).
"""
import os
import struct
import sys
import tempfile
import wave

import mcrfpy

import _audio_pipe

device = _audio_pipe.open_device(__file__)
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
    data = struct.pack("<%dh" % n, *[800] * n)
    b = mcrfpy.SoundBuffer.from_samples(data, channels, rate)
    check(b.channels == channels and b.sample_rate == rate and abs(b.duration - 0.6) < 0.001,
          "from_samples(%d ch, %d Hz): reports %d ch, %d Hz, %.3f s"
          % (channels, rate, b.channels, b.sample_rate, b.duration))
    s = mcrfpy.Sound(b)
    check(abs(s.duration - 0.6) < 0.001, "its Sound says %.3f s" % s.duration)
    s.play()
    started = s.playing
    heard = device.finish(s, limit=4 * _audio_pipe.RATE) / _audio_pipe.RATE
    # The mixer may add or drop a few frames at the ends.
    check(started and abs(heard - 0.6) < 0.002, "and plays for 0.6 s: %.4f s of sound" % heard)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
