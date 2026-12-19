"""#730 (plan-730 §5.2, decision D7): the C++ Python line lexer behind TextArea(syntax="python").

- Its tables are keyword.kwlist, keyword.softkwlist and dir(builtins) of the running interpreter.
- TextArea.highlight() colours every character of a corpus as _pyrepl.utils.gen_colors does
  (the oracle; the build tree's stdlib has _pyrepl, packages do not, which is why it is the
  oracle and not the implementation). Compared per character; newlines are not compared.
- The editor draws the tags through palette 16-25 = theme.syntax_*, read live; an edit re-lexes
  the lines after it when it changes their start state (an opened triple-quoted string); Enter
  after a ':' indents four more; color=False and syntax=None draw plain text.
"""
import atexit
import builtins
import keyword
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402
from _pyrepl.utils import gen_colors  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf730_tas_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def tags_highlight(src):
    t = [None] * len(src)
    for a, b, tag in mcrfpy.TextArea.highlight(src):
        for i in range(a, b):
            t[i] = tag
    return t


def tags_oracle(src):
    t = [None] * len(src)
    for cs in gen_colors(src):
        for i in range(cs.span.start, cs.span.end + 1):
            t[i] = cs.tag
    return t


def single(name):
    spans = mcrfpy.TextArea.highlight(name)
    return spans[0][2] if len(spans) == 1 and spans[0][:2] == (0, len(name)) else None


# ---- the tables ------------------------------------------------------------------------------
for kw in keyword.kwlist:
    want = "keyword_constant" if kw in ("True", "False", "None") else "keyword"
    got = single(kw)
    if got != want:
        check(False, f"keyword {kw!r}: {got}")
check(True, f"every keyword.kwlist entry ({len(keyword.kwlist)}) is a keyword")
names = [n for n in dir(builtins) if not n.startswith("_") and not keyword.iskeyword(n)]
missing = [n for n in names if single(n) != "builtin"]
check(missing == [], f"every dir(builtins) name is a builtin: missing {missing}")
gone = ["reduce", "unicode", "xrange", "raw_input", "execfile", "apply", "basestring", "long", "cmp", "file",
        "intern", "coerce", "buffer", "reload"]
extra = [n for n in gone if single(n) == "builtin"]
check(extra == [], f"names that are not builtins are not coloured: {extra}")
for soft in keyword.softkwlist:
    src = {"match": "match (x):\n    pass\n", "case": "match x:\n    case 1:\n        pass\n",
           "_": "match x:\n    case _:\n        pass\n", "type": "type X = int\n", "lazy": "lazy import os\n"}[soft]
    if soft not in ("match", "case", "_", "type", "lazy"):
        check(False, f"soft keyword {soft!r} has no test source: the lexer's rules need updating")
        continue
    i = src.index(soft if soft != "_" else "_:")
    check(tags_highlight(src)[i] == "soft_keyword", f"soft keyword {soft!r} in context")
check(sorted(keyword.softkwlist) == ["_", "case", "lazy", "match", "type"],
      f"the soft keywords the lexer knows: {keyword.softkwlist}")

# ---- parity with gen_colors ------------------------------------------------------------------
CORPUS = [
    "import os\nfrom sys import path as p\n",
    "def f(a, b=1, *args, **kw) -> None:\n    return a + b\n",
    "class C(Base, metaclass=M):\n    x: int = 0\n    def m(self): ...\n",
    "x = [i ** 2 for i in range(10) if i % 2]\n",
    "print(len('abc'), str.upper, obj.print, obj.len(1))\n",
    "s = 'single' + \"double\" + '''triple\nspans''' + \"\"\"more\"\"\"\n",
    "b = b'bytes' + rb'raw\\d' + Rb\"x\" + u'uni' + r'\\n'\n",
    "n = 1 + 1.5 + .5 + 1e10 + 1.5e-3 + 3j + 0xFF + 0o17 + 0b1010 + 1_000_000 + 0x_ff\n",
    "f'plain {x} and {y!r} and {z:>10} and {w:{width}.{prec}f} and {{literal}}'\n",
    "f\"{x=}\" + f'{a[1]}' + f'{d[\"k\"]}' + rf'{x}\\n'\n",
    "t'{x}' + f'''multi\n{line}\nfstring'''\n",
    "# a comment\nx = 1  # trailing\n",
    "if a and not b or c is None:\n    pass\nelif x in y:\n    raise ValueError('bad')\nelse:\n    del z\n",
    "try:\n    pass\nexcept (KeyError, OSError) as e:\n    print(e)\nfinally:\n    x = True\n",
    "async def g():\n    await h()\n    async with a as b:\n        yield from c\n",
    "match command.split():\n    case [action]:\n        pass\n    case [action, obj]:\n        pass\n    case Point(x=0, y=0):\n        print('origin')\n    case _:\n        pass\n",
    "match = 1\nmatch.x = 2\ncase = 3\nprint(match, case)\ntype = 4\n",
    "type Point = tuple[float, float]\ntype(x)\n",
    "lazy import json\nlazy from os import path\nlazy = 5\n",
    "x = lambda a: a + 1\nnonlocal_ = global_ = 1\n",
    "@decorator\ndef h():\n    return\n",
    "x = (1,\n     2,\n     match)\n",
    "a = b if c else d\nwhile True: break\n",
    "x = y @ z; w = x // 2; v **= 3; u >>= 1; t := 0\n",
    "s = 'a\\'b' + \"c\\\"d\"\n",
    "x = '''unterminated\nstill going\n",
    "def\nf(): pass\n",
    "class Foo: pass\nFoo.bar = staticmethod(len)\n",
    "print(*args, sep='')\nassert isinstance(x, (int, float))\n",
    "x = {'a': 1, **other}\ny = {1, 2}\n",
    "if x:\n    match y:\n        case {'k': v}:\n            pass\n",
    "with open('f') as fh, open('g') as gh:\n    data = fh.read()\n",
    "x = \"\"\"doc\n  with 'quotes' and \"more\"\n\"\"\"\ny = 2\n",
    "f'{x:%Y-%m-%d}' + f'{a!s:^{n}}'\n",
    "names = __builtins__ + _private + Ellipsis + NotImplemented\n",
]
mismatch = 0
for src in CORPUS:
    a, b = tags_highlight(src), tags_oracle(src)
    diff = [i for i in range(len(src)) if src[i] != "\n" and a[i] != b[i]]
    if diff:
        mismatch += 1
        i = diff[0]
        check(False, f"differs from gen_colors at {i} ({src[max(0, i - 10):i + 10]!r}): {a[i]} vs {b[i]} in {src!r}")
