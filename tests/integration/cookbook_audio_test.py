"""#720: Esc stops the audio an entry started (the launcher's cleanup, with audio ON).

cookbook_launcher_test.py runs with audio off, where nothing ever plays, so it cannot see
a sound left behind. This test runs itself again in a child engine with `--headless
--audio-on` (SDL_AUDIO_DRIVER=dummy stands in for a device) and there:

* every entry of the manifest that makes a sound (its source says Sound or Music) is run
  and left with Esc: `get_metrics()["audio_playing"]` must be 0 afterwards;
* injected entries start a looping Music/Sound and hold it in a global, in a closure of a
  timer callback, in an attribute of an object, in a scene's on_exit, or keep no reference to
  it at all (the engine alone keeps it, #725): all are stopped, and nothing is said on stderr;
* what was playing before the entry started plays on.
"""
import io
import os
import subprocess
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

if not mcrfpy.config.audio_enabled:
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
    run = subprocess.run([sys.executable, "--headless", "--audio-on", "--exec", os.path.abspath(__file__)],
                         capture_output=True, text=True, env=env)
    sys.stdout.write(run.stdout[-3000:])
    sys.stderr.write(run.stderr[-3000:])
    if run.returncode != 0:
        print("FAIL: the --audio-on child exited %d" % run.returncode)
        sys.exit(1)
    sys.exit(0)

from cookbook import launcher as cookbook

failures = []
SOUND = "assets/sfx/splat1.ogg"


def check(ok, message):
    if not ok:
        failures.append(message)
        print("FAIL: " + message)
    return ok


def steps(n):
    for _ in range(n):
        mcrfpy.step(0.016)


def key(name):
    automation.keyDown(name)
    automation.keyUp(name)


def playing():
    return mcrfpy.get_metrics()["audio_playing"]


app = cookbook.main()
steps(2)
check(playing() == 0, "audio is playing in the menu")


def run(entry, what, expect_playing, key_after=None):
    check(app.launch(entry), "%s did not start: %s" % (what, app.last_error))
    waited = 0
    while mcrfpy.current_scene is app.menu and waited < 150:
        steps(1)
        waited += 1
    steps(20)
    if expect_playing:
        check(playing() > 0, "%s: nothing is playing before Esc (the test proves nothing)" % what)
    if key_after:
        key_after()
    captured = io.StringIO()
    stderr, sys.stderr = sys.stderr, captured
    try:
        key("escape")
        steps(5)
    finally:
        sys.stderr = stderr
    return captured.getvalue()


sounding = []
for entry in app.entries:
    with open(entry.path, encoding="utf-8") as f:
        source = f.read()
    if "Sound" in source or "Music" in source:
        sounding.append(entry)
check(len(sounding) >= 1, "no entry of the manifest makes a sound: the test proves nothing")
for entry in sounding:
    said = run(entry, "%s %s" % (entry.kind, entry.name), False)
    check(playing() == 0, "%s %s: %d audio source(s) still playing after Esc" % (entry.kind, entry.name, playing()))
    check(not said, "%s %s: said on stderr: %s" % (entry.kind, entry.name, said))
    check(app.running is None and mcrfpy.current_scene is app.menu, "%s: not back in the menu" % entry.name)

HEAD = ("import mcrfpy\n"
        "scene = mcrfpy.Scene('audio720')\n"
        "scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
        "mcrfpy.current_scene = scene\n")
CASES = {
    "a Music in a global": ("music = mcrfpy.Music(%r); music.loop = True; music.play()\n" % SOUND, 0),
    "a Sound in a list in a global": ("sounds = [mcrfpy.Sound(%r)]; sounds[0].loop = True; sounds[0].play()\n" % SOUND, 0),
    "a Music in an object": (
        "class Player:\n    def __init__(self):\n        self.music = mcrfpy.Music(%r); self.music.loop = True; self.music.play()\n"
        "player = Player()\n" % SOUND, 0),
    "a Music in a closure of a timer": (
        "def make():\n    music = mcrfpy.Music(%r); music.loop = True; music.play()\n"
        "    def tick(timer, runtime):\n        music.volume = 50\n    return tick\n"
        "timer = mcrfpy.Timer('audio720', make(), 50)\n" % SOUND, 0),
    "a Sound in a closure of the scene's key handler": (
        "def make():\n    s = mcrfpy.Sound(%r); s.loop = True; s.play()\n"
        "    return lambda key, action: s.volume\n"
        "scene.on_key = make()\n" % SOUND, 0),
    "a Music started in the scene's on_exit": (
        "class S(mcrfpy.Scene):\n    def on_exit(self, *a):\n"
        "        self.music = mcrfpy.Music(%r); self.music.loop = True; self.music.play()\n"
        "scene = S('audio720b')\nscene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
        "mcrfpy.current_scene = scene\n" % SOUND, 0),
    "a Music nothing refers to": (
        "m = mcrfpy.Music(%r); m.loop = True; m.play(); del m\nimport gc; gc.collect()\n" % SOUND, 0),
    "a Sound's play_varied() voices, nothing referring to it": (
        "s = mcrfpy.Sound(%r, loop=True); s.play_varied(); s.play_varied(); del s\n" % SOUND, 0),
}
with tempfile.TemporaryDirectory() as tmp:
    for what, (body, _) in CASES.items():
        path = os.path.join(tmp, "audio720.py")
        with open(path, "w") as f:
            f.write(HEAD + body)
        expect = "on_exit" not in what     # on_exit has not played anything yet
        said = run(cookbook.Entry("recipe", "Bad", "Audio720", "audio720", path=path), what, expect)
        check(playing() == 0, "%s: %d audio source(s) still playing after Esc" % (what, playing()))
        check(not said, "%s: said on stderr: %s" % (what, said))

    # Audio that was playing before the entry started is not the entry's.
    before = mcrfpy.Music(SOUND)
    before.loop = True
    before.play()
    path = os.path.join(tmp, "audio720.py")
    with open(path, "w") as f:
        f.write(HEAD + "m = mcrfpy.Music(%r); m.loop = True; m.play(); del m\n" % SOUND)
    said = run(cookbook.Entry("recipe", "Bad", "Audio720", "audio720", path=path),
               "an entry started while music plays", True)
    check(mcrfpy.audio.playing == (before,), "only the music from before the entry should be playing: %r"
          % (mcrfpy.audio.playing,))
    check(app.running is None and mcrfpy.current_scene is app.menu, "not back in the menu")
    before.stop()

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS: %d sounding entries and %d injected cases stop their audio, and only theirs" %
      (len(sounding), len(CASES)))
sys.exit(0)
