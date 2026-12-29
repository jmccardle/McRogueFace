"""Every constructor keyword is documented, and every documented keyword is accepted (#827).

`Sprite(snapshot=frame)` was accepted by UISprite::init for months and appeared in no
docstring, stub or reference page, and nothing noticed: the doc tooling checks the FORM of
PyMethodDef/PyGetSetDef doc slots (tools/audit_pymethoddef.py), the stub generator reads the
class doc's first line (where `**kwargs` swallows any name), and the API snapshot skips
__init__ entirely. This test closes that gap.

For every exported mcrfpy type that defines its own tp_init, it compares:

  accepted   -- the keyword names of the C++ init function: the string literals of every
                `static [const] char* NAME[] = {...}` array in its body, the names it looks
                up in the kwargs dict itself (PyDict_GetItemString, strcmp in a PyDict_Next
                loop), and those of another type's init it hands its keywords on to
                (ScrollView -> Frame), read from src/.
                A kwlist is a local static of a C function, so Python cannot introspect it,
                and CPython's "invalid keyword argument" error does not list the valid ones;
                the source is the only place the list exists. It is read here (plain
                Python, no tree-sitter, so the test runs in the default suite) by
                following the type's `.tp_init` to the function's definition.
  documented -- the names the class doc gives: its constructor line(s) (`Name(a, b=1, ...)`)
                and the entries of its Args / Keyword Args sections.

A name accepted but not documented, or documented but not accepted, fails the test. So do: a
constructor line whose positional order is not the init's (Grid's doc said grid_size first,
the init takes pos first); an init that never reads its keywords yet can succeed (they are
silently dropped); a type whose keywords cannot be read (the test must not silently cover
less than it says); and a class doc listing an attribute the class does not have.
"""
import mcrfpy
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(REPO, "src")



# --------------------------------------------------------------------------- source side
def strip_comments(text):
    """Blank out // and /* */ comments, keeping string and char literals and line count."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("\n" * text.count("\n", i, j))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def match_brace(text, open_idx):
    """Index just past the brace that closes text[open_idx] == '{' (strings skipped)."""
    depth = 0
    i, n = open_idx, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            i = j + 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    raise ValueError("unbalanced braces")


def load_sources():
    sources = {}
    for root, _dirs, files in os.walk(SRC):
        for f in files:
            if f.endswith((".cpp", ".h")):
                path = os.path.join(root, f)
                with open(path, encoding="utf-8", errors="replace") as fh:
                    sources[os.path.relpath(path, REPO)] = strip_comments(fh.read())
    return sources


TYPE_OBJ = re.compile(r"\bPyTypeObject\s+(?:\w+::)*(\w+)\s*=\s*\{")
TP_NAME = re.compile(r"\.tp_name\s*=\s*\"mcrfpy\.(\w+)\"")
TP_INIT = re.compile(r"\.tp_init\s*=\s*(?:\(\s*initproc\s*\)\s*)?(\[|[\w:]+)")
LATE_INIT = re.compile(r"(\w+)\s*\.\s*tp_init\s*=\s*(?:\(\s*initproc\s*\)\s*)?([\w:]+)\s*;")
KWARRAY = re.compile(r"\bstatic\s+(?:const\s+)?char\s*\*\s*(?:const\s+)?\w+\s*\[\s*\]\s*=\s*\{")
STRING = re.compile(r'"((?:[^"\\]|\\.)*)"')


def init_functions(sources):
    """{python type name: (init function name or the lambda body, file)}"""
    late = {}
    for text in sources.values():
        for m in LATE_INIT.finditer(text):
            late[m.group(1)] = m.group(2)
    found = {}
    for path, text in sources.items():
        for m in TYPE_OBJ.finditer(text):
            end = match_brace(text, m.end() - 1)
            block = text[m.end() - 1:end]
            name = TP_NAME.search(block)
            if not name:
                continue
            init = TP_INIT.search(block)
            if init and init.group(1) == "[":
                # a lambda: its body is the init
                lam = block.index("{", init.end())
                found[name.group(1)] = ("<lambda>", block[lam:match_brace(block, lam)], path)
            elif init:
                found[name.group(1)] = (init.group(1), None, path)
            elif m.group(1) in late:
                found[name.group(1)] = (late[m.group(1)], None, path)
    return found


def _definitions(text, tail):
    """Bodies of definitions of the name `tail` (a list of components) in text."""
    pat = re.compile(r"(?<![\w:])" + r"\s*::\s*".join(map(re.escape, tail)) + r"\s*\(")
    for m in pat.finditer(text):
        # the parameter list, then '{' (a definition) rather than ';' (a declaration/call)
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += {"(": 1, ")": -1}.get(text[i], 0)
            i += 1
        rest = text[i:i + 40].lstrip()
        if rest.startswith("{"):
            brace = text.index("{", i)
            yield text[brace:match_brace(text, brace)]


def function_body(sources, qualname):
    """The body of the definition of `qualname` (UISprite::init, mcrf::Model3D::init,
    mcrf::treenode_py::init), and its file. A definition may be written inside
    `namespace X {` blocks, so the leading components are also looked for as namespaces."""
    parts = [p for p in qualname.split("::") if p]
    for k in range(len(parts)):
        scope, tail = parts[:k], parts[k:]
        for path, text in sources.items():
            regions = [text]
            for ns in scope:
                nxt = []
                for region in regions:
                    for m in re.finditer(r"\bnamespace\s+" + re.escape(ns) + r"\s*\{", region):
                        b = m.end() - 1
                        nxt.append(region[b:match_brace(region, b)])
                regions = nxt
            if k and not regions:
                continue
            for region in regions:
                for body in _definitions(region, tail):
                    return body, path
    return None, None


def first_kwarray(body):
    """The names of the init's first kwlist array, in order ([] if it has none)."""
    m = KWARRAY.search(body)
    if not m:
        return []
    return [n for n in STRING.findall(body[m.end():match_brace(body, m.end() - 1)]) if n]