check(mismatch == 0, f"{len(CORPUS)} corpus texts coloured as gen_colors colours them")
check(mcrfpy.TextArea.highlight("x = 1", syntax=None) == [], "syntax=None: no spans")
try:
    mcrfpy.TextArea.highlight("x", syntax="rust")
    check(False, "an unknown syntax raises ValueError")
except ValueError:
    check(True, "an unknown syntax raises ValueError")
UNI = "\u00e9 = '\u00fc'"
check(mcrfpy.TextArea.highlight(UNI) == [(2, 3, "op"), (4, 7, "string")],
      f"offsets are code points: {mcrfpy.TextArea.highlight(UNI)}")

# ---- the editor draws it ---------------------------------------------------------------------
FULL = "\u2588"
theme = mcrfpy.theme
saved = theme.copy()
theme.input_bg = (0, 0, 0, 255)
theme.input_bg_focused = (0, 0, 0, 255)
theme.text = (255, 255, 255)
theme.syntax_comment = (255, 0, 0)
theme.syntax_string = (0, 255, 0)
theme.syntax_number = (0, 0, 255)
theme.caret_blink = 0.0
PAD = int(theme.padding)
sc = mcrfpy.Scene("t730_syntax")
mcrfpy.current_scene = sc
POS = (10, 10)
ta = mcrfpy.TextArea(pos=POS, size=(500, 300), syntax="python",
                     text="#" + FULL + "\n'" + FULL + "'\nx" + FULL + "\nx" + FULL)
sc.children.append(ta)
CW, CH = int(ta.cell_size.x), int(ta.cell_size.y)
_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMP, f"s{_n[0]}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def cell_px(img, cx, cy):
    w, h, ch, data = img
    x = POS[0] + PAD + cx * CW + CW // 2
    y = POS[1] + PAD + cy * CH + CH // 2
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


check(ta.syntax == "python", "syntax property")
img = shot()
check(cell_px(img, 1, 0) == (255, 0, 0), f"a comment in theme.syntax_comment: {cell_px(img, 1, 0)}")
check(cell_px(img, 1, 1) == (0, 255, 0), f"a string in theme.syntax_string: {cell_px(img, 1, 1)}")
check(cell_px(img, 1, 2) == (255, 255, 255), f"an unknown character in theme.text: {cell_px(img, 1, 2)}")
theme.syntax_comment = (255, 128, 0)
img = shot()
check(cell_px(img, 1, 0) == (255, 128, 0), f"a theme change recolours it: {cell_px(img, 1, 0)}")

# opening a triple-quoted string re-lexes the lines after it; closing it restores them
ta.cursor = (1, 0)
automation.click((POS[0] + PAD + 1, POS[1] + PAD + CH + CH // 2))
automation.typewrite("''")
img = shot()
check(cell_px(img, 1, 2) == (0, 255, 0) and cell_px(img, 1, 3) == (0, 255, 0),
      f"an opened ''' string colours the later lines: {cell_px(img, 1, 2)} {cell_px(img, 1, 3)}")
automation.hotkey("ctrl", "z")
img = shot()
check(ta.text.splitlines()[1] == "'" + FULL + "'" and cell_px(img, 1, 2) == (255, 255, 255),
      f"undoing it restores them: {ta.text.splitlines()[1]!r} {cell_px(img, 1, 2)}")

# toggles
ta.color = False
img = shot()
check(cell_px(img, 1, 1) == (255, 255, 255), "color=False draws plain text")
ta.color = True
ta.syntax = None
img = shot()
check(cell_px(img, 1, 1) == (255, 255, 255) and ta.syntax is None, "syntax=None draws plain text")
ta.syntax = "python"
img = shot()
check(cell_px(img, 1, 1) == (0, 255, 0), "and back")
try:
    ta.syntax = "rust"
    check(False, "an unknown syntax raises ValueError")
except ValueError:
    check(True, "an unknown syntax raises ValueError")

# Enter after a ':' indents four more (not after a ':' in a string or comment)
ta.text = "if x:"
ta.cursor = (0, 5)
automation.keyDown("enter")
automation.keyUp("enter")
check(ta.text == "if x:\n    " and ta.cursor == (1, 4), f"Enter after ':' indents: {ta.text!r}")
ta.text = "x = ':'"
ta.cursor = (0, 7)
automation.keyDown("enter")
automation.keyUp("enter")
check(ta.text == "x = ':'\n", f"not after a ':' in a string: {ta.text!r}")
ta.text = "def f():  # comment:"
ta.cursor = (0, 20)
automation.keyDown("enter")
automation.keyUp("enter")
check(ta.text.endswith("\n    "), f"after a ':' before a comment: {ta.text!r}")
ta.syntax = None
ta.text = "if x:"
ta.cursor = (0, 5)
automation.keyDown("enter")
automation.keyUp("enter")
check(ta.text == "if x:\n", "plain text: no extra indent")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
