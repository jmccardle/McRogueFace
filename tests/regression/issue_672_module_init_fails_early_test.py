"""#672: PyInit_mcrfpy must not drop part of the module when its init fails.

mcrfpy is built once, at engine startup, before any script runs, and none of its
parts can be made to fail from a script. So this test has two halves:

1. Inspection of the module's create function (mcrfpy_module_create in
   src/McRFPy_API.cpp): no error is cleared, and the result of every call that adds
   to the module or can fail (PyType_Ready, PyModule_Add*, create_enum_class,
   PyDict_SetItemString, PyRun_SimpleString, the automation and clipboard
   submodules) is tested in the same statement. PyModule_AddObject (leaks its
   argument on failure) is not used.
2. The module as built: the automation and clipboard submodules, their
   sys.modules entries, every enum class and every singleton are present.
"""
import os
import re
import sys

import mcrfpy


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


here = os.path.dirname(os.path.abspath(__file__))
src_path = os.path.join(here, "..", "..", "src", "McRFPy_API.cpp")
with open(src_path, encoding="utf-8") as f:
    src = f.read()

# The definition, not the forward declaration.
m = re.search(r"static PyObject\* mcrfpy_module_create\([^)]*\)\s*\{", src)
if m is None:
    fail("the definition of mcrfpy_module_create was not found in " + src_path)
start = m.start()
# The body ends at the first closing brace in column 0.
end = src.find("\n}\n", start)
if end < 0:
    fail("end of mcrfpy_module_create not found")
body = src[start:end]
# Drop comments and the embedded Python source of the web build's open() patch.
body = re.sub(r'R"\((.|\n)*?\)"', 'R""', body)
body = re.sub(r"//[^\n]*", "", body)
body = re.sub(r"/\*(.|\n)*?\*/", "", body)
body = re.sub(r'"(\\.|[^"\\\n])*"', '""', body)   # string literals

if "PyErr_Clear" in body:
    fail("mcrfpy_module_create clears an error instead of failing the import")
if re.search(r"\bPyModule_AddObject\s*\(", body):
    fail("mcrfpy_module_create uses PyModule_AddObject (leaks on failure); "
         "use PyModule_AddObjectRef and test its result")

checked_calls = [
    r"PyType_Ready", r"PyModule_Add\w*", r"\w+::create_enum_class",
    r"PyDict_SetItemString", r"PyRun_SimpleString", r"\w+::init_automation_module",
    r"PyClipboard::init_module",
    r"PyLock::init", r"register_atexit_release",
]
call_re = re.compile(r"\b(" + "|".join(checked_calls) + r")\s*\(")
unchecked = []
stmts = re.split(r"[;{}]", body)
for n, stmt in enumerate(stmts):
    m = call_re.search(stmt)
    if m is None:
        continue
    # The call's result must be tested where it is made: the call is inside the
    # condition of an if ("if (...call(...)...)", not "if (x) call(...)"),
    head = stmt[:m.start()]
    cond = None
    for cond in re.finditer(r"\bif\s*\(", head):
        pass
    if cond is not None:
        depth = 0
        for ch in head[cond.start():]:
            depth += (ch == "(") - (ch == ")")
        if depth > 0:
            continue
    # or held in a PyRef that the very next statement tests: "if (!name".
    held = re.match(r"\s*mcrf::PyRef\s+(\w+)\s*\(\s*$", head)
    if held and n + 1 < len(stmts) and \
            re.match(r"\s*if\s*\(\s*!\s*" + held.group(1) + r"\b", stmts[n + 1]):
        continue
    unchecked.append(" ".join(stmt.split()))
if unchecked:
    fail("results not tested in mcrfpy_module_create:\n  " + "\n  ".join(unchecked))

# The module as built.
automation = getattr(mcrfpy, "automation", None)
if automation is None:
    fail("mcrfpy.automation is missing")
if sys.modules.get("mcrfpy.automation") is not automation:
    fail("sys.modules['mcrfpy.automation'] is not mcrfpy.automation")
from mcrfpy import automation as imported
if imported is not automation:
    fail("'from mcrfpy import automation' gave a different object")

clipboard = getattr(mcrfpy, "clipboard", None)
if clipboard is None:
    fail("mcrfpy.clipboard is missing")
if sys.modules.get("mcrfpy.clipboard") is not clipboard:
    fail("sys.modules['mcrfpy.clipboard'] is not mcrfpy.clipboard")

import enum
for name in ("FOV", "Transition", "Easing", "Traversal", "Key", "MouseButton",
             "InputState", "Perspective", "Heuristic", "Alignment", "TextBaseline",
             "Behavior", "Trigger"):
    cls = getattr(mcrfpy, name, None)
    if not (isinstance(cls, type) and issubclass(cls, enum.Enum)):
        fail("mcrfpy.%s is missing or not an enum: %r" % (name, cls))

for name, tname in (("keyboard", "Keyboard"), ("mouse", "Mouse"),
                    ("window", "Window"), ("config", "EngineConfig")):
    obj = getattr(mcrfpy, name, None)
    if type(obj).__name__ != tname:
        fail("mcrfpy.%s is %r, expected a %s" % (name, obj, tname))
if mcrfpy.Grid is not mcrfpy.GridView:
    fail("mcrfpy.Grid is not mcrfpy.GridView")
if not issubclass(mcrfpy.TextureWarning, UserWarning):
    fail("mcrfpy.TextureWarning is missing")
if not isinstance(mcrfpy.__version__, str):
    fail("mcrfpy.__version__ is missing")

print("PASS")
sys.exit(0)