DICT_LOOKUP = re.compile(r"\b_?PyDict_GetItemString(?:WithError|Ref)?\s*\([^,;]+,\s*\"(\w+)\"")
STRCMP = re.compile(r"\bstrcmp\s*\(\s*\w+\s*,\s*\"(\w+)\"\s*\)\s*==\s*0")
DELEGATE = re.compile(r"\b((?:\w+::)+init\w*)\s*\(\s*self\b")


def accepted_keywords(sources, body, seen=None):
    """Keyword names the init body accepts: its kwlist arrays, the names it looks up in
    the kwargs dict itself, those it compares while walking the dict with PyDict_Next, and
    those of another type's init it hands the keywords on to (ScrollView -> Frame)."""
    seen = seen if seen is not None else set()
    names = []

    def add(n):
        if n and n not in names:
            names.append(n)
    for m in KWARRAY.finditer(body):
        end = match_brace(body, m.end() - 1)
        for s in STRING.findall(body[m.end():end]):
            add(s)
    for m in DICT_LOOKUP.finditer(body):
        add(m.group(1))
    if "PyDict_Next" in body:
        for m in STRCMP.finditer(body):
            add(m.group(1))
    for m in DELEGATE.finditer(body):
        q = m.group(1)
        if q in seen:
            continue
        seen.add(q)
        sub, _ = function_body(sources, q)
        if sub:
            for n in accepted_keywords(sources, sub, seen):
                add(n)
    return names


# ------------------------------------------------------------------------------ doc side
SECTION = re.compile(r"^([A-Z][\w ]*):\s*$")
ARG_SECTIONS = {"args", "arguments", "keyword args", "keyword arguments", "parameters"}
ENTRY = re.compile(r"^(\*{0,2}[A-Za-z_]\w*(?:\s*\([^)]*\))?(?:\s*,\s*[A-Za-z_]\w*"
                   r"(?:\s*\([^)]*\))?)*)\s*(?:\(|:)")


def signature_names(line):
    """(keyword-capable names, positional-only names) of `Name(a, /, b=1, *, c=2, **kw)`,
    or None if the line is not a call signature."""
    m = re.match(r"^\s*\w+\((.*)\)\s*(?:->.*)?$", line)
    if not m:
        return None
    params = []
    depth, cur = 0, ""
    for ch in m.group(1) + ",":
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            params.append(cur.strip())
            cur = ""
            continue
        cur += ch
    names, posonly = [], []
    for p in params:
        if p == "/":
            posonly, names = posonly + names, []
            continue
        p = re.split(r"[=:]", p, maxsplit=1)[0].strip()
        if re.fullmatch(r"\*[A-Za-z_]\w*", p):
            posonly.append(p[1:])  # *steps: positional, never a keyword
        elif re.fullmatch(r"[A-Za-z_]\w*", p):
            names.append(p)
    return names, posonly


EVERY_KEYWORD_OF = re.compile(r"^Every (\w+) keyword\b")


def signature_forms(cls):
    """[(keyword-capable names, positional-only names, keyword-only from index)] of each
    constructor line of the class doc."""
    forms = []
    for line in (cls.__doc__ or "").splitlines():
        if not line.strip():
            break
        for form in re.split(r"\s+or\s+", line.strip()):
            sig = signature_names(form)
            if sig:
                m = re.match(r"^\s*\w+\((.*)\)", form)
                params = [p.strip() for p in m.group(1).split(",")]
                star = next((i for i, p in enumerate(params) if p.startswith("*")), None)
                forms.append((sig[0], sig[1], star))
    return forms


