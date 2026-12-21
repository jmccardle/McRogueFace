#!/usr/bin/env python3
"""
lint_bindings.py - AST lint for hand-rolled CPython recipes in the binding layer (#430).

Parses src/**/*.{cpp,h} with tree-sitter-cpp (the same .venv-audit stack as
audit_pymethoddef.py) and flags the recipes that have already produced bugs:

  identity-alloc   tp_alloc (or Foo::pynew / PyObject_New) of an identity-bearing
                   type outside a constructor or a sanctioned converter. Breaks `x is x` and drops subclasses
                   (#369, #373, #429, #430).
  unclassified     tp_alloc whose type isn't in TYPE_CLASS (or can't be resolved).
                   Every allocated type must be classified as identity or value,
                   so a new type can't slip past identity-alloc by being unknown.
  cache-direct     PythonObjectCache:: used outside the cache itself and the
                   sanctioned converters. Each caller re-implements lookup or
                   assignSerial + weakref + registerObject.
  borrowed-leak    A new reference passed inline to a call that does NOT steal it
                   (PyDict_SetItemString(d, k, PyLong_FromLong(x)) leaks x, #413;
                   _click(self, PyTuple_New(0), kw) leaks the tuple).
  from-arg-owner   PyVector::from_arg() (new reference) whose result is neither
                   released nor returned in the same function (#414).
  missing-dealloc  A Python type whose object struct holds C++ members (shared_ptr,
                   weak_ptr, string, containers) but sets no tp_dealloc: tp_free never
                   runs their destructors, so whatever they own leaks (GridPoint leaked
                   its whole grid this way).
  pin-direct       The entity identity pin (UIEntity::pyobject) taken, released or
                   read as "the wrapper" outside its owner (#424, #429, #436).
  traverse-unguarded
                   A tp_traverse / tp_clear that reaches into the wrapped C++ object
                   (obj->data->...) without mcrf::owns_exclusively (or the drawable
                   traverseWrapper / clearWrapper built on it). The wrapper may share
                   that object with a scene or parent, so reporting what it holds let
                   the GC clear a live callback (segfault), and clearing it silently
                   dropped live handlers (#441).
  adopt-unchecked  A function that links a drawable or an Entity3D (#653) to a parent
                   (setParent(non-null), or the link_child() helper) without first calling
                   UIDrawable::canAdopt (or UICollection's can_link). Appending an
                   ancestor looped the parent chain and segfaulted (#442).
  entity-unlinked  An insert into an entity list (entities->push_back/insert, an
                   Entity3D's children_ (#653), or an entity collection's own
                   self->data) in a function that does not
                   call removeFromGrid() / removeFromViewport() first. The entity
                   stayed in its old grid too, or twice in this one (#447, #438); use
                   UIEntity::moveToGrid() / Entity3D::moveToViewport() /
                   Entity3D::moveToParent(). (Entity3D::removeFromViewport() leaves
                   whichever list holds it: a viewport's or a parent's.)
  text-unencoded   Text handed to or read from a backend text API (setString,
                   getString, setTitle, a window's create) in src/backend/ without going
                   through mcrf::from_utf8 / mcrf::to_utf8 (backend/sfml/SfmlUtf8.h).
                   SFML widens a bare std::string one byte per code point, so "╔" drew as
                   "â•”" (#477). String literals are exempt; src/platform/ implements the
                   shim. Engine code has no backend text API left (#755 S7): drawn text is
                   render::text::TextLayout, whose setString() takes the engine's UTF-8
                   std::string and decodes it in one place (mcrf::utf8::next_codepoint), and
                   window titles and the clipboard take UTF-8 (platform/Platform.h); a
                   backend string type there is a backend-leak finding.
  type-by-name     A type identified by its NAME (tp_name compared with strcmp / ==, directly or through
                   a local) or by a MODULE ATTRIBUTE looked up at call time (PyObject_GetAttrString on the
                   module, then used as the type of PyObject_TypeCheck / IsInstance) instead of by the
                   static type object. An object that merely calls itself "mcrfpy.Frame" passed and was
                   cast to the C struct; a real subclass was rejected; rebinding the module attribute
                   swapped the check (#559). Use PyObject_TypeCheck(obj, &mcrfpydef::PyXType).
  check-then-convert
                   A relational check of engine state (an `if` comparing `self->...` against something,
                   e.g. a bounds check), then a call that can run user code (argument conversion, __bool__,
                   a warning hook), then a use of the SAME state with no new check in between. The user
                   code can re-initialise the object, so the check described memory that is gone (#558).
                   Convert every argument first, then validate and use. Deliberately narrow: only
                   relational checks (not null checks, not call-result checks), only the listed
                   converter calls, only state read through `self->`.
  backend-type     A backend value, math or input-enum type spelled sf:: (sf::Vector2f,
                   sf::Color, sf::FloatRect, sf::Uint8, sf::Keyboard::Key, sf::Mouse::Left, ...)
                   outside the backends (src/platform/, src/backend/). Engine code uses the
                   engine types (mcrf::Vector2f, mcrf::Color, mcrf::Key, std::uint8_t, ...:
                   src/EngineTypes.h, engine structs since #755 S11), and the message names the
                   one to use. BACKEND_TYPES is the one list (#754). Any other sf:: name is
                   backend-leak's.
  backend-leak     Anything else of the backend in engine code (#755): an sf:: name (render,
                   window, event and audio objects, input queries, ...; the value types are
                   backend-type's), `namespace sf` (a forward declaration), `using namespace
                   sf`, an #include <SFML/...>, an #include of a backend/ header outside
                   src/backend/ (the backend defines the engine's factory functions instead:
                   render/DeviceFactory.h, platform/Platform.h) or of another backend's
                   header inside one, or of the web shim's sf:: stand-ins
                   (platform/SDL2Types.h, SDL2Renderer.h). Only src/backend/sfml/ and
                   src/platform/ may use SFML: src/backend/null/ is backend code (it may
                   include its own headers) with no SFML at all. Its baseline is its own
                   file, tools/lint_backend_baseline.txt (same format, also shrink-only; empty
                   since #755 S11). HARD_FILES (src/Common.h, src/EngineTypes.h: every engine
                   file includes them) can never be baselined: a finding there always fails,
                   and --update-baseline refuses it even with --allow-growth.

Findings are matched against tools/lint_bindings_baseline.txt (backend-leak:
tools/lint_backend_baseline.txt), keyed by
(rule, file, function, call text) with counts and no line numbers, so unrelated
edits don't churn it. The run fails on any finding the baseline doesn't cover,
and on baseline entries that no longer occur (delete them: the list only
shrinks). `--update-baseline` rewrites it but refuses to add entries unless
`--allow-growth` is given.

Usage:
    .venv-audit/bin/python3 tools/lint_bindings.py            # gate (CI / pre-commit)
    .venv-audit/bin/python3 tools/lint_bindings.py --all      # list every finding
    .venv-audit/bin/python3 tools/lint_bindings.py --summary  # counts per rule/file
    .venv-audit/bin/python3 tools/lint_bindings.py --update-baseline
"""
from __future__ import annotations

