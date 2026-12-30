"""#725, #626: mcrfpy.audio lists what is playing and stops it, held by the game or not.

Runs on an audio device the test clocks (_audio_pipe.py), so "stopped" is also checked in what
the device was given to play. audio_playing_off_test.py is the same API with nothing to play.
"""
import gc
import sys
import threading
import weakref

import mcrfpy
import _audio_pipe

device = _audio_pipe.open_device(__file__)
RATE, IN_FLIGHT = _audio_pipe.RATE, _audio_pipe.IN_FLIGHT
audio = mcrfpy.audio
failures = []


def check(ok, message):
    print(("  ok: " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)


def loop(kind, source):
    s = kind(source)
    s.loop = True
    s.play()
    return s


def silent():
    device.play(IN_FLIGHT)          # what was mixed before the stop
    return device.play(4096) == 0


def metric(name="audio_playing"):
    return mcrfpy.get_metrics()[name]


def names(sources):
    return [type(s).__name__ for s in sources]


SOUND = mcrfpy.SoundBuffer.tone(440, 1.0)
OGG = "assets/sfx/splat1.ogg"
base = metric("audio_sources")

check(audio.playing == (), "nothing is playing at first: %r" % (audio.playing,))
check(audio.stop_all() == 0, "stop_all() with nothing playing stops 0")

print("held: the game's own objects")
s, m = loop(mcrfpy.Sound, SOUND), loop(mcrfpy.Music, OGG)
check([x is y for x, y in zip(audio.playing, (s, m))] == [True, True] and len(audio.playing) == 2,
      "playing is the objects themselves, in the order they started: %r" % (audio.playing,))
check(s in audio.playing and m in audio.playing, "`in` finds them")
s.play()
check(audio.playing[-1] is s, "the most recently started is last")
s.stop()
check(s not in audio.playing and m in audio.playing, "a stopped one is gone at once, with no frame")
m.pause()
check(audio.playing == (), "a paused one is not listed")
m.play()
check(audio.playing == (m,), "resumed, it is again")
m.stop()
del m

print("orphans: nothing in the game refers to them")
for kind, source in ((mcrfpy.Sound, SOUND), (mcrfpy.Music, OGG)):
    what = kind.__name__
    s = loop(kind, source)
    s.volume = 40
    dead = weakref.ref(s)
    del s
    gc.collect()
    check(dead() is None, "%s: the wrapper is gone" % what)
    mcrfpy.step(0.01)
    check(names(audio.playing) == [what] and metric() == 1, "%s: listed: %r" % (what, audio.playing))
    found = audio.playing[0]
    check(found is audio.playing[0] and found in audio.playing, "%s: identity holds for the new wrapper" % what)
    check(found.playing and found.loop and found.volume == 40, "%s: it is the same playback" % what)
    check(not silent(), "%s: it is audible" % what)
    found.stop()
    check(audio.playing == () and not found.playing, "%s: stopped through what playing returned" % what)
    check(silent(), "%s: and the device plays silence" % what)
    del found

print("stop_all()")
held = loop(mcrfpy.Music, OGG)
paused = loop(mcrfpy.Sound, SOUND)
paused.pause()
loop(mcrfpy.Sound, SOUND)
loop(mcrfpy.Music, OGG)
stopped = mcrfpy.Sound(SOUND)
varied = mcrfpy.Sound(SOUND, loop=True)
varied.play_varied()
check(varied in audio.playing and not varied.playing, "a Sound whose play_varied() voices sound is listed")
check(len(audio.playing) == 4, "four sources are playing: %r" % (audio.playing,))
check(audio.stop_all() == 5, "stop_all() returns how many it stopped, the paused one too")
check(audio.playing == () and metric() == 0, "nothing is playing, with no frame between")
check(metric("audio_sources") == base + 4, "the orphans are freed: %d" % (metric("audio_sources") - base))
check(silent(), "the device plays silence")
held.play()
check(audio.playing == (held,), "a stopped one can be played again")
check(audio.stop_all() == 1 and audio.stop_all() == 0, "a second stop_all() has nothing to stop")

print("a paused orphan is freed, not kept unreachable")
loop(mcrfpy.Music, OGG)
audio.playing[0].pause()
mcrfpy.step(0.01)
check(metric("audio_sources") == base + 4, "it is gone after a frame")

print("a sound that ends by itself")
short = mcrfpy.Sound(mcrfpy.SoundBuffer.tone(440, 0.05))
short.play()
check(audio.playing == (short,), "listed while it plays")
device.finish(short, RATE)
check(not short.playing and audio.playing == (), "not listed once it ended, with no frame between")

print("a scene change stops nothing")
mcrfpy.current_scene = mcrfpy.Scene("one")
held.loop = True
held.play()
mcrfpy.current_scene = mcrfpy.Scene("two")
mcrfpy.step(0.01)
check(audio.playing == (held,), "the music plays on")

print("from another thread, under mcrfpy.lock()")
result = []


def worker():
    with mcrfpy.lock():
        result.append((audio.playing == (held,), audio.stop_all(), audio.playing))


t = threading.Thread(target=worker)
t.start()
while t.is_alive():
    mcrfpy.step(0.001)
t.join()
check(result == [(True, 1, ())], "listed and stopped there: %r" % (result,))

print("__init__ again: the old playback stops resolving to the object")
s = loop(mcrfpy.Sound, SOUND)
s.__init__(mcrfpy.SoundBuffer.tone(220, 0.5))
old, = audio.playing
check(old is not s and old.duration == 1.0 and s.duration == 0.5, "the old one has a wrapper of its own")
s.play()
check(audio.playing[0] is old and audio.playing[1] is s, "each is itself")
try:
    s.__init__("no/such/file.ogg")
    check(False, "__init__ with a missing file raises")
except RuntimeError:
    check(s.duration == 0.5 and s.playing, "a failed __init__ leaves the object as it was")
audio.stop_all()

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