def documented_keywords(cls):
    """(names the class doc offers as keywords, names it marks positional-only, types whose
    keywords it says it takes as well: "Every Frame keyword (...)")."""
    doc = cls.__doc__ or ""
    lines = doc.splitlines()
    names, posonly, every_of = set(), set(), set()
    # constructor line(s): the leading lines that look like a call, before the first blank
    for line in lines:
        if not line.strip():
            break
        for form in re.split(r"\s+or\s+", line.strip()):
            sig = signature_names(form)
            if sig:
                names.update(sig[0])
                posonly.update(sig[1])
    # Args / Keyword Args entries: the lines at the section's own indentation (deeper lines
    # continue an entry). "a, b (type): ..." and "a (T), b (U): ..." document both names.
    # an entry that ends in ',' carries on in the next line at the same indentation
    joined = []
    for line in lines:
        if joined and joined[-1].rstrip().endswith(",") and line.strip() and \
                len(line) - len(line.lstrip()) == len(joined[-1]) - len(joined[-1].lstrip()):
            joined[-1] = joined[-1].rstrip() + " " + line.strip()
        else:
            joined.append(line)
    section, indent = None, None
    for line in joined:
        if not line.strip():
            continue
        s = SECTION.match(line)
        if s:
            section, indent = s.group(1).strip().lower(), None
            continue
        if not line.startswith(" "):
            section = None
            continue
        if section not in ARG_SECTIONS:
            continue
        here = len(line) - len(line.lstrip())
        if indent is None:
            indent = here
        if here != indent:
            continue
        ref = EVERY_KEYWORD_OF.match(line.strip())
        if ref:
            every_of.add(ref.group(1))
            continue
        e = ENTRY.match(line.strip())
        if e:
            for n in re.sub(r"\([^)]*\)", "", e.group(1)).split(","):
                n = n.strip()
                if n.startswith("*"):
                    posonly.add(n.lstrip("*"))
                elif n:
                    names.add(n)
    names -= posonly
    return names, posonly, every_of


def documented_attributes(cls):
    """Names in the class doc's Attributes / Properties sections (entry lines only)."""
    names, section, indent = [], None, None
    for line in (cls.__doc__ or "").splitlines():
        if not line.strip():
            continue
        s = SECTION.match(line)
        if s:
            section, indent = s.group(1).strip().lower(), None
            continue
        if not line.startswith(" "):
            section = None
            continue
        if section not in ("attributes", "properties"):
            continue
        here = len(line) - len(line.lstrip())
        indent = here if indent is None else indent
        if here != indent:
            continue
        e = re.match(r"^([A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*)*)\s*[(:]", line.strip())
        if e:
            names += [n.strip() for n in e.group(1).split(",")]
    return names


# ---------------------------------------------------------------------------------- test
KWDS_USED = re.compile(r"\bkw(?:ds|args)\b")
# The init walks its keywords and sets each as an attribute (Theme(**fields)).
ATTRIBUTE_KEYWORDS = re.compile(r"PyDict_Next\s*\(\s*kw(?:ds|args)\b[^}]*?"
                                r"\b(?:PyObject_SetAttr|set_field_by_name)\s*\(")
CAN_SUCCEED = re.compile(r"\breturn\s+(?!-\s*1\s*;)[^;]+;")


# Findings that are behaviour, not documentation: each waits for a decision, and the test
# fails once an entry no longer applies, so the list can only shrink.
KNOWN_BEHAVIOUR = {
    "Mouse": "Mouse() ignores every keyword (and is constructible at all; mcrfpy.mouse is "
             "the singleton)",
    "Sound": "Sound(source) parses with PyArg_ParseTuple, so Sound('a.wav', volume=50) "
             "silently drops volume",
}


def constructor_types():
    """{type name: type} for every exported type with its own tp_init (aliases once)."""
    found = {}
    for pyname in sorted(dir(mcrfpy)):
        cls = getattr(mcrfpy, pyname)
        if isinstance(cls, type) and "__init__" in cls.__dict__ and cls.__module__ == "mcrfpy":
            found.setdefault(cls.__name__, cls)
    return found