import argparse
import re
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

try:
    import tree_sitter_cpp
    from tree_sitter import Language, Parser
except ImportError as e:
    sys.stderr.write(
        "ERROR: tree-sitter / tree-sitter-cpp not installed.\n"
        "    python3 -m venv .venv-audit && .venv-audit/bin/pip install -r tools/requirements-audit.txt\n"
        f"(import error: {e})\n")
    sys.exit(2)

ROOT = Path(__file__).resolve().parent.parent
BASELINE = ROOT / "tools" / "lint_bindings_baseline.txt"
BACKEND_BASELINE = ROOT / "tools" / "lint_backend_baseline.txt"   # backend-leak only (#755)
_PARSER = Parser(Language(tree_sitter_cpp.language()))

# ---------------------------------------------------------------------------
# Policy tables
# ---------------------------------------------------------------------------

# Every type that is ever tp_alloc'd must be listed.
#   identity: wraps a C++ object that outlives the wrapper or is reachable from
#             several places, so Python must see one object (`is`), and a Python
#             subclass must come back as itself. Only constructors and the
#             sanctioned converters may allocate one.
#   value:    a fresh object per call is correct (copies, iterators, results).
TYPE_CLASS = {
    # drawables
    "PyUIFrameType": "identity", "PyUICaptionType": "identity",
    "PyUISpriteType": "identity", "PyUIGridViewType": "identity",
    "PyUILineType": "identity", "PyUICircleType": "identity",
    "PyUIArcType": "identity", "PyViewport3DType": "identity",
    "PyUIParticleEmitterType": "identity",  # #107
    # grid world
    "PyUIEntityType": "identity", "PyGridDataType": "identity",
    "PyColorLayerType": "identity", "PyTileLayerType": "identity",
    "PyTerminalLayerType": "identity",  # #550
    "PyThemeType": "identity",  # #730: mutable, shared by widgets (mcrfpy.theme)
    "PyUITextAreaType": "identity",  # #730: widgets
    "PyUITextInputType": "identity",
    "PyUIButtonType": "identity",
    "PyUIPanelType": "identity",
    "PyUIScrollViewType": "identity",
    "PyTreeNodeType": "identity",
    "PyUITreeViewType": "identity",
    "PyUIEntityCollectionType": "identity", "PyUICollectionType": "identity",
    "PyDijkstraMapType": "identity",
    # 3D
    "PyEntity3DType": "identity", "PyEntityCollection3DType": "identity",
    "PyModel3DType": "identity", "PyBillboardType": "identity",
    "PyVoxelGridType": "identity", "PyMeshLayerType": "identity",  # #645
    # shared resources
    "PyTextureType": "identity", "PyFontType": "identity",
    "PySoundBufferType": "identity", "PyTileSetFileType": "identity",
    "PySceneType": "identity", "PyWindowType": "identity",
    "PyTimerType": "identity", "PySoundType": "identity", "PyMusicType": "identity",
    # entity.perspective_map is documented as a live reference
    "PyDiscreteMapType": "identity",
    # accessors onto a parent-owned record: fresh per call, no state of their own
    "PyUIGridPointType": "value", "PyVoxelPointType": "value",
    "PyTreeNodeChildrenType": "value",  # #730: a view onto a TreeNode's children
    "PyWangSetType": "value", "PyAutoRuleSetType": "value",
    "PyMeshInstanceType": "value",  # #620: (layer, id) accessor; compares by that pair
    # values: fresh per call is correct
    "PyVectorType": "value", "PyColorType": "value",
    "PyAnimationType": "value", "PyAStarPathType": "value",
    "PyVisibilityMaskType": "value", "PyLayerEditType": "value",
    "PyUniformCollectionType": "value", "PyVoxelRegionType": "value",
    "PyBSPNodeType": "value", "PyBSPAdjacencyType": "value",
    "PyBSPAdjacentTilesType": "value", "PyBSPIterType": "value",
    "PyConsoleStreamType": "value",  # #730: the dev console's sys.stdout/stderr, per run
    "PyConsoleStdinType": "value",   # #730: the dev console's sys.stdin, per run (reads raise)
    "PyUICollectionIterType": "value", "PyUIEntityCollectionIterType": "value",
    "PyEntityCollection3DIterType": "value", "PyAStarPathIterType": "value",
}

# Functions allowed to allocate identity types and use PythonObjectCache:: --
# the cache-aware converters. Matched against the qualified function name.
# Empty by design: every converter is built on mcrf::cached_wrapper (src/PyWrap.h),
# which is exempt as the recipe's implementation. Add an entry only with a reason.
SANCTIONED: set = set()

# Files that implement the cache itself.
CACHE_IMPL_FILES = {"PythonObjectCache.cpp", "PythonObjectCache.h", "PyWrap.cpp", "PyWrap.h"}

# A new reference passed inline as an argument leaks unless the callee steals it.
# Callees that steal (or release) the argument at that index; "*" = any index.
STEALING_SINKS = {
    "PyTuple_SetItem": 2, "PyTuple_SET_ITEM": 2, "PyList_SetItem": 2,
    "PyList_SET_ITEM": 2, "PyModule_AddObject": 2,
    "Py_DECREF": "*", "Py_XDECREF": "*", "Py_CLEAR": "*",
    "Py_SETREF": 1, "Py_XSETREF": 1,
    # PyWrap.h helpers
    "mcrf::dict_steal": 2, "dict_steal": 2, "mcrf::PyRef": "*", "PyRef": "*",
    # InputRouter.h: a handler's return value, read under the one return rule and released (#730)
    "mcrf::input_result": 0, "input_result": 0,
}
# Format-string APIs steal an argument only for an "N" code; we accept any call whose
# format literal contains N rather than matching codes to argument positions.
FORMAT_APIS = {"Py_BuildValue", "PyObject_CallFunction", "PyObject_CallMethod"}
# Calls that return a new reference.
NEW_REF_CALL = re.compile(
    r"^(Py(Long|Float|Bool|Unicode|Bytes|Tuple|List|Dict|Set|Complex)_From\w*"
    r"|PyUnicode_FromFormat|Py_BuildValue|PyObject_Call\w*|PyObject_Str|PyObject_Repr"
    r"|PyTuple_New|PyList_New|PyDict_New|PyTuple_Pack|\w+_to_PyObject|PyVector::from_arg"
    r"|(\w+::)?pyobject_for|convert\w+ToPython"
    r"|.*(->|\.|::)(pyObject|pyobject_for)|mcrf::(to_python|live_wrapper))$")

