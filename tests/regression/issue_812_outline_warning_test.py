import mcrfpy, sys, warnings, subprocess

def run(kind):
    scene = mcrfpy.Scene("s"); mcrfpy.current_scene = scene
    def mk(outline, clip=False, cache=False):
        f = mcrfpy.Frame(pos=(10, 10), size=(60, 60), outline=outline)
        if clip:
            f.clip_children = True
            f.children.append(mcrfpy.Frame(pos=(1, 1), size=(5, 5)))
        f.cache_subtree = cache
        scene.children.append(f)
        return f
    with warnings.catch_warnings(record=True) as w:
        warnings.simplefilter("always")
        if kind == "two":
            mk(4, clip=True); mk(3, cache=True)
        elif kind == "zero":
            mk(0, clip=True); mk(0, cache=True)
        elif kind == "plain":
            mk(4)
        elif kind == "negative":
            mk(-4, clip=True)
        elif kind == "error":
            warnings.simplefilter("error")
            mk(4, cache=True)
        for _ in range(2):
            mcrfpy.automation.screenshot("812_tmp.png")
        return [x for x in w if issubclass(x.category, mcrfpy.RenderWarning)]

import os
k = os.environ.get("MCRF_812_MODE")
if k:
    ws = run(k)
    print("COUNT", len(ws))
    sys.exit(0)

exe = sys.executable if os.path.basename(sys.executable) == "mcrogueface" else "./mcrogueface"
def child_count(k):
    r = subprocess.run([exe, "--headless", "--exec", os.path.abspath(__file__)],
                       capture_output=True, text=True, timeout=60,
                       env=dict(os.environ, MCRF_812_MODE=k))
    return r
exp = {"two": 1, "zero": 0, "plain": 0, "negative": 0}
for k, n in exp.items():
    r = child_count(k)
    assert f"COUNT {n}" in r.stdout, (k, n, r.stdout, r.stderr)
r = child_count("error")
# simplefilter("error") makes the draw-time warning an exception: #569 policy, reported, run fails
assert "RenderWarning" in r.stderr or "outline is not drawn" in r.stderr, r.stderr
assert r.stderr.count("outline is not drawn") == 1, r.stderr
# reported through print_callback_exception (as TextureWarning is), and the script went on: the
# child's own sys.exit(0) decides the status, as for any caught-by-nobody callback error (#581)
assert "COUNT" in r.stdout, r.stdout
print("PASS")
sys.exit(0)
