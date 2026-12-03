"""EntityCollection3D has exactly the 2D EntityCollection sequence protocol (#658).

ONE list of sequence-protocol checks runs against:
  (a) grid.entities     with mcrfpy.Entity
  (b) viewport.entities with mcrfpy.Entity3D
  (c) entity.children   with mcrfpy.Entity3D   (#653)
so the two collection types cannot drift apart again. Error messages raised by (b)/(c) must
equal the 2D ones once the type names are normalised.
"""
import gc
import sys
import weakref

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        print("FAIL: " + msg)
        failures.append(msg)


class Orc(mcrfpy.Entity):
    pass


class Orc3(mcrfpy.Entity3D):
    pass


class Kind:
    """A factory for one flavour of collection."""

    def __init__(self, label, entity_type, sub_type, cell, make_owner, get_coll, hierarchy=False):
        self.label = label
        self.entity_type = entity_type
        self.sub_type = sub_type
        self._cell = cell
        self._make_owner = make_owner
        self._get_coll = get_coll
        self.hierarchy = hierarchy
        self.owners = []     # keep owners alive
        self.messages = {}   # check label -> normalised message

    def coll(self):
        owner = self._make_owner()
        self.owners.append(owner)
        return self._get_coll(owner)

    def ent(self, name=None, sub=False):
        e = (self.sub_type if sub else self.entity_type)(**{self._cell[0]: self._cell[1]})
        if name is not None:
            e.name = name
        return e

    def raises(self, exc, label, fn, *args):
        try:
            fn(*args)
        except exc as ex:
            self.messages[label] = (type(ex).__name__, str(ex).replace("EntityCollection3D", "EntityCollection")
                                    .replace("Entity3D", "Entity"))
            return True
        except Exception as ex:
            check(False, f"{self.label}: {label}: expected {exc.__name__}, got {type(ex).__name__}: {ex}")
            return False
        check(False, f"{self.label}: {label}: expected {exc.__name__}, nothing raised")
        return False


def make_grid(_=None):
    return mcrfpy.Grid(grid_size=(10, 10), pos=(0, 0), size=(160, 160), texture=mcrfpy.default_texture)


def make_vp(_=None):
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(100, 100))
    vp.set_grid_size(16, 16)
    return vp


KINDS = [
    Kind("2D grid.entities", mcrfpy.Entity, Orc, ("grid_pos", (1, 1)), make_grid, lambda o: o.entities),
    Kind("3D viewport.entities", mcrfpy.Entity3D, Orc3, ("pos", (1, 1)), make_vp, lambda o: o.entities),
    Kind("3D entity.children", mcrfpy.Entity3D, Orc3, ("pos", (1, 1)), lambda: mcrfpy.Entity3D(),
         lambda o: o.children, hierarchy=True),
]


def names(c):
    return [e.name for e in c]


def filled(k, n=4, prefix="e"):
    c = k.coll()
    es = [k.ent(f"{prefix}{i}") for i in range(n)]
    for e in es:
        c.append(e)
    return c, es


# ---------------------------------------------------------------------------------------
# Shared checks. Each takes a Kind.
# ---------------------------------------------------------------------------------------

def t_basic(k):
    c, es = filled(k)
    check(len(c) == 4, f"{k.label}: len")
    check(list(c) == es, f"{k.label}: iteration order / identity")
    check(c[0] is es[0] and c[-1] is es[3] and c[-4] is es[0], f"{k.label}: int index incl. negative, identity")
    check(es[1] in c and k.ent() not in c and 42 not in c and None not in c, f"{k.label}: contains")
    check(c.index(es[2]) == 2 and c.count(es[2]) == 1 and c.count(k.ent()) == 0 and c.count(42) == 0,
          f"{k.label}: index/count")
    check(k.raises(IndexError, "getitem oob", lambda: c[4]), f"{k.label}: c[4]")
    check(k.raises(IndexError, "getitem neg oob", lambda: c[-5]), f"{k.label}: c[-5]")
    k.raises(TypeError, "getitem str", lambda: c["a"])
    k.raises(TypeError, "getitem float", lambda: c[1.0])
    k.raises(ValueError, "index missing", c.index, k.ent())
    k.raises(TypeError, "index type", c.index, 42)
    check(c.append(k.ent("x")) is None and len(c) == 5, f"{k.label}: append returns None")


