"""#730 (review): a TreeView's node model keeps per-tree generations and bounded key entries.

Driven through _mcrf_testhooks.treeview_model (a build with -DMCRF_TEST_HOOKS=ON):
  * an edit to a node of another tree, or of a subtree that left this view's tree, does not move
    this view's generation (so it does not re-flatten); an edit inside its tree does, and so do
    a root change and show_root;
  * the model's key entries stay bounded: discarding a big subtree and showing new nodes prunes
    the entries of the discarded nodes (weak entries kept them, and their allocations, before);
  * a discarded subtree's nodes are freed.
"""
import gc
import sys
import weakref

import _mcrf_testhooks as hooks
import mcrfpy

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


TN = mcrfpy.TreeNode
sc = mcrfpy.Scene("t730_nodemodel")
mcrfpy.current_scene = sc


def gen(v):
    return hooks.treeview_model(v)["generation"]


a_root = TN("a", children=[TN("a0", children=[TN("a00")]), TN("a1")])
b_root = TN("b", children=[TN("b0")])
va = mcrfpy.TreeView(pos=(0, 0), size=(200, 200), root=a_root)
vb = mcrfpy.TreeView(pos=(300, 0), size=(200, 200), root=b_root)
sc.children.append(va)
sc.children.append(vb)
va.visible_rows, vb.visible_rows

g = gen(va)
b_root.children[0].text = "b0!"
check(gen(va) == g, "an edit in another tree leaves this view's generation")
g = gen(va)
a_root.children[0].children[0].text = "a00!"
check(gen(va) > g, "an edit deep in this view's tree moves it")
g = gen(va)
gone = a_root.children[1]
a_root.children.remove(gone)
check(gen(va) > g, "removing a node moves it")
g = gen(va)
gone.text = "gone!"
gone.children.append(TN("under gone"))
check(gen(va) == g, "editing a subtree that left the tree does not")
g = gen(va)
va.show_root = True
check(gen(va) > g, "show_root moves it")
g = gen(va)
other = TN("other")
va.root = other
check(gen(va) > g, "a new root moves it")
g = gen(va)
a_root.text = "old root!"
check(gen(va) == g, "editing the old root (no longer here) does not")
g = gen(va)
other.text = "other!"
check(gen(va) > g, "editing the new root does")

# ---- bounded entries, discarded nodes freed ---------------------------------------------------
big = TN("big", children=[TN(f"n{i}") for i in range(2000)])
vc = mcrfpy.TreeView(pos=(0, 300), size=(200, 200), root=big)
sc.children.append(vc)
vc.visible_rows
check(hooks.treeview_model(vc)["entries"] >= 2000, f"the shown nodes have entries: {hooks.treeview_model(vc)}")
refs = [weakref.ref(c) for c in big.children]
big.children = []
gc.collect()
check(all(r() is None for r in refs), "a discarded subtree's nodes are freed")
for round_ in range(5):   # new nodes shown: the model prunes the dead entries as it grows
    big.children = [TN(f"m{round_}.{i}") for i in range(200)]
    vc.visible_rows
entries = hooks.treeview_model(vc)["entries"]
check(entries < 1000, f"the entries of discarded nodes are pruned (bounded): {entries}")

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