# The identity pin (#436) may only be touched by its owners' choke points.
PIN_OWNERS = {"UIEntity::syncIdentityPin", "Entity3D::syncIdentityPin",
              "GridLayer::syncIdentityPin",   # #651
              "UIDrawable::updatePyIdentityPin", "UIDrawable::releasePyIdentity",
              "EngineWindow::syncIdentityPin", "EngineWindow::releasePython"}   # #731 B6

# ---------------------------------------------------------------------------
# AST helpers
# ---------------------------------------------------------------------------


def text(src: bytes, n) -> str:
    return src[n.start_byte:n.end_byte].decode("utf-8", "replace")


def walk(n):
    stack = [n]
    while stack:
        n = stack.pop()
        yield n
        stack.extend(reversed(n.children))


def enclosing_scope(n):
    """Nearest function_definition or lambda_expression."""
    while n is not None:
        if n.type in ("function_definition", "lambda_expression"):
            return n
        n = n.parent
    return None


def outer_function(n):
    while n is not None:
        if n.type == "function_definition":
            return n
        n = n.parent
    return None


def function_name(src: bytes, fn) -> str:
    if fn is None:
        return "<file-scope>"
    d = _function_declarator(fn.child_by_field_name("declarator"))
    if d is None:
        return "<unknown>"
    return text(src, d.child_by_field_name("declarator"))


def _function_declarator(d):
    """Descend pointer/reference declarators (`Foo& Foo::operator=(...)`), whose
    inner declarator isn't always a named field."""
    while d is not None and d.type != "function_declarator":
        nxt = d.child_by_field_name("declarator")
        if nxt is None:
            nxt = next((c for c in d.named_children if "declarator" in c.type), None)
        d = nxt
    return d


def scope_label(src: bytes, n) -> str:
    """Qualified function name; lambdas are named after their enclosing function or
    the designated initializer they're assigned to (e.g. `.tp_new` in a type)."""
    scope = enclosing_scope(n)
    if scope is not None and scope.type == "lambda_expression":
        p = scope.parent
        while p is not None and p.type not in ("initializer_pair", "function_definition"):
            p = p.parent
        if p is not None and p.type == "initializer_pair":
            return "<lambda " + text(src, p.children[0]).strip() + ">"
        return function_name(src, outer_function(n)) + "/<lambda>"
    return function_name(src, outer_function(n))


def parameter_names(src: bytes, scope) -> set[str]:
    names = set()
    if scope is None:
        return names
    decl = scope.child_by_field_name("declarator")
    if scope.type != "lambda_expression":
        decl = _function_declarator(decl)
    if decl is None:
        return names
    params = decl.child_by_field_name("parameters")
    if params is None:
        return names
    for p in params.named_children:
        d = p.child_by_field_name("declarator")
        while d is not None and d.type not in ("identifier",):
            d = d.child_by_field_name("declarator")
        if d is not None:
            names.add(text(src, d))
    return names


TYPE_TOKEN = re.compile(r"&\s*(?:mcrfpydef::)?(Py\w+Type)\b")


def resolve_alloc_type(src: bytes, field_expr) -> tuple[str, set[str]]:
    """Type allocated by `T->tp_alloc(...)`: see resolve_type_expr."""
    return resolve_type_expr(src, text(src, field_expr.child_by_field_name("argument")).strip(),
                             field_expr)


def resolve_type_expr(src: bytes, obj: str, field_expr) -> tuple[str, set[str]]:
    """Return ("param", {}) when the expression is a caller-supplied type (a
    constructor or classmethod), else ("types", {PyXType, ...}) from the
    assignments to the variable in scope, or ("unresolved", {expr})."""
    obj = re.sub(r"^\(\s*PyTypeObject\s*\*\s*\)\s*", "", obj)
    m = TYPE_TOKEN.search("&" + obj.lstrip("&(").rstrip(")"))
    if m and obj.lstrip("(&").startswith(("mcrfpydef::", "Py")):
        return "types", {m.group(1)}
    if not re.fullmatch(r"\w+", obj):
        return "unresolved", {obj}
    scope = enclosing_scope(field_expr)
    if obj in parameter_names(src, scope):
        return "param", set()
    if scope is None:
        return "unresolved", {obj}
    # The nearest assignment before the call wins (a switch may reassign `type`
    # once per case).
    body = src[scope.start_byte:field_expr.start_byte].decode("utf-8", "replace")
    assigns = list(re.finditer(r"\b" + re.escape(obj) + r"\s*=\s*([^;]+);", body))
    if not assigns:
        return "unresolved", {obj}
    rhs = assigns[-1].group(1)
    found = set(TYPE_TOKEN.findall(rhs))
    if found:
        return "types", found
    cast = re.fullmatch(r"\s*\(\s*PyTypeObject\s*\*\s*\)\s*(\w+)\s*", rhs)
    if cast and cast.group(1) in parameter_names(src, scope):
        return "param", set()
    return "unresolved", {obj}


# ---------------------------------------------------------------------------
# Rules
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class Finding:
    rule: str
    file: str
    line: int
    function: str
    detail: str

    @property
    def key(self) -> str:
        return f"{self.rule}|{self.file}|{self.function}|{self.detail}"


def is_sanctioned(fn: str, rel: str) -> bool:
    return fn in SANCTIONED or f"{fn}@{Path(rel).name}" in SANCTIONED


def callee_name(src: bytes, call) -> str:
    f = call.child_by_field_name("function")
    return text(src, f).strip() if f is not None else ""