def t_append_move_extend(k):
    c, es = filled(k)
    c.append(es[0])           # a member moves to the end, never twice
    check(names(c) == ["e1", "e2", "e3", "e0"], f"{k.label}: append of member moves to end: {names(c)}")
    k.raises(TypeError, "append type", c.append, 42)
    k.raises(TypeError, "append None", c.append, None)
    c.extend([k.ent("a"), k.ent("b")])
    check(names(c)[-2:] == ["a", "b"], f"{k.label}: extend")
    c.extend(iter([k.ent("g")]))
    check(names(c)[-1] == "g", f"{k.label}: extend takes any iterable")
    n = len(c)
    k.raises(TypeError, "extend non-iterable", c.extend, 42)
    k.raises(TypeError, "extend bad item", c.extend, [k.ent("zz"), 42])
    check(len(c) == n, f"{k.label}: a failed extend changed nothing")
    d = k.ent("dup")
    k.raises(ValueError, "extend dup", c.extend, [d, d])
    check(len(c) == n and d not in c, f"{k.label}: extend with a duplicate changed nothing")
    c.extend([es[1], es[2]])  # members move
    check(len(c) == n and names(c)[-2:] == ["e1", "e2"], f"{k.label}: extend moves members {names(c)}")
    c += [k.ent("p"), k.ent("q")]
    check(names(c)[-2:] == ["p", "q"] and len(c) == n + 2, f"{k.label}: +=")
    r = c
    r += []
    check(r is c, f"{k.label}: += returns the collection")


def t_insert(k):
    c, es = filled(k)
    x = k.ent("x")
    c.insert(1, x)
    check(names(c) == ["e0", "x", "e1", "e2", "e3"], f"{k.label}: insert {names(c)}")
    c.insert(-1, k.ent("y"))
    check(names(c) == ["e0", "x", "e1", "e2", "y", "e3"], f"{k.label}: insert negative {names(c)}")
    c.insert(99, k.ent("end"))
    c.insert(-99, k.ent("start"))
    check(names(c)[0] == "start" and names(c)[-1] == "end", f"{k.label}: insert clamps")
    c.insert(0, es[3])        # member moves
    check(names(c)[0] == "e3" and names(c).count("e3") == 1, f"{k.label}: insert of member moves {names(c)}")
    k.raises(TypeError, "insert type", c.insert, 0, 42)
    k.raises(TypeError, "insert idx", c.insert, "a", k.ent())
    check(c.insert(0, k.ent()) is None, f"{k.label}: insert returns None")


def t_remove_pop_clear(k):
    c, es = filled(k)
    c.remove(es[1])
    check(names(c) == ["e0", "e2", "e3"], f"{k.label}: remove")
    k.raises(ValueError, "remove missing", c.remove, es[1])
    k.raises(TypeError, "remove type", c.remove, 42)
    check(c.pop() is es[3] and c.pop(0) is es[0] and c.pop(-1) is es[2], f"{k.label}: pop variants")
    check(len(c) == 0, f"{k.label}: empty after pops")
    k.raises(IndexError, "pop empty", c.pop)
    c, es = filled(k)
    k.raises(IndexError, "pop oob", c.pop, 9)
    k.raises(IndexError, "pop neg oob", c.pop, -9)
    k.raises(TypeError, "pop type", c.pop, "a")
    c.clear()
    check(len(c) == 0 and list(c) == [], f"{k.label}: clear")
    check(c.clear() is None, f"{k.label}: clear on empty")


def t_find(k):
    c, es = filled(k)
    c.append(k.ent("zed"))
    check(c.find("e2") is es[2], f"{k.label}: find exact -> entity")
    check(c.find("nope") is None, f"{k.label}: find missing -> None")
    r = c.find("e*")
    check(isinstance(r, list) and r == es, f"{k.label}: find prefix wildcard -> list")
    check(c.find("*d") == [c[-1]], f"{k.label}: find suffix wildcard")
    check([e.name for e in c.find("*e*")] == names(c)[:4] + ["zed"], f"{k.label}: find substring wildcard")
    check(c.find("q*") == [], f"{k.label}: wildcard no match -> []")
    check(c.find(name="e1") is es[1], f"{k.label}: find(name=)")
    k.raises(TypeError, "find type", c.find, 42)


