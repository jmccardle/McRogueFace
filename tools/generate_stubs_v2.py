#!/usr/bin/env python3
"""Generate .pyi type stub files for McRogueFace Python API.

Uses runtime introspection of the compiled mcrfpy module. Signatures are
extracted from the first line of each docstring when present, with a
fallback to (*args, **kwargs) when a class or callable has no signature
declared.

Run via McRogueFace itself so the mcrfpy module is importable:

    ./build/mcrogueface --headless --exec tools/generate_stubs_v2.py
"""

import os
import re
import sys
import ast
import types
import inspect
from pathlib import Path

try:
    import mcrfpy
except ImportError:
    print("Error: this script must be run under McRogueFace (needs mcrfpy)")
    sys.exit(1)


# ---------- signature extraction ----------

_SIG_NAME_RE = re.compile(r"^\s*(\w+)\s*\(")
_RET_RE = re.compile(r"^\s*->\s*(.+?)\s*$")


def _parse_balanced_signature_head(line):
    """Parse 'name(...)' with paren/bracket depth tracking.

    Returns (name, params_text, text_after_closing_paren) or None.
    """
    m = _SIG_NAME_RE.match(line)
    if not m:
        return None
    name = m.group(1)
    i = m.end()  # position right after the opening '('
    depth = 1
    params_start = i
    while i < len(line) and depth:
        c = line[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth == 0:
                break
        i += 1
    if depth != 0:
        return None
    return name, line[params_start:i], line[i + 1:]


def _parse_balanced_signature(line):
    """Parse 'name(...) -> ret'. Returns (name, params_text, return_text) or None.
    Rejects multi-form signatures like 'foo(x) or foo(y)' by requiring the
    content after the matched closing paren to be empty or '-> X'.
    """
    head = _parse_balanced_signature_head(line)
    if head is None:
        return None
    name, params, tail = head
    tail = tail.strip()
    if not tail:
        return name, params, None
    rm = _RET_RE.match(tail)
    if not rm:
        return None
    return name, params, rm.group(1).strip()


def first_line(doc):
    if not doc:
        return ""
    return doc.strip().split("\n", 1)[0].strip()


def extract_signature(name, doc):
    """Parse 'name(args) -> ret' from the first docstring line.

    Returns (params_str, return_str) or (None, None) if no signature present
    or if the signature is multi-form (e.g. 'foo(x) or foo(y)'; see
    extract_signature_forms for those).
    """
    forms = extract_signature_forms(name, doc)
    if forms is None or len(forms) != 1:
        return None, None
    return forms[0]


def extract_signature_forms(name, doc):
    """Parse every form of 'name(a) -> r or name(b) -> r' from the first docstring line.

    A form may also be written without the name ('move(dx, dy) or (delta) -> None').
    A form with no '-> ret' takes the return type of the last form that has one.
    Returns a list of (params_str, return_str), or None when the line is not a
    signature of `name`.
    """
    line = first_line(doc)
    if not line:
        return None
    forms = []
    rest = line
    while True:
        if rest.startswith("("):
            rest = name + rest
        parsed = _parse_balanced_signature_head(rest)
        if parsed is None or parsed[0] != name:
            return None
        _, params, tail = parsed
        nxt = re.search(r"\s+or\s+(?=(" + re.escape(name) + r")?\s*\()", tail)
        seg = (tail[:nxt.start()] if nxt else tail).strip()
        ret = None
        if seg:
            rm = _RET_RE.match(seg)
            if not rm:
                return None
            ret = rm.group(1).strip()
        forms.append([params.strip(), ret])
        if not nxt:
            break
        rest = tail[nxt.end():].strip()
    last = None
    for f in reversed(forms):
        if f[1] is None:
            f[1] = last
        else:
            last = f[1]
    return [tuple(f) for f in forms]


def first_description_paragraph(doc):
    """Return the first non-empty line after a signature line, if any."""
    if not doc:
        return ""
    lines = doc.strip().split("\n")
    start = 1 if lines and _parse_balanced_signature_head(lines[0].strip()) else 0
    for line in lines[start:]:
        s = line.strip()
        if s:
            return s
    return ""


# ---------- classification ----------

def is_enum_like(cls):
    """True if this class looks like an IntEnum: int subclass with uppercase members."""
    if not issubclass(cls, int):
        return False
    for name, value in cls.__dict__.items():
        if name.isupper() and isinstance(value, cls):
            return True
    return False


def enum_members(cls):
    """Yield (name, int_value) pairs for enum-like classes."""
    for name, value in sorted(cls.__dict__.items()):
        if name.isupper() and isinstance(value, cls):
            yield name, int(value)


def is_method_like(attr):
    return isinstance(attr, (types.BuiltinFunctionType,
                             types.BuiltinMethodType,
                             types.MethodType,
                             types.FunctionType,
                             types.MethodDescriptorType,
                             types.WrapperDescriptorType,
                             types.ClassMethodDescriptorType)) or callable(attr) and not inspect.isclass(attr)


def is_property_descriptor(attr):
    return isinstance(attr, (types.GetSetDescriptorType, types.MemberDescriptorType, property))


# ---------- emitters ----------

def indent(text, n=4):
    pad = " " * n
    return "\n".join(pad + ln if ln else ln for ln in text.split("\n"))


def _sanitize_params(params):
    """Rewrite param forms that are not valid Python syntax.

    - Bare `...` (used in docs to mean "and more kwargs") becomes `**kwargs`.
    - `**kwargs` already present is kept.
    """
    if not params:
        return params
    # Replace a trailing ", ..." or lone "..." with **kwargs
    if params.strip() == "...":
        return "**kwargs"
    # If "..." appears as a token, replace with **kwargs
    tokens = [t.strip() for t in params.split(",")]
    fixed = []
    saw_kwargs = False
    for tok in tokens:
        if tok == "...":
            if not saw_kwargs:
                fixed.append("**kwargs")
                saw_kwargs = True
        else:
            if tok.startswith("**"):
                saw_kwargs = True
            fixed.append(tok)
    return ", ".join(fixed)


def _sanitize_return(ret):
    """The declared return type, or Any when the docstring declares none or declares
    prose ('context manager', 'Entity3D or None'), which is no annotation."""
    if not ret:
        return "Any"
    return _as_annotation(ret) or "Any"


# Members whose signature could not be read from the docstring (emitted as
# (*args, **kwargs) -> Any). Collected so the run can report them and the
# stub test can hold chosen classes to zero.
FALLBACKS = []
# Members whose stub has an unannotated parameter or no readable return type: the
# signature is right but some type is Any. Reported as a count; the stub test holds
# chosen classes to zero.
UNTYPED = []


def _fully_typed(def_text, ret):
    if not ret or _as_annotation(ret) is None:
        return False
    a = ast.parse(def_text).body[0].args
    args = [x for x in a.posonlyargs + a.args + a.kwonlyargs if x.arg not in ("self", "cls")]
    return all(x.annotation is not None for x in args)


def _valid_default(node):
    """A default a stub can show: a literal, a tuple of them, True/False/None, a negative
    number, Class(literals) or Class.MEMBER. Not a prose placeholder like (x, z)."""
    if isinstance(node, ast.Constant):
        return True
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
        return _valid_default(node.operand)
    if isinstance(node, (ast.Tuple, ast.List)):
        return all(_valid_default(e) for e in node.elts)
    if isinstance(node, ast.Attribute):
        return isinstance(node.value, ast.Name) and node.value.id[:1].isupper()
    if isinstance(node, ast.Call):
        return (isinstance(node.func, ast.Name) and node.func.id[:1].isupper()
                and all(_valid_default(a) for a in node.args) and not node.keywords)
    return False


def _valid_def(text):
    """True when `text` is a def whose annotations are types and whose defaults are values."""
    try:
        fn = ast.parse(text).body[0]
    except SyntaxError:
        return False
    a = fn.args
    for arg in a.posonlyargs + a.args + a.kwonlyargs + [x for x in (a.vararg, a.kwarg) if x]:
        if arg.annotation is not None and _as_annotation(ast.unparse(arg.annotation)) is None:
            return False
    for d in a.defaults + [d for d in a.kw_defaults if d is not None]:
        if not _valid_default(d):
            return False
    return True


def emit_function(name, doc, is_method=False, is_static=False, is_class=False, owner=None,
                  is_init=False):
    """Emit a def line for a free function or method. Always returns a str
    ending with `: ...` plus an optional one-line docstring. A docstring that
    declares several forms ('f(a) or f(b)') becomes one @overload per form."""
    forms = extract_signature_forms(name, doc) or []
    first = "cls" if is_class else ("self" if is_method and not is_static else "")
    defs = []
    for params, ret in forms:
        params = _sanitize_params(params)
        if first:
            params = first + (", " + params if params else "")
        candidate = f"def {name}({params}) -> {_sanitize_return(ret)}: ..."
        if not _valid_def(candidate):
            defs = []
            break
        defs.append((params, _sanitize_return(ret)))
        if not _fully_typed(candidate, "None" if is_init else ret):
            UNTYPED.append(f"{owner}.{name}" if owner else name)
    if not defs:
        FALLBACKS.append(f"{owner}.{name}" if owner else name)
        params = (first + ", " if first else "") + "*args, **kwargs"
        defs = [(params, "Any")]

    decorator = ""
    if is_class:
        decorator = "@classmethod\n"
    elif is_static and is_method:
        decorator = "@staticmethod\n"
    summary = first_description_paragraph(doc) or first_line(doc)
    body = f'"""{escape_docstring(summary)}"""' if summary else "..."
    out = []
    for params, ret in defs:
        over = "@overload\n" if len(defs) > 1 else ""
        if body == "...":
            out.append(f'{over}{decorator}def {name}({params}) -> {ret}: ...')
        else:
            out.append(f'{over}{decorator}def {name}({params}) -> {ret}:\n    {body}\n    ...')
    return "\n".join(out)


def escape_docstring(text):
    # Collapse whitespace and escape triple quotes
    t = " ".join(text.split())
    t = t.replace('"""', "'''")
    if len(t) > 160:
        t = t[:157] + "..."
    return t


# Recognized type words the property parser will accept.
# Lowercase maps directly to a Python typing name. Anything else must
# look like a class name (CapitalCase).
_TYPE_MAPPING = {
    "int": "int",
    "uint": "int",
    "float": "float",
    "bool": "bool",
    "str": "str",
    "string": "str",
    "tuple": "tuple",
    "list": "list",
    "dict": "dict",
    "set": "set",
    "frozenset": "frozenset",
    "bytes": "bytes",
    "any": "Any",
    "callable": "Callable",
    "none": "None",
    "object": "Any",
}


_KNOWN_LOWER = {"int", "float", "bool", "str", "tuple", "list", "dict", "set", "frozenset",
                "bytes", "bytearray", "memoryview", "None", "type"}


def _split_top(text, sep=","):
    """Split at `sep` outside brackets."""
    out, depth, cur = [], 0, ""
    for c in text:
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        if c == sep and depth == 0:
            out.append(cur)
            cur = ""
        else:
            cur += c
    out.append(cur)
    return out


def _as_annotation(text):
    """`text` as a type annotation, or None when it is not one.

    Accepts Python annotation syntax over known type names and CapitalCase class
    names ('tuple[float, float, float]', 'Color | None', 'Model3D'), the prose
    form 'frozenset of Key' (-> frozenset[Key]), and the lowercase aliases of
    _TYPE_MAPPING ('string', 'callable', ...).
    """
    text = text.strip()
    m = re.match(r"^(\w+) of ([A-Za-z_][\w.]*)$", text)
    if m:
        text = f"{m.group(1)}[{m.group(2)}]"
    if text.lower() in _TYPE_MAPPING:
        return _TYPE_MAPPING[text.lower()]
    try:
        tree = ast.parse(text, mode="eval")
    except SyntaxError:
        return None
    for node in ast.walk(tree.body):
        if isinstance(node, ast.Name):
            if node.id not in _KNOWN_LOWER and not re.match(r"^[A-Z]", node.id):
                return None
        elif isinstance(node, ast.Constant):
            if node.value is not None and node.value is not Ellipsis:
                return None
        elif not isinstance(node, (ast.Subscript, ast.Tuple, ast.List, ast.BinOp, ast.BitOr,
                                   ast.Load, ast.Attribute)):
            return None
    return text


def property_type_hint(doc):
    """Best-effort type inference from a property docstring.

    Accepts the FIRST parenthesized group whose first comma-separated part is a
    type annotation (see _as_annotation): '(int, read-only)', '(Color)',
    '(tuple[float, float, float])', '(frozenset of Key, read-only)'. Skips groups
    like '(width, height)' or '(trigger, data)' that are argument lists.
    """
    if not doc:
        return "Any"
    # Balanced groups, so '(tuple[int, int], read-only)' is one group.
    depth, start = 0, None
    for i, c in enumerate(doc):
        if c == "(":
            if depth == 0:
                start = i + 1
            depth += 1
        elif c == ")" and depth:
            depth -= 1
            if depth == 0 and start is not None:
                first = _split_top(doc[start:i])[0]
                t = _as_annotation(first)
                if t:
                    return t
    return "Any"


def property_is_readonly(doc):
    if not doc:
        return False
    return "read-only" in doc.lower() or "readonly" in doc.lower()


def emit_property(name, doc):
    t = property_type_hint(doc)
    summary = first_description_paragraph(doc) or first_line(doc)
    if summary:
        return f'{name}: {t}  # {escape_docstring(summary)}'
    return f'{name}: {t}'


# ---------- class emitter ----------

# Methods inherited from object that we should never emit
_OBJECT_ATTRS = set(dir(object))


def iter_class_members(cls, keep=()):
    """Yield (name, attr) from cls __dict__ plus inherited members, skipping dunders
    except __init__ and those in `keep`, and skipping plain object inheritance."""
    seen = set()
    # Walk mro excluding object
    for klass in cls.__mro__:
        if klass is object:
            break
        for name, attr in klass.__dict__.items():
            if name in seen:
                continue
            if name.startswith("__") and name != "__init__" and name not in keep:
                continue
            seen.add(name)
            yield name, attr


def emit_class(name, cls):
    """Emit a `class Name:` block for a regular class or IntEnum."""
    bases = []
    if is_enum_like(cls):
        bases.append("IntEnum")
    else:
        # mcrfpy base classes (Frame -> Drawable), so a Frame is accepted where a
        # Drawable is expected.
        bases += [b.__name__ for b in cls.__bases__
                  if getattr(b, "__module__", "") == "mcrfpy" and b is not type(mcrfpy)]

    header = f'class {name}({", ".join(bases)}):' if bases else f'class {name}:'
    doc = cls.__doc__ or ""
    summary = first_description_paragraph(doc) or first_line(doc) or f"{name} type."
    body_lines = [f'"""{escape_docstring(summary)}"""']

    if is_enum_like(cls):
        # `A = 0`, not `A: int`: an annotated name in an enum body is not a member, so
        # Key.A would type as int and not be accepted where a Key is expected.
        for m_name, m_val in enum_members(cls):
            body_lines.append(f"{m_name} = {m_val}")
        # Enums rarely have other members we need to expose in stubs
        return header + "\n" + indent("\n".join(body_lines))

    # Regular class: emit __init__, methods, properties
    methods = []
    properties = []
    protocol = set()
    seen_names = set()

    def add_from(klass):
        for attr_name, attr in iter_class_members(klass, keep=_PROTOCOL_DUNDERS):
            if attr_name == "__init__" or attr_name in seen_names:
                continue
            if attr_name in _PROTOCOL_DUNDERS:
                protocol.add(attr_name)
                seen_names.add(attr_name)
            elif is_property_descriptor(attr):
                pdoc = attr.__doc__ if not isinstance(attr, property) else (attr.fget.__doc__ if attr.fget else "")
                properties.append((attr_name, pdoc or ""))
                seen_names.add(attr_name)
            elif isinstance(attr, (staticmethod, classmethod)) or callable(attr):
                if attr_name in _OBJECT_ATTRS:
                    continue
                kind = "method"
                if isinstance(attr, (classmethod, types.ClassMethodDescriptorType)):
                    kind = "class"
                elif isinstance(attr, staticmethod) or (
                        isinstance(attr, (types.BuiltinFunctionType, types.BuiltinMethodType))
                        and not hasattr(attr, "__self__")):
                    kind = "static"
                mdoc = (attr.__func__.__doc__ if isinstance(attr, (staticmethod, classmethod))
                        else attr.__doc__) or ""
                methods.append((attr_name, mdoc, kind))
                seen_names.add(attr_name)

    add_from(cls)

    # Merge delegated methods/properties from any inner data class
    delegate = discover_delegate(name, cls)
    if delegate is not None:
        add_from(delegate)

    # __init__: from the class doc's first line (one @overload per form). A type that
    # cannot be instantiated (Py_TPFLAGS_DISALLOW_INSTANTIATION) gets none.
    if not (cls.__flags__ & _DISALLOW_INSTANTIATION):
        init = emit_function(name, doc, is_method=True, owner=name, is_init=True)
        init = re.sub(rf"def {name}\(", "def __init__(", init)
        init = re.sub(r"(def __init__\(.*\)) -> [^:]+:", r"\1 -> None:", init)
        # the class summary is already the class docstring
        init = re.sub(r':\n    """.*"""\n    \.\.\.', ": ...", init)
        if FALLBACKS and FALLBACKS[-1] == f"{name}.{name}":
            FALLBACKS[-1] = f"{name}.__init__"
        body_lines.append(init)

    for pname, pdoc in sorted(properties):
        body_lines.append(emit_property(pname, pdoc))

    body_lines.extend(emit_protocol(name, cls, protocol))

    for mname, mdoc, kind in sorted(methods):
        if mname.startswith("__") and mname != "__init__":
            continue
        body_lines.append(emit_function(mname, mdoc, is_method=True, is_static=kind == "static",
                                        is_class=kind == "class", owner=name))

    if len(body_lines) == 1:
        body_lines.append("...")
    return header + "\n" + indent("\n".join(body_lines))


_DISALLOW_INSTANTIATION = 1 << 7  # Py_TPFLAGS_DISALLOW_INSTANTIATION

# Slot methods emitted from the class docstring's subscript line
# ('name[key: K] -> V: ...'); without one, key and value are Any.
_PROTOCOL_DUNDERS = ("__getitem__", "__setitem__", "__delitem__", "__len__", "__iter__",
                     "__next__", "__contains__", "__enter__", "__exit__")
_SUBSCRIPT_RE = re.compile(r"^\s*\w+\[(?P<key>[^\]]*(?:\[[^\]]*\][^\]]*)*)\]\s*->\s*(?P<ret>.+?)\s*(?::\s|:$|$)")


def emit_protocol(name, cls, protocol):
    """Container / iterator / context-manager slots of `cls`, typed from its docstring."""
    key, value = "key: Any", "Any"
    for line in (cls.__doc__ or "").splitlines():
        m = _SUBSCRIPT_RE.match(line)
        if m:
            k = m.group("key").strip()
            key = k if ":" in k else f"{k or 'key'}: Any"
            value = _sanitize_return(m.group("ret"))
            break
    out = []
    if "__getitem__" in protocol:
        out.append(f"def __getitem__(self, {key}) -> {value}: ...")
    if "__setitem__" in protocol:
        out.append(f"def __setitem__(self, {key}, value: {value}) -> None: ...")
    if "__delitem__" in protocol:
        out.append(f"def __delitem__(self, {key}) -> None: ...")
    if "__len__" in protocol:
        out.append("def __len__(self) -> int: ...")
    if "__contains__" in protocol:
        out.append("def __contains__(self, item: object) -> bool: ...")
    if "__next__" in protocol:
        out.append(f"def __iter__(self) -> {name}: ...")
        out.append("def __next__(self) -> Any: ...")
    elif "__iter__" in protocol:
        out.append(f"def __iter__(self) -> Iterator[{value}]: ...")
    if "__enter__" in protocol:
        out.append(f"def __enter__(self) -> {name}: ...")
    if "__exit__" in protocol:
        out.append("def __exit__(self, *exc: Any) -> bool | None: ...")
    return out


# ---------- delegation discovery ----------

# Some C types expose methods on an inner "_Data" helper that dir(cls) does
# not see because __getattr__ forwards at the instance level. We probe known
# method names on a live instance to discover the delegate type and merge its
# surface into the stub.
_DELEGATION_PROBES = (
    "center_camera",  # Grid/GridView -> _GridData
    "camera_rotation",
    "add_collision_label",
    "entities",
    "compute_fov",
    "add_layer",
    "apply_threshold",
)

_DELEGATE_CLASS_FACTORIES = {
    # class_name: callable returning a live instance, or None to skip
    "Grid": lambda: mcrfpy.Grid(grid_size=(2, 2)),
    "GridView": lambda: mcrfpy.GridView(grid=mcrfpy.Grid(grid_size=(2, 2))),
}


def discover_delegate(cls_name, cls):
    """Return a delegate type if `cls` forwards known method names to it, else None."""
    factory = _DELEGATE_CLASS_FACTORIES.get(cls_name)
    if factory is None:
        return None
    try:
        inst = factory()
    except Exception:
        return None
    for probe in _DELEGATION_PROBES:
        try:
            m = getattr(inst, probe, None)
        except Exception:
            continue
        if callable(m) and hasattr(m, "__self__"):
            s_type = type(m.__self__)
            if s_type is not cls:
                return s_type
    return None


# ---------- submodule (automation) ----------

def emit_submodule(mod_name, mod):
    lines = [f"class _{mod_name}_module:"]
    body = [f'"""Stub for mcrfpy.{mod_name} submodule."""']
    for name in sorted(dir(mod)):
        if name.startswith("_"):
            continue
        attr = getattr(mod, name)
        if callable(attr):
            body.append(emit_function(name, attr.__doc__ or "", is_method=True, is_static=True))
    if len(body) == 1:
        body.append("...")
    lines.append(indent("\n".join(body)))
    lines.append(f"{mod_name}: _{mod_name}_module")
    return "\n".join(lines)


# ---------- main entry ----------

HEADER = '''"""Type stubs for McRogueFace Python API.

Auto-generated by tools/generate_stubs_v2.py via runtime introspection.
Do not edit by hand -- regenerate after API changes:

    make && ./tools/generate_all_docs.sh
"""

from enum import IntEnum
from typing import Any, Callable, Dict, Iterable, Iterator, List, Optional, Tuple, Union, overload
'''


def module_attributes():
    """#356: the module's dynamic attributes (current_scene, scenes, ...).

    These are getset descriptors on type(mcrfpy), not entries in the module dict.
    Introspecting the *descriptor* gives the declared type and read-only flag from
    its docstring; introspecting the module's live *value* does not -- at generation
    time current_scene is None, which is how it was previously typed 'NoneType'.
    """
    attrs = {}
    for name, descr in vars(type(mcrfpy)).items():
        if name.startswith("_"):
            continue
        if isinstance(descr, types.GetSetDescriptorType):
            attrs[name] = descr.__doc__ or ""
    return attrs


def classify_module():
    classes = {}
    functions = {}
    constants = {}
    submodules = {}
    dynamic = module_attributes()
    for name in sorted(dir(mcrfpy)):
        if name.startswith("_") or name in dynamic:
            continue
        attr = getattr(mcrfpy, name)
        if isinstance(attr, types.ModuleType):
            submodules[name] = attr
        elif inspect.isclass(attr):
            classes[name] = attr
        elif callable(attr):
            functions[name] = attr
        else:
            constants[name] = attr
    return classes, functions, constants, submodules, dynamic


def internal_types(exported):
    """Every type the engine readied under the mcrfpy module but did not export
    (GridPoint, VoxelPoint, UICollection, ...): the API returns them, so the stub
    must declare them. Found by walking object's subclass tree, so a new internal
    type is picked up without being listed anywhere."""
    found, seen = {}, set()
    exported_ids = {id(c) for c in exported.values()}
    stack = [object]
    while stack:
        for sub in type.__subclasses__(stack.pop()):
            if sub in seen:
                continue
            seen.add(sub)
            stack.append(sub)
            if (getattr(sub, "__module__", "") == "mcrfpy" and id(sub) not in exported_ids
                    and sub is not type(mcrfpy) and sub.__name__ not in exported):
                found[sub.__name__] = sub
    return found


def check_complete(text, classes, internal, functions, submodules, dynamic):
    """Fail the run if any public name of mcrfpy has no declaration in the stub (#611)."""
    tree = ast.parse(text)
    declared = set()
    for node in tree.body:
        if isinstance(node, (ast.ClassDef, ast.FunctionDef)):
            declared.add(node.name)
        elif isinstance(node, ast.AnnAssign) and isinstance(node.target, ast.Name):
            declared.add(node.target.id)
        elif isinstance(node, ast.Assign):
            declared.update(t.id for t in node.targets if isinstance(t, ast.Name))
    wanted = set(classes) | set(internal) | set(functions) | set(submodules) | set(dynamic)
    missing = sorted(wanted - declared)
    if missing:
        print("ERROR: names of mcrfpy with no declaration in the stub: " + ", ".join(missing))
        sys.exit(1)


def main():
    classes, functions, constants, submodules, dynamic = classify_module()
    internal = internal_types(classes)

    out_lines = [HEADER]

    # Emit classes (enums first so forward-reference order is sensible)
    enum_names = [n for n, c in classes.items() if is_enum_like(c)]
    other_names = [n for n in classes if n not in enum_names]

    out_lines.append("# --- Enums --------------------------------------------------------------")
    for n in sorted(enum_names):
        out_lines.append(emit_class(n, classes[n]))
        out_lines.append("")

    out_lines.append("# --- Classes ------------------------------------------------------------")
    aliases = []
    for n in sorted(other_names):
        real = classes[n].__name__
        if real != n and classes.get(real) is classes[n]:
            aliases.append(f"{n} = {real}")  # the same type object (Grid is GridView, #361)
            continue
        out_lines.append(emit_class(n, classes[n]))
        out_lines.append("")
    out_lines.extend(aliases)
    out_lines.append("")

    out_lines.append("# --- Internal types: returned by the API, not constructed ---------------")
    for n in sorted(internal):
        out_lines.append(emit_class(n, internal[n]))
        out_lines.append("")

    out_lines.append("# --- Submodules ---------------------------------------------------------")
    for n in sorted(submodules):
        out_lines.append(emit_submodule(n, submodules[n]))
        out_lines.append("")

    out_lines.append("# --- Module-level functions ---------------------------------------------")
    for n in sorted(functions):
        fn = functions[n]
        out_lines.append(emit_function(n, fn.__doc__ or ""))

    out_lines.append("")
    out_lines.append("# --- Module-level constants ---------------------------------------------")
    for n in sorted(constants):
        v = constants[n]
        t = type(v).__name__
        out_lines.append(f"{n}: {t}")

    out_lines.append("")
    out_lines.append("# --- Module-level dynamic attributes (#356) -----------------------------")
    for n in sorted(dynamic):
        doc = dynamic[n]
        t = property_type_hint(doc)
        note = "  # read-only" if property_is_readonly(doc) else ""
        out_lines.append(f"{n}: {t}{note}")

    out_text = "\n".join(out_lines).rstrip() + "\n"
    check_complete(out_text, classes, internal, functions, submodules, dynamic)

    stubs_dir = Path("stubs")
    stubs_dir.mkdir(exist_ok=True)
    (stubs_dir / "mcrfpy.pyi").write_text(out_text)
    (stubs_dir / "py.typed").write_text("")

    print(f"Wrote stubs/mcrfpy.pyi ({len(out_text)} bytes, "
          f"{len(classes)} classes, {len(functions)} functions, "
          f"{len(constants)} constants, {len(dynamic)} dynamic attributes, "
          f"{len(submodules)} submodules, {len(internal)} internal types)")
    print(f"{len(UNTYPED)} members have a parameter or return type the docstring does not declare")
    if FALLBACKS:
        print(f"{len(FALLBACKS)} members have no parseable signature in their docstring and "
              f"are stubbed as (*args, **kwargs) -> Any:")
        for f in FALLBACKS:
            print("  " + f)


if __name__ == "__main__":
    main()
    sys.exit(0)  # #350: headless --exec must declare its outcome
