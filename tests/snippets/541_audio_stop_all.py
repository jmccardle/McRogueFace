# mcrf: objects=[Caption,InputState,Key,Music,Scene,Sound,SoundBuffer,Timer] verified=0.7.0-dev status=ok
# Stop all sounds - find what is playing and stop it, even with no reference to it
import mcrfpy


# region: on-exit
class Hums(mcrfpy.Scene):
    def on_exit(self):
        mcrfpy.audio.stop_all()   # audio plays on across a scene change unless you stop it
# endregion


scene = Hums("stop_all_sounds")
mcrfpy.current_scene = scene
status = mcrfpy.Caption(text="", pos=(40, 130), font_size=24, fill_color=(240, 190, 90))
scene.children.extend([
    mcrfpy.Caption(text="H: start a hum    M: start music    S: stop all sounds", pos=(40, 40), font_size=24),
    mcrfpy.Caption(text="L: stop only what loops", pos=(40, 80), font_size=24),
    status,
])


def start_hum():
    # Nothing keeps this Sound, and it plays on: the engine keeps a playing one alive.
    mcrfpy.Sound(mcrfpy.SoundBuffer.tone(110, 1.0), volume=20, loop=True).play()


def start_music():
    music = mcrfpy.Music("assets/sfx/splat1.ogg")
    music.volume = 40
    music.play()


# region: stop-some
def stop_loops():
    for source in mcrfpy.audio.playing:   # the Sound and Music objects playing now
        if source.loop:
            source.stop()
# endregion


actions = {
    mcrfpy.Key.H: start_hum,
    mcrfpy.Key.M: start_music,
    mcrfpy.Key.L: stop_loops,
    mcrfpy.Key.S: mcrfpy.audio.stop_all,   # every Sound and Music, whoever started it
}


def on_key(key, action):
    if action == mcrfpy.InputState.PRESSED and key in actions:
        actions[key]()
        return True


def show(timer=None, runtime=0):
    status.text = f"playing now: {len(mcrfpy.audio.playing)}"


scene.on_key = on_key
show()
refresh = mcrfpy.Timer("audio_status", show, 100)