def t_concat(k):
    c, es = filled(k, 2)
    r = c + [1, "x"]
    check(isinstance(r, list) and r[:2] == es and r[2:] == [1, "x"], f"{k.label}: + gives a list")
    check(len(c) == 2, f"{k.label}: + leaves the collection alone")
    k.raises(TypeError, "concat type", lambda: c + 5)


def t_slice_get(k):
    c, es = filled(k, 5)
    check(c[1:3] == es[1:3] and c[:] == es and c[::2] == es[::2] and c[::-1] == es[::-1],
          f"{k.label}: slice get")
    check(c[-2:] == es[-2:] and c[10:] == [] and c[1:1] == [], f"{k.label}: slice edges")
    check(isinstance(c[1:3], list), f"{k.label}: slice is a list")


def t_slice_del(k):
    c, es = filled(k, 6)
    del c[1:3]
    check(names(c) == ["e0", "e3", "e4", "e5"], f"{k.label}: del slice {names(c)}")
    del c[::2]
    check(names(c) == ["e3", "e5"], f"{k.label}: del extended slice {names(c)}")
    del c[0]
    check(names(c) == ["e5"], f"{k.label}: del int")
    k.raises(IndexError, "delitem oob", lambda: c.__delitem__(5))
    # #667: this segfaulted on the 2D collection (reversed range passed to erase)
    c2, _ = filled(k, 4)
    del c2[3:1]
    check(len(c2) == 4, f"{k.label}: del of an empty reversed slice removes nothing")
    del c[:]
    check(len(c) == 0, f"{k.label}: del [:]")
    check(es[0] not in c, f"{k.label}: removed not contained")


def t_slice_set(k):
    c, es = filled(k, 5)
    a, b = k.ent("a"), k.ent("b")
    c[1:3] = [a, b, k.ent("c")]
    check(names(c) == ["e0", "a", "b", "c", "e3", "e4"], f"{k.label}: grow slice {names(c)}")
    c[1:4] = []
    check(names(c) == ["e0", "e3", "e4"], f"{k.label}: shrink slice {names(c)}")
    c[::2] = [k.ent("s0"), k.ent("s1")]
    check(names(c) == ["s0", "e3", "s1"], f"{k.label}: extended slice set {names(c)}")
    k.raises(ValueError, "ext size", lambda: c.__setitem__(slice(None, None, 2), [k.ent()]))
    k.raises(TypeError, "slice non-seq", lambda: c.__setitem__(slice(0, 1), 5))
    k.raises(TypeError, "slice bad item", lambda: c.__setitem__(slice(0, 1), [42]))
    d = k.ent("dup")
    k.raises(ValueError, "slice dup", lambda: c.__setitem__(slice(0, 1), [d, d]))
    check(names(c) == ["s0", "e3", "s1"] and d not in c, f"{k.label}: failed slice set changed nothing")
    # a member inside the value list moves, never duplicates
    c, es = filled(k, 4)
    c[0:1] = [es[3], k.ent("n")]
    check(names(c) == ["e3", "n", "e1", "e2"], f"{k.label}: member in slice value moves {names(c)}")
    c, es = filled(k, 4)
    c[::2] = [es[1], es[3]]
    check(names(c) == ["e1", "e3"], f"{k.label}: member in extended slice {names(c)}")
    check(es[0] not in c and es[2] not in c, f"{k.label}: displaced entities left")
    # #667: assigning to an empty slice (reversed or not) inserts at `start`, as a list does,
    # and never duplicates the members between stop and start
    for sl in (slice(3, 1), slice(4, 0), slice(5, 2), slice(-1, -3), slice(2, 2), slice(0, 0), slice(9, 1)):
        c, es = filled(k, 4)
        ref = [e.name for e in es]
        ref[sl] = ["n"]
        c[sl] = [k.ent("n")]
        check(names(c) == ref, f"{k.label}: c[{sl.start}:{sl.stop}] = [n] gave {names(c)}, a list gives {ref}")
        check(all(c.count(e) == 1 for e in es), f"{k.label}: c[{sl.start}:{sl.stop}] = [n] duplicated a member")