def lint_file(path: Path) -> list[Finding]:
    src = path.read_bytes()
    rel = path.relative_to(ROOT).as_posix()
    tree = _PARSER.parse(src)
    out: list[Finding] = []

    def add(rule, node, detail):
        out.append(Finding(rule, rel, node.start_point[0] + 1,
                           scope_label(src, node), " ".join(detail.split())))

    for n in walk(tree.root_node):
        # tp_alloc ---------------------------------------------------------
        if n.type == "field_expression":
            field = n.child_by_field_name("field")
            if field is None or text(src, field) != "tp_alloc":
                continue
            kind, types = resolve_alloc_type(src, n)
            fn = scope_label(src, n)
            if kind == "param":
                continue
            if kind == "unresolved":
                add("unclassified", n, f"tp_alloc via {', '.join(sorted(types))}")
                continue
            for t in sorted(types):
                cls = TYPE_CLASS.get(t)
                if cls is None:
                    add("unclassified", n, f"tp_alloc {t}")
                elif cls == "identity" and not is_sanctioned(fn, rel):
                    add("identity-alloc", n, f"tp_alloc {t}")

        # PythonObjectCache:: -------------------------------------------------
        elif n.type == "qualified_identifier" and n.parent is not None \
                and n.parent.type != "qualified_identifier":
            if not text(src, n).startswith("PythonObjectCache::"):
                continue
            if path.name in CACHE_IMPL_FILES or is_sanctioned(scope_label(src, n), rel):
                continue
            stmt = n
            while stmt.parent is not None and stmt.parent.type in (
                    "call_expression", "field_expression", "argument_list"):
                stmt = stmt.parent
            m = re.search(r"getInstance\(\)\s*\.\s*(\w+)", text(src, stmt))
            add("cache-direct", n, f"PythonObjectCache.{m.group(1) if m else '?'}")

        # calls ---------------------------------------------------------------
        elif n.type == "call_expression":
            name = callee_name(src, n)
            args = n.child_by_field_name("arguments")
            if args is not None:
                check_inline_new_refs(src, n, name, args.named_children, add)
                # Other wrapper-construction routes: Foo::pynew(type, ...),
                # PyObject_New(Obj, type), PyObject_GC_New(Obj, type).
                argv = args.named_children
                tnode = None
                if re.fullmatch(r"\w+::pynew", name) and argv:
                    tnode = argv[0]
                elif name in ("PyObject_New", "PyObject_GC_New") and len(argv) >= 2:
                    tnode = argv[1]
                if tnode is not None:
                    kind, types = resolve_type_expr(src, text(src, tnode).strip(), n)
                    fn = scope_label(src, n)
                    via = name.split("::")[-1]
                    if kind == "unresolved":
                        add("unclassified", n, f"{via} via {', '.join(sorted(types))}")
                    elif kind == "types":
                        for t in sorted(types):
                            cls = TYPE_CLASS.get(t)
                            if cls is None:
                                add("unclassified", n, f"{via} {t}")
                            elif cls == "identity" and not is_sanctioned(fn, rel):
                                add("identity-alloc", n, f"{via} {t}")
            if name == "PyVector::from_arg":
                check_from_arg(src, n, add)

    out.extend(check_pin(src, tree, rel))
    out.extend(check_dealloc(src, tree, rel))
    out.extend(check_traverse(src, tree, rel))
    out.extend(check_adopt(src, tree, rel))
    out.extend(check_entity_link(src, tree, rel))
    out.extend(check_text_encoding(src, tree, rel))
    out.extend(check_backend_types(src, tree, rel))
    out.extend(check_backend_leak(src, tree, rel))
    out.extend(check_type_by_name(src, tree, rel))
    out.extend(check_then_convert(src, tree, rel))
    return out


# #559: a type is identified by its type OBJECT. Comparing tp_name, or fetching a type from the module at
# call time, is how an object that merely CALLS itself "mcrfpy.Frame" got cast to the C struct.
STRING_COMPARES = {"strcmp", "strncmp", "strcasecmp", "std::strcmp", "std::strncmp"}
MODULE_ATTR_ARG = re.compile(r"\b(mcrf_module|mcrfpy_module|module)\b")
TYPE_CHECKS = {"PyObject_TypeCheck", "PyObject_IsInstance", "PyType_IsSubtype"}


def check_type_by_name(src: bytes, tree, rel: str) -> list:
    out = []
    for fn in walk(tree.root_node):
        if fn.type != "function_definition":
            continue
        body = fn.child_by_field_name("body")
        if body is None:
            continue
        label = scope_label(src, fn)
        nodes = list(walk(body))
        # locals initialised from / assigned an expression that reads tp_name
        tainted = set()
        for n in nodes:
            if n.type == "init_declarator":
                d, v = n.child_by_field_name("declarator"), n.child_by_field_name("value")
                if d is not None and v is not None and "tp_name" in text(src, v):
                    tainted.add(text(src, d).strip().lstrip("*& "))
            elif n.type == "assignment_expression":
                lft, rgt = n.child_by_field_name("left"), n.child_by_field_name("right")
                if lft is not None and rgt is not None and "tp_name" in text(src, rgt):
                    tainted.add(text(src, lft).strip())

        def names_type(node_text: str) -> bool:
            if "tp_name" in node_text:
                return True
            return any(re.search(rf"\b{re.escape(t)}\b", node_text) for t in tainted)

        for n in nodes:
            if n.type == "call_expression":
                name = callee_name(src, n)
                args = n.child_by_field_name("arguments")
                if name in STRING_COMPARES and args is not None and names_type(text(src, args)):
                    out.append(Finding("type-by-name", rel, n.start_point[0] + 1, label,
                                       f"{name}() on tp_name"))
            elif n.type == "binary_expression":
                op = n.child_by_field_name("operator")
                lft, rgt = n.child_by_field_name("left"), n.child_by_field_name("right")
                if op is None or text(src, op) not in ("==", "!=") or lft is None or rgt is None:
                    continue
                lt, rt = text(src, lft), text(src, rgt)
                if (names_type(lt) and rt.lstrip().startswith('"')) or (names_type(rt) and lt.lstrip().startswith('"')):
                    out.append(Finding("type-by-name", rel, n.start_point[0] + 1, label,
                                       "tp_name compared with a string literal"))
        # a type fetched from the module, then used as the type of a type check
        fetched = {}
        for n in nodes:
            if n.type == "init_declarator":
                v = n.child_by_field_name("value")
                d = n.child_by_field_name("declarator")
                if v is None or d is None:
                    continue
                for c in walk(v):
                    if c.type == "call_expression" and callee_name(src, c) == "PyObject_GetAttrString":
                        a = c.child_by_field_name("arguments")
                        if a is not None and a.named_children and MODULE_ATTR_ARG.search(text(src, a.named_children[0])):
                            fetched[text(src, d).strip().lstrip("*& ")] = c
        for n in nodes:
            if n.type != "call_expression" or callee_name(src, n) not in TYPE_CHECKS:
                continue
            a = n.child_by_field_name("arguments")
            if a is None or len(a.named_children) < 2:
                continue
            second = text(src, a.named_children[1])
            for var, call in fetched.items():
                if re.search(rf"\b{re.escape(var)}\b", second):
                    out.append(Finding("type-by-name", rel, n.start_point[0] + 1, label,
                                       "type looked up in the module at call time"))
    return out


# #558: engine state checked, then user code, then the state used. The user code (an __index__, a
# __bool__, a warning hook, a finalizer) can re-initialise the object: convert first, THEN check.
CONVERTER_CALL = re.compile(
    r"^(PyPosition_\w+|PyPositionHelper::\w+|mcrf::to_(float|cell|cell_pos|vector2f|int)|PyColor::to_color|"
    r"ParseColorArg|ParseOptionalColorArg|ParseRange|parseValueRange|parseIntValue|parseOptionalPos|"
    r"parseOptionalSize|parse_subscript_key|PyObject_IsTrue|WarnTileIndexAbove|PyFOV::from_arg|"
    r"PyHeuristic::from_arg)$")
