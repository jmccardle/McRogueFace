"""An audio device the test itself clocks (#833), for the tests about playback rate and position.

SDL's "disk" audio driver writes what the mixer plays to a file. Here that file is a named pipe
the test reads: when the pipe is full the device's thread waits in write(), so the device plays
exactly as many frames as the test reads, plus the few that fit in the buffers between them
(IN_FLIGHT). Nothing is compared with a clock, so a loaded machine changes how long a test takes
and nothing else. The frames read are also the mixer's real output: a test can count them.

Use, at the top of a test (the engine it runs in has audio off, being headless):

    import _audio_pipe
    device = _audio_pipe.open_device(__file__)   # re-runs the test in a child with --audio-on,
                                                 # and exits; returns only in that child
    device.play(n)       # let the device play n more frames; returns how many were not silence
"""
import array
import atexit
import fcntl
import os
import signal
import subprocess
import sys
import tempfile

import mcrfpy

RATE = 44100          # frames per second of the device; 16-bit stereo
FRAME_BYTES = 4
PERIOD = 256          # frames the device mixes at a time
_PIPE_BYTES = 4096    # the smallest pipe Linux makes
_STDIO_BYTES = 4096   # the C library's buffer in SDL's file stream
# Frames the device may have mixed that the test has not read yet: the pipe, the file stream's
# buffer, and a period being mixed on either side of them.
IN_FLIGHT = (_PIPE_BYTES + _STDIO_BYTES) // FRAME_BYTES + 2 * PERIOD
_VAR = "MCRF_TEST_AUDIO_PIPE"


class Device:
    def __init__(self):
        if not mcrfpy.config.audio_enabled:
            raise RuntimeError("audio is off in this engine: run it with --audio-on")
        path = os.environ[_VAR]
        # Closing our end while the device still writes must be an error to it, not a signal.
        signal.signal(signal.SIGPIPE, signal.SIG_IGN)
        self._fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)   # a reader, before any writer
        os.set_blocking(self._fd, True)
        if fcntl.fcntl(self._fd, fcntl.F_SETPIPE_SZ, _PIPE_BYTES) != _PIPE_BYTES:
            raise RuntimeError("the audio pipe is not %d bytes" % _PIPE_BYTES)
        self.played = 0
        # The engine opens the device with its first Sound or Music and closes it with the last.
        # Closing waits for the device's thread, which may be waiting for us to read: so this
        # keeps the device open, and at exit the pipe goes first (atexit runs the last
        # registered first, and the engine's own teardown was registered at import).
        self._keep_open = mcrfpy.Sound(mcrfpy.SoundBuffer.tone(440, 0.01))
        atexit.register(os.close, self._fd)

    def play(self, frames):
        """Let the device play `frames` more frames. Returns how many of them had sound."""
        data = b""
        while len(data) < frames * FRAME_BYTES:
            got = os.read(self._fd, frames * FRAME_BYTES - len(data))
            if not got:
                raise RuntimeError("no audio device is open on the pipe")
            data += got
        self.played += frames
        left = array.array("h", data)[::2]
        return len(left) - left.count(0)

    def finish(self, sound, limit):
        """Play until `sound` stops by itself, then what is in flight. Returns the frames that
        had sound. Gives up, still playing, after `limit` frames (a sound that never ends)."""
        heard = 0
        start = self.played
        while sound.playing and self.played - start < limit:
            heard += self.play(PERIOD)
        return heard + self.play(IN_FLIGHT)


def environment(directory):
    """The environment of a child engine whose audio device is a pipe made in `directory`. The
    child makes its own Device() before any sound."""
    pipe = os.path.join(directory, "audio")
    os.mkfifo(pipe)
    return dict(os.environ, SDL_AUDIO_DRIVER="disk", SDL_AUDIO_DISK_OUTPUT_FILE=pipe,
                SDL_AUDIO_DISK_TIMESCALE="0",   # no sleeping: only the pipe paces the device
                SDL_AUDIO_FORMAT="S16LE", SDL_AUDIO_CHANNELS="2", SDL_AUDIO_FREQUENCY=str(RATE),
                SDL_AUDIO_DEVICE_SAMPLE_FRAMES=str(PERIOD), **{_VAR: pipe})


def open_device(test_file):
    if _VAR in os.environ:
        return Device()
    with tempfile.TemporaryDirectory() as tmp:
        run = subprocess.run([sys.executable, "--headless", "--audio-on", "--exec",
                              os.path.abspath(test_file)], capture_output=True, text=True,
                             env=environment(tmp))
    sys.stdout.write(run.stdout[-6000:])
    sys.stderr.write(run.stderr[-3000:])
    if run.returncode != 0:
        print("FAIL: the --audio-on child exited %d" % run.returncode)
        sys.exit(1)
    sys.exit(0)
