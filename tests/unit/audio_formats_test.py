"""Sound, SoundBuffer and Music load each audio format the desktop engine supports (#717).

One tiny file per codec, all tracked:

  assets/sfx/splat1.ogg         Ogg Vorbis: the engine's own asset (Freesound 394872, CC0)
  tests/assets/audio/tone.flac  FLAC  \\ a 0.25 s, 440 Hz mono sine at 22050 Hz, this project's
  tests/assets/audio/tone.mp3   MP3   / own work, synthesized with ffmpeg:
      ffmpeg -f lavfi -i "sine=frequency=440:duration=0.25" -ac 1 -ar 22050 -map_metadata -1 \\
             -fflags +bitexact -flags:a +bitexact tone.flac
      (the same, plus  -b:a 32k -write_xing 0 -id3v2_version 0  for tone.mp3)

Before this, no test loaded a FLAC or an MP3 at all, and the OGG tests ran only where an
untracked asset pack happened to be. The Linux package bundles libFLAC for exactly this
(#525), and dr_mp3 is compiled into SFML's audio module.

ALSOFT_DRIVERS=null SDL_AUDIO_DRIVER=dummy (the suite's setting) gives the engine a silent device, so play() works.
"""
import sys

import mcrfpy

FILES = [
    ("ogg", "assets/sfx/splat1.ogg", None),
    ("flac", "../tests/assets/audio/tone.flac", 0.25),
    ("mp3", "../tests/assets/audio/tone.mp3", 0.25),
]
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


for fmt, path, seconds in FILES:
    print(f"{fmt}: {path}")
    try:
        sound = mcrfpy.Sound(path)
    except RuntimeError as exc:
        check(False, f"Sound({path!r}) loads: {exc}")
        continue
    check(sound.duration > 0.05, f"Sound loads it, duration {sound.duration:.3f} s")
    if seconds is not None:
        # MP3 frames pad the stream: allow one frame (1152 samples at 22050 Hz) and a bit.
        check(abs(sound.duration - seconds) < 0.08,
              f"Sound's duration is about {seconds} s, got {sound.duration:.3f}")
    sound.play()
    sound.stop()
    check(True, "Sound plays and stops")

    try:
        music = mcrfpy.Music(path)
    except RuntimeError as exc:
        check(False, f"Music({path!r}) opens: {exc}")
        continue
    check(music.duration > 0.05, f"Music opens it, duration {music.duration:.3f} s")
    check(abs(music.duration - sound.duration) < 0.08,
          f"Music and Sound agree on the duration ({music.duration:.3f} vs {sound.duration:.3f})")
    music.play()
    music.stop()
    check(True, "Music plays and stops")

print("a file that is not audio")
for cls in (mcrfpy.Sound, mcrfpy.Music):
    try:
        cls("assets/kenney_tinydungeon.png")
        check(False, f"{cls.__name__} of a PNG raises RuntimeError")
    except RuntimeError:
        check(True, f"{cls.__name__} of a PNG raises RuntimeError")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