RELATIONAL = re.compile(r"(<=|>=|<|>|!=|==)")
SELF_STATE = re.compile(r"self->\w+")


def check_then_convert(src: bytes, tree, rel: str) -> list:
    out = []
    for fn in walk(tree.root_node):
        if fn.type != "function_definition":
            continue
        body = fn.child_by_field_name("body")
        if body is None:
            continue
        nodes = list(walk(body))
        conv = [(c.start_byte, c.end_byte, callee_name(src, c)) for c in nodes
                if c.type == "call_expression" and CONVERTER_CALL.match(callee_name(src, c))]
        if not conv:
            continue
        checks = []
        for n in nodes:
            if n.type != "if_statement":
                continue
            cond = n.child_by_field_name("condition")
            if cond is None:
                continue
            ct = text(src, cond)
            # a relational check on self-> state; not a null check, not a call-result check
            if (SELF_STATE.search(ct) and RELATIONAL.search(ct.replace("->", "."))
                    and not re.search(r"\b(nullptr|NULL)\b", ct)
                    and not any(c.type == "call_expression" for c in walk(cond))):
                checks.append((cond.end_byte, set(SELF_STATE.findall(ct)), n))
        if not checks:
            continue
        label = scope_label(src, fn)
        reported = set()
        for cond_end, roots, ifn in checks:
            later = [c for c in conv if c[0] > cond_end]
            if not later:
                continue
            last_end = max(c[1] for c in later)
            after = src[last_end:fn.end_byte].decode("utf8", "replace")
            used = [r for r in roots if re.search(re.escape(r) + r"\b", after)]
            rechecked = any(e2 > last_end and (r2 & roots) for e2, r2, _ in checks)
            if used and not rechecked:
                state = sorted(used)[0]
                key = (state, later[0][2])
                if key in reported:
                    continue
                reported.add(key)
                out.append(Finding("check-then-convert", rel, ifn.start_point[0] + 1, label,
                                   f"{state} checked before {later[0][2]}() and used after it"))
    return out


# #477: the text-taking argument of each backend text API, by method name.
TEXT_SINKS = {"setString": 0, "setTitle": 0, "create": 1}
TEXT_LITERALS = ("string_literal", "raw_string_literal", "concatenated_string")


def check_text_encoding(src: bytes, tree, rel: str) -> list:
    """#477: text crosses into and out of the backend only as UTF-8. Since #755 S7 the only
    backend text APIs are the backend's own (src/backend/): engine code's text API is UTF-8 by
    type (TextLayout::setString(const std::string&)), and any backend string type in engine
    code is already a backend-leak finding."""
    if not rel.startswith("src/backend/") or rel == "src/backend/sfml/SfmlUtf8.h":
        return []
    out = []
    for n in walk(tree.root_node):
        if n.type != "call_expression":
            continue
        f = n.child_by_field_name("function")
        if f is None or f.type != "field_expression":
            continue
        field = f.child_by_field_name("field")
        method = text(src, field) if field is not None else ""
        args = n.child_by_field_name("arguments")
        argv = args.named_children if args is not None else []
        if method == "getString" and not argv:
            # Only legal as the direct argument of mcrf::to_utf8(...).
            p = n.parent
            call = p.parent if p is not None and p.type == "argument_list" else None
            if call is None or callee_name(src, call) != "mcrf::to_utf8":
                out.append(Finding("text-unencoded", rel, n.start_point[0] + 1,
                                   scope_label(src, n), f"{text(src, n)} without mcrf::to_utf8"))
            continue
        if method not in TEXT_SINKS:
            continue
        if method == "create":
            # Only a window's create(VideoMode(...), title, ...) carries text.
            if len(argv) < 2 or "VideoMode" not in text(src, argv[0]):
                continue
        i = TEXT_SINKS[method]
        if i >= len(argv):
            continue
        a = argv[i]
        if a.type in TEXT_LITERALS:
            continue
        if a.type == "call_expression" and callee_name(src, a) == "mcrf::from_utf8":
            continue
        out.append(Finding("text-unencoded", rel, n.start_point[0] + 1, scope_label(src, n),
                           f"{method}({text(src, a)}) without mcrf::from_utf8"))
    return out


# #754: backend types that engine code names by their engine spelling (src/EngineTypes.h).
# THE list: backend name (after "sf::") -> what to write instead. Keyboard / Mouse members
# that start with a capital are enumerators (mcrf::Key::A, mcrf::MouseButton::Left); the ones
# that start lower-case are input queries (backend-leak's: platform/Platform.h has them).
BACKEND_TYPES = {
    "Vector2f": "mcrf::Vector2f", "Vector2i": "mcrf::Vector2i", "Vector2u": "mcrf::Vector2u",
    "Vector2": "mcrf::Vector2f / mcrf::Vector2i / mcrf::Vector2u",
    "FloatRect": "mcrf::FloatRect", "IntRect": "mcrf::IntRect",
    "Rect": "mcrf::FloatRect / mcrf::IntRect",
    "Color": "mcrf::Color",
    "Uint8": "std::uint8_t", "Uint16": "std::uint16_t", "Uint32": "std::uint32_t",
    "Uint64": "std::uint64_t", "Int8": "std::int8_t", "Int16": "std::int16_t",
    "Int32": "std::int32_t", "Int64": "std::int64_t",
    "Keyboard": "mcrf::Key", "Keyboard::Key": "mcrf::Key",
    "Mouse": "mcrf::MouseButton / mcrf::MouseWheel",
    "Mouse::Button": "mcrf::MouseButton", "Mouse::Wheel": "mcrf::MouseWheel",
    "Mouse::VerticalWheel": "mcrf::MouseWheel::VerticalWheel",
    "Mouse::HorizontalWheel": "mcrf::MouseWheel::HorizontalWheel",
    "Keyboard::Scan": "an engine name added to src/EngineTypes.h",
    "Keyboard::Scancode": "an engine name added to src/EngineTypes.h",
}
BACKEND_TYPE_DIRS = ("src/platform/", "src/backend/")


def backend_type_replacement(name: str):
    """What to write instead of sf::<name> (name is "X" or "X::Y"), or None if it is allowed."""
    if name in BACKEND_TYPES:
        return BACKEND_TYPES[name]
    head, _, member = name.partition("::")
    if head == "Keyboard":
        return f"mcrf::Key::{member}" if member[:1].isupper() else None
    if head == "Mouse":
        return f"mcrf::MouseButton::{member}" if member[:1].isupper() else None
    return BACKEND_TYPES.get(head)   # sf::Color::White -> mcrf::Color