def main():
    sources = load_sources()
    inits = init_functions(sources)
    failures = []
    accepted_of, where, first_kwlist = {}, {}, {}
    no_keywords = attribute_keywords = 0
    known_seen = set()
    types_ = constructor_types()
    for tpname, cls in types_.items():
        if tpname not in inits:
            failures.append(f"{tpname}: no PyTypeObject with tp_name \"mcrfpy.{tpname}\" "
                            "and a tp_init found in src/")
            continue
        fname, body, path = inits[tpname]
        if body is None:
            body, path = function_body(sources, fname)
        if body is None:
            failures.append(f"{tpname}: definition of its tp_init {fname} not found in src/")
            continue
        accepted = accepted_keywords(sources, body)
        if accepted:
            accepted_of[tpname], where[tpname] = accepted, f"{fname} ({path})"
            first_kwlist[tpname] = first_kwarray(body)
            continue
        if ATTRIBUTE_KEYWORDS.search(body):
            # keywords are the type's attributes: the doc must say so with **name, and a
            # name that is no attribute must raise
            attribute_keywords += 1
            first = (cls.__doc__ or "").splitlines()[:1]
            if not first or "**" not in first[0]:
                failures.append(f"{tpname}: {fname} sets its keywords as attributes, and the "
                                "class doc's constructor line has no **name saying so")
            try:
                cls(_mcrf_827_probe=1)
            except (TypeError, AttributeError):
                pass
            else:
                failures.append(f"{tpname}({'_mcrf_827_probe'}=1) is silently accepted")
            continue
        if KWDS_USED.search(body):
            failures.append(f"{tpname}: {fname} ({path}) reads its keywords in a way this "
                            "test cannot follow; teach accepted_keywords() the pattern")
            continue
        no_keywords += 1
        if CAN_SUCCEED.search(body):
            # an init that can succeed without ever reading its keywords drops them silently
            if tpname in KNOWN_BEHAVIOUR:
                known_seen.add(tpname)
                continue
            failures.append(f"{tpname}: {fname} ({path}) never reads its keywords, so "
                            f"{tpname}(..., anything=1) silently ignores them")
    for tpname, accepted in accepted_of.items():
        cls = types_[tpname]
        documented, posonly, every_of = documented_keywords(cls)
        for other in every_of:
            if other not in accepted_of:
                failures.append(f"{tpname}: its doc refers to every {other} keyword, and "
                                f"{other} has no keyword list here")
                continue
            documented |= set(accepted_of[other])
        # The positional order a constructor line shows must be the order the init takes
        # them in: Grid(grid_size, pos) over an init reading (pos, size, grid_size) puts a
        # grid size into pos.
        first_array = first_kwlist[tpname]
        for names, posnames, star in signature_forms(cls):
            if posnames or not first_array:
                continue  # positional-only forms are parsed by hand (Color('red'))
            shown = names if star is None else names[:star]
            if all(n in first_array for n in shown) and \
                    [first_array.index(n) for n in shown] != list(range(len(shown))):
                failures.append(f"{tpname}: the constructor line shows positional order "
                                f"({', '.join(shown)}), and {where[tpname]} takes "
                                f"({', '.join(first_array[:len(shown)])})")
        undocumented = [k for k in accepted if k not in documented and k not in posonly]
        unaccepted = sorted(documented - set(accepted))
        if undocumented:
            failures.append(f"{tpname}: accepted by {where[tpname]} but not in the class "
                            f"doc: {', '.join(undocumented)}")
        if unaccepted:
            failures.append(f"{tpname}: documented but not accepted by {where[tpname]}: "
                            f"{', '.join(unaccepted)}")
    for tpname in sorted(set(KNOWN_BEHAVIOUR) - known_seen):
        failures.append(f"{tpname}: in KNOWN_BEHAVIOUR but no longer drops its keywords; "
                        "remove the entry")
    # The same class docs list attributes: each must exist (Sprite's doc promised w and h).
    for pyname in sorted(dir(mcrfpy)):
        cls = getattr(mcrfpy, pyname)
        if isinstance(cls, type) and cls.__module__ == "mcrfpy" and cls.__name__ == pyname:
            missing = [n for n in documented_attributes(cls) if not hasattr(cls, n)]
            if missing:
                failures.append(f"{pyname}: the class doc lists attributes it does not have: "
                                f"{', '.join(missing)}")
    checked = len(accepted_of)
    if checked < 40:
        failures.append(f"only {checked} constructors checked: the source reader lost track")
    for f in failures:
        print("FAIL", f)
    summary = (f"{checked} constructors with a keyword list, {attribute_keywords} taking "
               f"attributes as keywords, {no_keywords} taking none")
    if failures:
        print(f"{len(failures)} problem(s); {summary}")
        sys.exit(1)
    print(f"PASS: every constructor keyword is documented and accepted ({summary})")
    sys.exit(0)


if __name__ == "__main__":
    main()
