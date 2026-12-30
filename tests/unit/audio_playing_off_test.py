"""#725: mcrfpy.audio where nothing can play: audio off (this engine is --headless), and audio on
with no device. The same calls work and find nothing. audio_playing_test.py has the playing side."""
import os
import subprocess
import sys

import mcrfpy

BODY = """
import mcrfpy
s = mcrfpy.Sound(mcrfpy.SoundBuffer.tone(440, 0.5)); s.loop = True; s.play(); s.play_varied()
m = mcrfpy.Music("assets/sfx/splat1.ogg"); m.loop = True; m.play()
assert mcrfpy.audio.playing == (), mcrfpy.audio.playing
m.pause()
assert mcrfpy.audio.stop_all() == 0
"""
exec(BODY)

for args, driver in ((["--headless", "--audio-on"], "no_such_driver"), (["--headless", "--audio-off"], "dummy")):
    run = subprocess.run([sys.executable, *args, "-c", BODY + "print('CHILD OK')\n"], capture_output=True,
                         text=True, env=dict(os.environ, SDL_AUDIO_DRIVER=driver))
    assert run.returncode == 0 and "CHILD OK" in run.stdout, (args, driver, run.returncode, run.stderr[-2000:])

assert type(mcrfpy.audio) is mcrfpy.Audio
for bad, error in ((lambda: mcrfpy.Audio(), TypeError),
                   (lambda: setattr(mcrfpy.audio, "playing", ()), AttributeError)):
    try:
        bad()
    except error:
        pass
    else:
        raise AssertionError("no %s" % error.__name__)
print("PASS")
sys.exit(0)