def check_backend_types(src: bytes, tree, rel: str) -> list:
    """#754: value, math and input-enum types are spelled mcrf:: / std:: outside the backends."""
    if rel.startswith(BACKEND_TYPE_DIRS):
        return []
    out = []
    for n in walk(tree.root_node):
        if n.type != "qualified_identifier":
            continue
        m = re.match(r"sf::(\w+(?:::\w+)?)", "".join(text(src, n).split()))
        if m is None:
            continue
        rep = backend_type_replacement(m.group(1))
        if rep is not None:
            out.append(Finding("backend-type", rel, n.start_point[0] + 1, scope_label(src, n),
                               f"sf::{m.group(1)}: use {rep} (src/EngineTypes.h, #754)"))
    return out


# #755: where SFML may appear at all. Engine code includes no backend/ header (S11: the backend
# defines render::createDevice and the platform functions), and none of the platform headers
# that define the web shim's sf:: stand-ins. A backend (src/backend/<name>/) includes its own
# headers only; the null backend (S12) is not in BACKEND_LEAK_DIRS: it has no SFML at all.
BACKEND_LEAK_DIRS = ("src/backend/sfml/", "src/platform/")
SF_STANDIN_HEADERS = ("SDL2Types.h", "SDL2Renderer.h")
# #755 S11: every engine file includes these; their findings are never baselined.
HARD_FILES = ("src/Common.h", "src/EngineTypes.h")
HARD_RULES = ("backend-leak", "backend-type")


def check_backend_leak(src: bytes, tree, rel: str) -> list:
    """#755: the backend (SFML) stays in src/backend/sfml/ and src/platform/."""
    if rel.startswith(BACKEND_LEAK_DIRS):
        return []
    value_types_ok = rel.startswith(BACKEND_TYPE_DIRS)
    out = []

    def add(n, detail):
        out.append(Finding("backend-leak", rel, n.start_point[0] + 1, scope_label(src, n), detail))

    for n in walk(tree.root_node):
        if n.type == "qualified_identifier":
            m = re.match(r"sf::(\w+)(?:::(\w+))?", "".join(text(src, n).split()))
            if m is None:
                continue
            name = m.group(1) + (f"::{m.group(2)}" if m.group(2) else "")
            if not value_types_ok and backend_type_replacement(name) is not None:
                continue   # a value type: reported (with its engine name) by backend-type
            add(n, f"sf::{m.group(1)}")
        elif n.type == "namespace_definition":
            name = n.child_by_field_name("name")
            if name is not None and text(src, name) == "sf":
                add(n, "namespace sf")
        elif n.type == "using_declaration":
            if re.fullmatch(r"using\s+namespace\s+sf\s*;", text(src, n).strip()):
                add(n, "using namespace sf")
        elif n.type == "preproc_include":
            path = n.child_by_field_name("path")
            if path is None:
                continue
            inc = text(src, path).strip()
            if re.match(r"<SFML/", inc):
                add(n, f"#include {inc}")
            elif re.match(r'"backend/', inc) and not rel.startswith("src/backend/"):
                add(n, f"#include {inc}: engine code includes no backend header")
            elif re.match(r'"backend/', inc) and \
                    inc.strip('"').split("/")[1] != rel.split("/")[2]:
                add(n, f"#include {inc}: a backend includes only its own headers")
            elif inc.strip('"<>').rsplit("/", 1)[-1] in SF_STANDIN_HEADERS:
                add(n, f"#include {inc}: the backend's sf:: stand-ins, for src/backend/ and src/platform/ only")
    return out


# An entity list: a grid's / viewport's `entities`, or an Entity3D's `children_` (#653).
ENTITY_LIST_INSERT = re.compile(r"\b(entities|children_)\s*(->|\.)\s*(push_back|emplace_back|insert|emplace)$")
SELF_DATA_INSERT = re.compile(r"\bself->data\s*->\s*(push_back|emplace_back|insert|emplace)$")


def check_entity_link(src: bytes, tree, rel: str) -> list:
    """#447: an entity joins a grid's list only after leaving the one it was in."""
    out = []
    collection = Path(rel).name in ("UIEntityCollection.cpp", "EntityCollection3D.cpp")
    for n in walk(tree.root_node):
        if n.type != "call_expression":
            continue
        name = callee_name(src, n)
        if not (ENTITY_LIST_INSERT.search(name) or (collection and SELF_DATA_INSERT.search(name))):
            continue
        fn = outer_function(n)
        if fn is None:
            continue
        before = src[fn.start_byte:n.start_byte].decode("utf8", "replace")
        if "removeFromGrid(" not in before and "removeFromViewport(" not in before:
            out.append(Finding("entity-unlinked", rel, n.start_point[0] + 1,
                               scope_label(src, n), f"{name}() without removeFromGrid/removeFromViewport"))
    return out


ADOPT_CHECK = re.compile(r"\b(canAdopt|can_link)\s*\(")
# link_child() is the helper the checked mutators call; it does not re-check.
ADOPT_HELPERS = {"link_child"}


def check_adopt(src: bytes, tree, rel: str) -> list:
    """#442: every link of a drawable to a parent is preceded, in the same function,
    by the cycle check -- so a new mutator can't forget it."""
    out = []
    for n in walk(tree.root_node):
        if n.type != "call_expression":
            continue
        name = callee_name(src, n)
        args = n.child_by_field_name("arguments")
        argv = [text(src, a).strip() for a in args.named_children] if args is not None else []
        if name == "link_child":
            pass
        elif name.endswith("setParent") and ("->" in name or "." in name or name == "setParent"):
            # Qualified (child->setParent(p)), or a member function linking its own object
            # (Entity3D::moveToParent calls setParent(parent), #653).
            if not argv or argv[0] in ("nullptr", "NULL"):
                continue
        else:
            continue
        fn = outer_function(n)
        if fn is None or function_name(src, fn).split("::")[-1] in ADOPT_HELPERS | {"setParent"}:
            continue
        before = src[fn.start_byte:n.start_byte].decode("utf8", "replace")
        if not ADOPT_CHECK.search(before):
            out.append(Finding("adopt-unchecked", rel, n.start_point[0] + 1,
                               scope_label(src, n), f"{name}() without canAdopt"))
    return out


# A body that reaches THROUGH a wrapper member into the C++ object it points at.
REACHES_IN = re.compile(r"->\s*\w+\s*(->|\.\s*(get|borrow)\b)")
GC_GUARD = re.compile(r"\b(owns_exclusively|traverseWrapper|clearWrapper)\b")