def t_setitem(k):
    c, es = filled(k, 4)
    n = k.ent("n")
    c[1] = n
    check(names(c) == ["e0", "n", "e2", "e3"] and es[1] not in c, f"{k.label}: setitem replaces")
    c[-1] = k.ent("last")
    check(names(c)[-1] == "last", f"{k.label}: setitem negative")
    c[0] = c[0]
    check(names(c)[0] == "e0" and len(c) == 4, f"{k.label}: setitem same element")
    c[3] = c[0]                       # a member replaces another: it moves
    check(names(c) == ["n", "e2", "e0"], f"{k.label}: setitem member moves {names(c)}")
    k.raises(IndexError, "setitem oob", lambda: c.__setitem__(9, k.ent()))
    k.raises(TypeError, "setitem type", lambda: c.__setitem__(0, 42))
    k.raises(TypeError, "setitem key", lambda: c.__setitem__("a", k.ent()))
    k.raises(TypeError, "delitem key", lambda: c.__delitem__("a"))


def t_moves_between(k):
    a, es = filled(k, 3, "a")
    b, fs = filled(k, 3, "b")
    b.append(es[0])
    check(es[0] not in a and es[0] in b and len(a) == 2 and len(b) == 4, f"{k.label}: append moves between")
    b.insert(0, es[1])
    check(es[1] not in a and b[0] is es[1], f"{k.label}: insert moves between")
    b.extend([es[2]])
    check(len(a) == 0 and len(b) == 6, f"{k.label}: extend moves between")
    a[0:0] = [fs[0]]
    check(fs[0] in a and fs[0] not in b and len(b) == 5, f"{k.label}: slice set moves between")
    a[0] = fs[1]
    check(fs[1] in a and fs[0] not in a and fs[1] not in b, f"{k.label}: setitem moves between")
    total = [e for e in list(a) + list(b)]
    check(len(total) == len(set(map(id, total))), f"{k.label}: no entity in two collections")


def t_iter_mutation(k):
    c, es = filled(k, 3)
    it = iter(c)
    next(it)
    c.append(k.ent())
    k.raises(RuntimeError, "iter mutate", next, it)
    check(len(list(c)) == 4, f"{k.label}: fresh iteration works")


def t_identity_and_pin(k):
    Sub = k.sub_type
    c = k.coll()
    e = k.ent("o", sub=True)
    e.mark = 7
    c.append(e)
    check(c[0] is e and c[-1] is e and list(c)[0] is e, f"{k.label}: identity")
    check(type(c[0]) is Sub, f"{k.label}: subclass type")

    def survives(path):
        gc.collect()
        back = c[0]
        check(type(back) is Sub and getattr(back, "mark", None) == 7, f"{k.label}: pin after {path}")

    del e
    survives("append")
    # remove -> re-add through every path; each releases and re-takes the pin
    ops = [
        ("pop+insert", lambda x: c.insert(0, c.pop())),
        ("remove+append", lambda x: (c.remove(x), c.append(x))),
        ("slice set", lambda x: c.__setitem__(slice(0, 1), [x])),
        ("setitem", lambda x: c.__setitem__(0, x)),
        ("extend", lambda x: c.extend([x])),
        ("insert", lambda x: c.insert(0, x)),
    ]
    for label, op in ops:
        x = c[0]
        op(x)
        del x
        survives(label)
    # released after removal, for every removal path
    for label, rm in [
        ("remove", lambda: c.remove(c[0])),
        ("pop", lambda: c.pop()),
        ("clear", lambda: c.clear()),
        ("del item", lambda: c.__delitem__(0)),
        ("del slice", lambda: c.__delitem__(slice(0, 1))),
        ("slice set empty", lambda: c.__setitem__(slice(0, 1), [])),
        ("setitem replaced", lambda: c.__setitem__(0, k.ent())),
        ("slice set replaced", lambda: c.__setitem__(slice(0, 1), [k.ent()])),
    ]:
        c.clear()
        e = k.ent("o", sub=True)
        e.mark = 7
        c.append(e)
        w = weakref.ref(e)
        del e
        gc.collect()
        check(w() is not None, f"{k.label}: {label}: alive while contained")
        r = rm()
        del r
        gc.collect()
        check(w() is None, f"{k.label}: {label}: released after removal")
    # a popped subclass keeps its type
    c.clear()
    e = k.ent("o", sub=True)
    e.mark = 7
    c.append(e)
    del e
    gc.collect()
    p = c.pop()
    check(type(p) is Sub and p.mark == 7, f"{k.label}: pop returns the subclass wrapper")


