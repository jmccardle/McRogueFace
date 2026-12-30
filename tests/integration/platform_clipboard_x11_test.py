"""#731 B3: mcrfpy.clipboard is the X11 system clipboard, both ways, with non-ASCII text.

  * read: another X client (xclip) owns the CLIPBOARD selection with UTF-8 text; the windowed
    engine's mcrfpy.clipboard.get() returns it exactly;
  * write: the engine sets the clipboard; another client (xclip -o) reads it exactly. An X11
    selection is served by its owner when the owner processes its events, which the engine does
    in a frame's input pass: a timer runs frames until xclip has its answer.

tests/integration/clipboard_system_test.py is the same check between two engines.
SKIPs without xdotool, xclip or Xvfb.
"""
import subprocess

import _x11_input as x

x.need_tools("xclip")

IN_TEXT = "héllo ✓ 日本語 \U0001F600 in"
OUT_TEXT = "wörld ✓ 中文 \U0001F680 out"

CHILD = r'''
IN_TEXT = %r
OUT_TEXT = %r
got = mcrfpy.clipboard.get()
print("READ " + ascii(got), flush=True)
mcrfpy.clipboard.set(OUT_TEXT)
reader = subprocess.Popen(["xclip", "-o", "-selection", "clipboard", "-t", "UTF8_STRING"],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
sc = mcrfpy.Scene("clip"); mcrfpy.current_scene = sc
def collect(timer, runtime):
    # The engine answers xclip's request in a frame's input pass, but an X client's replies
    # leave its buffer at its next request to the server; mouse.left (a pointer query, a round
    # trip on the same connection) is one.
    mcrfpy.mouse.left
    if reader.poll() is None:
        return
    out, err = reader.communicate()
    print("XCLIP " + ascii(out.decode("utf-8", "replace")) + " rc=%%d" %% reader.returncode,
          flush=True)
    if reader.returncode:
        print("XCLIP-ERR " + ascii(err.decode("utf-8", "replace")), flush=True)
    done()
mcrfpy.Timer("collect", collect, 20)
handlers_run_next()
''' % (IN_TEXT, OUT_TEXT)

with x.Display() as d:
    owner = subprocess.Popen(["xclip", "-i", "-selection", "clipboard", "-t", "UTF8_STRING",
                              "-loops", "1", "-quiet"],
                             stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL, env=d.env)
    owner.stdin.write(IN_TEXT.encode("utf-8"))
    owner.stdin.close()
    try:
        rc, lines, err = d.run_child(CHILD)
    finally:
        if owner.poll() is None:
            owner.kill()
        owner.wait()

check = x.Checks()
x.report_child(check, rc, lines, err)
read = [l[5:] for l in lines if l.startswith("READ ")]
check(read == [ascii(IN_TEXT)], "get() returns the text another client owns: %r" % (read,))
wrote = [l[6:] for l in lines if l.startswith("XCLIP ")]
check(wrote == [ascii(OUT_TEXT) + " rc=0"], "another client reads the text set(): %r %r"
      % (wrote, [l for l in lines if l.startswith("XCLIP-ERR")]))
check.finish()