def function_bodies() -> dict:
    """Qualified function name -> body text, across src/ (for tp_traverse = Foo::bar)."""
    global _BODIES
    if _BODIES is not None:
        return _BODIES
    _BODIES = {}
    for p in list((ROOT / "src").rglob("*.cpp")) + list((ROOT / "src").rglob("*.h")):
        src = p.read_bytes()
        for n in walk(_PARSER.parse(src).root_node):
            if n.type == "function_definition":
                _BODIES[function_name(src, n)] = text(src, n)
    return _BODIES


_BODIES = None


def check_traverse(src: bytes, tree, rel: str) -> list:
    """#441: tp_traverse / tp_clear may only touch the wrapped C++ object behind the
    exclusive-ownership guard."""
    out = []
    for n in walk(tree.root_node):
        if n.type != "initializer_pair":
            continue
        slot = text(src, n.children[0]).strip()
        if slot not in (".tp_traverse", ".tp_clear"):
            continue
        value = n.child_by_field_name("value") or n.children[-1]
        if value.type == "lambda_expression":
            body = text(src, value)
        else:
            name = re.sub(r"^\(\s*\w+\s*\)\s*", "", text(src, value).strip())
            body = function_bodies().get(name, "")
        if REACHES_IN.search(body) and not GC_GUARD.search(body):
            decl = n.parent
            while decl is not None and decl.type != "init_declarator":
                decl = decl.parent
            owner = text(src, decl.child_by_field_name("declarator")).strip() if decl else "<type>"
            out.append(Finding("traverse-unguarded", rel, n.start_point[0] + 1, owner,
                               f"{slot} reaches into the C++ object without owns_exclusively"))
    return out


NONTRIVIAL = re.compile(r"\bstd::(shared_ptr|weak_ptr|unique_ptr|string|vector|map|"
                        r"unordered_map|set|unordered_set|list|deque|function|optional)\b")


def struct_fields_by_name() -> dict:
    """typedef struct {...} Name; across src/, mapped to whether it holds C++ members."""
    global _STRUCTS
    if _STRUCTS is not None:
        return _STRUCTS
    _STRUCTS = {}
    for p in (ROOT / "src").rglob("*.h"):
        src = p.read_bytes()
        for n in walk(_PARSER.parse(src).root_node):
            if n.type == "type_definition":
                body = n.child_by_field_name("type")
                if body is None or body.type != "struct_specifier":
                    continue
                for d in n.children_by_field_name("declarator"):
                    _STRUCTS[text(src, d).strip()] = bool(NONTRIVIAL.search(text(src, body)))
    return _STRUCTS


_STRUCTS = None
_TYPE_INITS = None
BASICSIZE = re.compile(r"\.tp_basicsize\s*=\s*sizeof\s*\(\s*(?:\w+::)*(\w+)\s*\)")
TP_BASE = re.compile(r"\.tp_base\s*=\s*&\s*(?:\w+::)*(\w+)")


def type_inits_by_name() -> dict:
    """PyTypeObject initializers across src/ headers: type name -> (struct, sets tp_dealloc)."""
    global _TYPE_INITS
    if _TYPE_INITS is not None:
        return _TYPE_INITS
    _TYPE_INITS = {}
    for p in (ROOT / "src").rglob("*.h"):
        src = p.read_bytes()
        for n in walk(_PARSER.parse(src).root_node):
            if n.type != "init_declarator" or "PyTypeObject" not in text(src, n.parent):
                continue
            decl = text(src, n)
            m = BASICSIZE.search(decl)
            if m:
                name = text(src, n.child_by_field_name("declarator")).strip()
                _TYPE_INITS[name] = (m.group(1), ".tp_dealloc" in decl)
    return _TYPE_INITS


def inherits_dealloc(decl: str, struct: str) -> bool:
    """A subtype with its base's object struct inherits the base's tp_dealloc (CPython copies
    an unset slot from tp_base), provided the base sets one."""
    b = TP_BASE.search(decl)
    base = type_inits_by_name().get(b.group(1)) if b else None
    return bool(base) and base[0] == struct and base[1]


def check_dealloc(src: bytes, tree, rel: str) -> list:
    """Every PyTypeObject initializer whose tp_basicsize struct has C++ members must set
    tp_dealloc, or inherit it from a tp_base with the same struct that sets it."""
    out = []
    structs = None
    for n in walk(tree.root_node):
        if n.type != "init_declarator":
            continue
        decl = text(src, n)
        if ".tp_basicsize" not in decl or "PyTypeObject" not in text(src, n.parent):
            continue
        m = BASICSIZE.search(decl)
        if not m or ".tp_dealloc" in decl or inherits_dealloc(decl, m.group(1)):
            continue
        structs = structs if structs is not None else struct_fields_by_name()
        if structs.get(m.group(1)):
            name = text(src, n.child_by_field_name("declarator")).strip()
            out.append(Finding("missing-dealloc", rel, n.start_point[0] + 1, name,
                               f"{m.group(1)} has C++ members but no tp_dealloc"))
    return out


def check_inline_new_refs(src: bytes, call, name: str, argv, add) -> None:
    steals = STEALING_SINKS.get(name)
    if steals == "*":
        return
    if name in FORMAT_APIS and any(
            a.type == "string_literal" and "N" in text(src, a) for a in argv):
        return
    for i, a in enumerate(argv):
        if a.type != "call_expression" or i == steals:
            continue
        inner = callee_name(src, a)
        if NEW_REF_CALL.match(inner):
            add("borrowed-leak", call, f"{name}(..., {inner}(...))")


def check_from_arg(src: bytes, call, add) -> None:
    """The result must be bound to a name that is DECREF'd, returned, or handed to
    an owning holder in the same scope."""
    parent = call.parent
    var = None
    if parent.type == "init_declarator":
        var = text(src, parent.child_by_field_name("declarator")).lstrip("*& ")
    elif parent.type == "assignment_expression":
        var = text(src, parent.child_by_field_name("left")).strip()
    elif parent.type == "return_statement":
        return
    if var is None:
        add("from-arg-owner", call, "PyVector::from_arg(...) result not bound")
        return
    scope = enclosing_scope(call)
    body = text(src, scope) if scope is not None else ""
    owned = re.search(
        r"(Py_X?DECREF|Py_CLEAR)\s*\(\s*(\([^)]*\)\s*)?" + re.escape(var) + r"\s*\)"
        r"|return\s+(\(\s*\w+\s*\*?\s*\)\s*)?" + re.escape(var) + r"\s*;"
        r"|PyRef\w*\s*[({]?\s*\w*\s*[({]\s*" + re.escape(var) + r"\b", body)
    if not owned:
        add("from-arg-owner", call, f"{var} = PyVector::from_arg(...) never released")


PIN_FIELD = re.compile(r"(->|\.)(pyobject|identity_pin|py_identity)$")