SHARED = [t_basic, t_append_move_extend, t_insert, t_remove_pop_clear, t_find, t_concat, t_slice_get,
          t_slice_del, t_slice_set, t_setitem, t_moves_between, t_iter_mutation, t_identity_and_pin]


# ---------------------------------------------------------------------------------------
# Hierarchy-only checks (c): every new path respects the #653 rules.
# ---------------------------------------------------------------------------------------

def hierarchy_checks():
    k = KINDS[2]
    a, b, c = mcrfpy.Entity3D(), mcrfpy.Entity3D(), mcrfpy.Entity3D()
    a.children.append(b)
    b.children.append(c)
    # every add path rejects a cycle, and changes nothing
    paths = {
        "append": lambda: c.children.append(a),
        "insert": lambda: c.children.insert(0, a),
        "extend": lambda: c.children.extend([mcrfpy.Entity3D(), a]),
        "+=": lambda: c.children.__iadd__([a]),
        "setitem": lambda: (c.children.append(mcrfpy.Entity3D()), c.children.__setitem__(0, a)),
        "slice set": lambda: c.children.__setitem__(slice(0, 0), [mcrfpy.Entity3D(), a]),
        "self": lambda: a.children.insert(0, a),
    }
    for label, fn in paths.items():
        before = [len(x.children) for x in (a, b, c)]
        ok = k.raises(ValueError, f"cycle {label}", fn)
        after = [len(x.children) for x in (a, b, c)]
        if label in ("setitem",):
            after[2] -= 1  # the helper appended one filler before the failing assignment
        check(ok and before == after, f"children: {label} rejects cycles and changes nothing {before} {after}")
        check(a.parent is None and b.parent is a and c.parent is b, f"children: {label}: parents intact")
    check(len(c.children) == 1, "children: setup filler only")  # from the setitem path
    c.children.clear()
    # slice assignment moving a root into children, and out again
    vp = make_vp()
    r = mcrfpy.Entity3D()
    vp.entities.append(r)
    a.children[0:0] = [r]
    check(r.parent is a and r not in vp.entities, "children: slice set moves a viewport root in")
    vp.entities[0:0] = [r]
    check(r.parent is None and r in vp.entities and r not in a.children, "children: viewport slice set takes it back")
    a.children.insert(0, r)
    check(r.parent is a and r not in vp.entities and a.children[0] is r, "children: insert moves a root in")
    vp.entities.insert(0, r)
    check(r.parent is None and r in vp.entities, "children: viewport insert moves a child out")
    # a child between two parents
    p2 = mcrfpy.Entity3D()
    p2.children[0:0] = [b]
    check(b.parent is p2 and b not in a.children, "children: slice set re-parents")
    # the hierarchy's own rule: a child takes no cell pos
    a.children.append(b)
    try:
        b.pos = (2, 2)
        check(False, "children: a child's cell pos raises")
    except Exception:
        pass


SKIP_NOTE = {
    # 3D hierarchy rules apply to (c) only: (a)/(b) have no ancestors, so cycle checks do not exist there.
    "hierarchy_checks": "only (c): cycles and the child cell-pos rule exist only for Entity3D.children",
}


def main():
    for k in KINDS:
        for t in SHARED:
            try:
                t(k)
            except Exception as ex:
                check(False, f"{k.label}: {t.__name__} raised {type(ex).__name__}: {ex}")
    try:
        hierarchy_checks()
    except Exception as ex:
        import traceback
        traceback.print_exc()
        check(False, f"hierarchy_checks raised {type(ex).__name__}: {ex}")

    # error types and (type-name-normalised) messages are the 2D ones
    ref = KINDS[0].messages
    for k in KINDS[1:]:
        for label, msg in k.messages.items():
            if label.startswith("cycle"):
                continue  # hierarchy-only
            check(label in ref, f"{k.label}: no 2D counterpart for {label}")
            if label in ref:
                check(msg == ref[label], f"{k.label}: {label}: {msg!r} != 2D {ref[label]!r}")
        for label in ref:
            check(label in k.messages, f"{k.label}: missing message for {label}")

    if failures:
        print(f"{len(failures)} failure(s)")
        sys.exit(1)
    print("PASS")
    sys.exit(0)


main()