def check_pin(src: bytes, tree, rel: str) -> list[Finding]:
    """UIEntity::pyobject (and Entity3D's twin) may only be touched by its owner.
    Everyone else must go through the converter or a collection-membership hook."""
    out = []
    for n in walk(tree.root_node):
        if n.type == "call_expression":
            name = callee_name(src, n)
            if name.endswith("releasePyIdentity") and ("->" in name or "." in name):
                fn = scope_label(src, n)
                # Drawables release through updatePyIdentityPin/releaseChildPins.
                if fn.startswith("UIDrawable::"):
                    continue
                out.append(Finding("pin-direct", rel, n.start_point[0] + 1, fn,
                                   "releasePyIdentity() call"))
        elif n.type == "field_expression" and n.parent.type != "field_expression":
            if not PIN_FIELD.search(text(src, n)):
                continue
            fn = scope_label(src, n)
            if fn in PIN_OWNERS or "dealloc" in fn:
                continue
            # `x->pyobject = <ptr>` is a take, `= nullptr` a release; anything else
            # reads the pin as if it were "the wrapper" (it is null once released).
            p = n.parent
            role = "read"
            if p.type == "assignment_expression" and p.child_by_field_name("left") == n:
                rhs = text(src, p.child_by_field_name("right")).strip()
                role = "release" if rhs in ("nullptr", "NULL") else "take"
            out.append(Finding("pin-direct", rel, n.start_point[0] + 1, fn,
                               f"{role} {text(src, n.child_by_field_name('field'))}"))
    return out


# ---------------------------------------------------------------------------
# Baseline
# ---------------------------------------------------------------------------


def baseline_file(rule: str) -> Path:
    return BACKEND_BASELINE if rule == "backend-leak" else BASELINE


def is_hard(key: str) -> bool:
    """A finding no baseline may cover (#755 S11): backend findings in HARD_FILES."""
    rule, file = key.split("|", 2)[:2]
    return rule in HARD_RULES and file in HARD_FILES


def load_baseline() -> Counter:
    """Both baseline files, as one counter (keys carry their rule)."""
    c = Counter()
    for path in (BASELINE, BACKEND_BASELINE):
        if not path.exists():
            continue
        for line in path.read_text().splitlines():
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            count, _, key = line.partition(" ")
            c[key] += int(count)
    return c


BASELINE_HEADERS = {
    BASELINE: ("# lint_bindings.py allowlist (#430). Each line: <count> rule|file|function|detail.\n"
               "# This list only shrinks: fix a site, then run --update-baseline to drop it.\n"
               "# New code must not add entries (CI fails on any finding not covered here).\n"),
    BACKEND_BASELINE: (
        "# lint_bindings.py backend-leak allowlist (#755). Each line: <count> rule|file|function|detail.\n"
        "# Engine code that uses SFML outside src/backend/sfml/ and src/platform/. Empty since #755 S11,\n"
        "# and it only shrinks: new code must not add entries. Common.h and EngineTypes.h can never be\n"
        "# listed (HARD_FILES).\n"),
}


def write_baseline(c: Counter) -> None:
    """Each key to its rule's file. Both files are rewritten (an empty one keeps its header)."""
    for path, header in BASELINE_HEADERS.items():
        part = {k: n for k, n in c.items() if baseline_file(k.split("|", 1)[0]) == path}
        body = "".join(f"{n} {k}\n" for k, n in sorted(part.items()))
        path.write_text(header + body)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--all", action="store_true", help="list every finding, baselined or not")
    ap.add_argument("--summary", action="store_true", help="counts per rule and per file")
    ap.add_argument("--rule", help="restrict output to one rule")
    ap.add_argument("--json", action="store_true", help="every finding as JSON (with its baseline key)")
    ap.add_argument("--update-baseline", action="store_true")
    ap.add_argument("--allow-growth", action="store_true",
                    help="with --update-baseline: permit new entries (needs a reason)")
    ap.add_argument("paths", nargs="*", help="files/dirs (default: src/)")
    a = ap.parse_args()

    targets = [Path(p).resolve() for p in a.paths] or [ROOT / "src"]
    files = []
    for t in targets:
        files += [t] if t.is_file() else sorted(
            p for p in t.rglob("*") if p.suffix in (".cpp", ".h", ".hpp"))
    findings = [f for p in files for f in lint_file(p)]
    if a.rule:
        findings = [f for f in findings if f.rule == a.rule]

    current = Counter(f.key for f in findings)
    baseline = load_baseline()

    if a.summary:
        by_rule = Counter(f.rule for f in findings)
        for r, n in by_rule.most_common():
            files_n = len({f.file for f in findings if f.rule == r})
            print(f"{n:5d}  {r}  ({files_n} files)")
        print()
        for fl, n in Counter(f.file for f in findings).most_common(15):
            print(f"{n:5d}  {fl}")
        return 0
    if a.json:
        import json
        print(json.dumps([dict(rule=f.rule, file=f.file, line=f.line, function=f.function,
                               detail=f.detail, key=f.key) for f in findings], indent=1))
        return 0
    if a.all:
        for f in sorted(findings, key=lambda f: (f.rule, f.file, f.line)):
            print(f"{f.file}:{f.line}: [{f.rule}] {f.function}: {f.detail}")
        return 0
    hard = Counter({k: n for k, n in current.items() if is_hard(k)})
    if a.update_baseline:
        if hard:
            for k, n in hard.items():
                print(f"cannot baseline {n} {k}: {k.split('|')[1]} is in HARD_FILES", file=sys.stderr)
            print("refusing to baseline a backend finding in Common.h / EngineTypes.h (#755 S11)",
                  file=sys.stderr)
            return 1
        grown = current - baseline
        if grown and not a.allow_growth:
            for k, n in grown.items():
                print(f"would ADD {n} {k}", file=sys.stderr)
            print("refusing to grow the baseline (pass --allow-growth if this is deliberate)",
                  file=sys.stderr)
            return 1
        write_baseline(current)
        print(f"baseline: {sum(baseline.values())} -> {sum(current.values())} entries")
        return 0

    new = (current - baseline) + hard   # a hard finding fails even if a baseline lists it
    stale = baseline - current
    rc = 0
    if new:
        rc = 1
        print("BINDING LINT: new findings (each rule and its fix: tools/lint_bindings.py):")
        for f in findings:
            if new[f.key] > 0:
                new[f.key] -= 1
                print(f"  {f.file}:{f.line}: [{f.rule}] {f.function}: {f.detail}")
    if stale:
        rc = 1
        print("BINDING LINT: fixed sites still in the baseline -- run "
              "`tools/lint_bindings.py --update-baseline` to drop them:")
        for k, n in sorted(stale.items()):
            print(f"  {n} {k}")
    if rc == 0:
        print(f"BINDING LINT: PASS ({sum(current.values())} baselined sites remain)")
    return rc


if __name__ == "__main__":
    sys.exit(main())
