#pragma once
// #730 (plan-730 §1.6): mcrfpy.TreeNode, a node of a tree a TreeView shows, and
// mcrf::NodeTreeModel, the TreeModel over a tree of them.
//
// A TreeNode is an identity type (one wrapper, kept by the wrapper cache; a Python subclass and
// its attributes survive while a container holds the node). Membership follows the drawables'
// rules (#442): a node has at most one owner, its parent node or the one NodeTreeModel that has
// it as root; every add MOVES it (out of its old parent, or out of its old slot in the same
// one); a cycle is refused before anything changes. TreeNode::link() is the one choke point.
// The identity pin (#436, #443) is held exactly while the node has an owner, synced in
// TreeNode::syncIdentityPin(). A node never appears on an overlay path.
//
// Generations are per tree (#730 review): every change a view would show stamps the TOP node of
// the edited node's tree (touch()) with a fresh value of one process-wide counter, so an edit in
// one tree never makes a view of another tree re-flatten, and a model's generation (the larger of
// its root's stamp and its own) never repeats a value, even when its root is replaced.
#include "Common.h"
#include "PyWrap.h"
#include "Python.h"
#include "widgets/TreeModel.h"
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace mcrf {

class NodeTreeModel;

class TreeNode : public std::enable_shared_from_this<TreeNode> {
public:
    TreeNode();
    ~TreeNode();
    TreeNode(const TreeNode&) = delete;
    TreeNode& operator=(const TreeNode&) = delete;

    // ---- what the row shows (call touch() after changing one) -------------------------------
    std::string text, detail, icon;
    std::optional<bool> checked;
    std::optional<mcrf::Color> color;
    bool bold = false;
    bool lazy = false;

    // ---- the payload: any Python object (a strong reference), or nullptr for None -----------
    PyObject* data() const { return data_; }
    void setData(PyObject* obj);            // takes a new reference to obj (nullptr: None)

    // ---- the tree ---------------------------------------------------------------------------
    const std::vector<std::shared_ptr<TreeNode>>& children() const { return children_; }
    std::shared_ptr<TreeNode> parent() const { return parent_.lock(); }
    NodeTreeModel* rootOf() const { return root_of_; }
    bool hasOwner() const { return !parent_.expired() || root_of_; }
    bool isAncestorOf(const TreeNode& n) const;   // n is below this node (not this node itself)
    int indexOf(const TreeNode& child) const;     // -1 if not a child

    // Whether `child` may go under `parent`: not the parent itself nor one of its ancestors.
    static bool canLink(const TreeNode& parent, const TreeNode& child);
    // THE choke point: put `child` at `index` (clamped to [0, size]) of `parent`'s children,
    // moving it out of wherever it was. Throws std::logic_error (and changes nothing) for a cycle.
    static void link(const std::shared_ptr<TreeNode>& parent, size_t index, const std::shared_ptr<TreeNode>& child);
    // Replace parent's children with `list` (one commit). Throws std::logic_error (and changes
    // nothing) for a cycle or a node named twice.
    static void replaceChildren(const std::shared_ptr<TreeNode>& parent,
                                const std::vector<std::shared_ptr<TreeNode>>& list);
    void removeFromParent();                // out of its parent node, or out of its model's root
    void removeChildAt(size_t index);

    // Something a view shows changed in this node's tree: stamp the tree's top node.
    void touch();
    // The stamp of the tree whose top this node is (meaningful on a top node).
    uint64_t treeGeneration() const { return tree_generation_; }
    static uint64_t nextGeneration();       // a fresh value of the process-wide counter

    // The model's key for this node: unique for the process, never reused.
    TreeKey key() const { return key_; }

    // ---- Python identity ----------------------------------------------------------------------
    uint64_t serial_number = 0;
    PyIdentityPin py_identity;
    void syncIdentityPin();
    // #441: what this node holds, reported / cleared only by an exclusive owner.
    int traverseOwned(visitproc visit, void* arg);
    void clearOwned();

private:
    friend class NodeTreeModel;
    void detachChild(size_t index);         // erase, unlink, unpin, touch (no Python code runs)

    std::vector<std::shared_ptr<TreeNode>> children_;
    std::weak_ptr<TreeNode> parent_;
    NodeTreeModel* root_of_ = nullptr;
    PyObject* data_ = nullptr;
    TreeKey key_;
    uint64_t tree_generation_ = 0;
};

// The TreeModel over one root TreeNode. Keys are TreeNode::key(); with show_root false the root's
// children are the top level, with it true the root itself is the one top-level item.
class NodeTreeModel : public TreeModel {
public:
    ~NodeTreeModel() override;

    std::shared_ptr<TreeNode> root() const { return root_; }
    // Make `node` the root (moving it out of its parent or its old model), or clear it (nullptr).
    void setRoot(const std::shared_ptr<TreeNode>& node);
    bool showRoot() const { return show_root_; }
    void setShowRoot(bool on);

    // The node for a key this model has handed out, or nullptr (unknown, or gone).
    std::shared_ptr<TreeNode> node(TreeKey key) const;
    // A node's key, registering it; 0 if the node is not in this model's tree.
    TreeKey keyOf(const std::shared_ptr<TreeNode>& node);
    bool contains(const TreeNode& node) const;

    // TreeModel
    uint64_t generation() const override;
    bool hasChildren(TreeKey key) const override;
    void children(TreeKey key, std::vector<TreeKey>& out) override;
    TreeRow row(TreeKey key) override;
    TreeKey parent(TreeKey key) const override;
    bool valid(TreeKey key) const override;
    bool lazy(TreeKey key) const override;
    void loaded(TreeKey key) override;
    // The node's own check state (TreeNode.checked), set when its row's check box is toggled.
    // False: the node has no check box (nothing changed).
    bool setNodeChecked(TreeKey key, bool checked);

    // #441: the root's pin, for the owner of this model (a TreeView's wrapper).
    int traverseRoot(visitproc visit, void* arg) const;
    void clearRoot();

private:
    friend class TreeNode;
    void dropRoot();                        // the root moved elsewhere (no Python code runs)
    TreeKey remember(const std::shared_ptr<TreeNode>& n);

    void prune() const;                     // drop entries for nodes gone or out of the tree

    std::shared_ptr<TreeNode> root_;
    bool show_root_ = false;
    uint64_t own_generation_ = 0;           // setRoot / dropRoot / setShowRoot
    // Keys handed out -> nodes. Weak, and pruned (remember(): when it has doubled since the last
    // prune) of nodes that died or left the tree, so it stays O(nodes in the tree) and a weak
    // entry never keeps a discarded node's allocation (make_shared) alive for long.
    mutable std::unordered_map<TreeKey, std::weak_ptr<TreeNode>> nodes_;
    mutable size_t pruned_size_ = 0;
public:
    size_t entryCount() const { return nodes_.size(); }   // tests (the test hooks)
};

}  // namespace mcrf

// =============================================================================================
// Python
// =============================================================================================

typedef struct {
    PyObject_HEAD
    std::shared_ptr<mcrf::TreeNode> data;
    PyObject* weakreflist;
} PyTreeNodeObject;

// node.children: a list-like view onto one node's children (a value type: a new view per access,
// always showing the node's current children). It holds the node's WRAPPER, not the node: a
// Python reference the GC can follow (node.data = node.children is a cycle it collects), and no
// second C++ owner that would stop the wrapper from reporting what the node holds (#441).
typedef struct {
    PyObject_HEAD
    PyObject* owner;   // a PyTreeNodeObject (strong)
} PyTreeNodeChildrenObject;

namespace mcrf {
namespace treenode_py {
    // The live wrapper, or a new registered one (pinned when the node has an owner). New
    // reference; None for nullptr.
    PyObject* pyobject_for(const std::shared_ptr<TreeNode>& node);
    // The node of a TreeNode argument, or nullptr with a TypeError set.
    std::shared_ptr<TreeNode> from_arg(PyObject* obj, const char* what);
    int init(PyTreeNodeObject* self, PyObject* args, PyObject* kwds);
    PyObject* repr(PyTreeNodeObject* self);
    int traverse(PyObject* self, visitproc visit, void* arg);
    int clear(PyObject* self);
    void dealloc(PyObject* self);
    extern PyGetSetDef getsetters[];
    extern PyMethodDef methods[];

    void children_dealloc(PyObject* self);
    int children_traverse(PyObject* self, visitproc visit, void* arg);
    extern PySequenceMethods children_as_sequence;
    extern PyMappingMethods children_as_mapping;
    extern PyMethodDef children_methods[];
    PyObject* children_repr(PyObject* self);
}  // namespace treenode_py
}  // namespace mcrf

namespace mcrfpydef {
    inline PyTypeObject PyTreeNodeType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.TreeNode",
        .tp_basicsize = sizeof(PyTreeNodeObject),
        .tp_itemsize = 0,
        .tp_dealloc = mcrf::treenode_py::dealloc,
        .tp_repr = (reprfunc)mcrf::treenode_py::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "TreeNode(text: str = '', detail: str = '', icon: str = '', children=(), checked: bool | None = None, "
            "color: Color | None = None, bold: bool = False, lazy: bool = False, data: Any = None)\n\n"
            "A node of a tree that a TreeView shows (EXPERIMENTAL, #730; guide: docs/widgets.md). Not a drawable. A node has at\n"
            "most one parent: appending it somewhere moves it. Changing a node repaints the views that\n"
            "show it.\n\n"
            "Args:\n"
            "    text (str): The row's label (one line).\n"
            "    detail (str): Drawn muted after the label.\n"
            "    icon (str): One character drawn before the label, or ''.\n"
            "    children (iterable of TreeNode): The children, in order (each moves here).\n"
            "    checked (bool | None): A check box, ticked or not; None: no check box.\n"
            "    color (Color | None): The label's colour; None: the theme's text colour.\n"
            "    bold (bool): Draw the label in bold.\n"
            "    lazy (bool): Show an expander before the node has children; the first expansion calls\n"
            "        the view's on_expand(node), which may fill node.children.\n"
            "    data (Any): Any object, for your own use.\n"
        ),
        .tp_traverse = mcrf::treenode_py::traverse,
        .tp_clear = mcrf::treenode_py::clear,
        .tp_weaklistoffset = offsetof(PyTreeNodeObject, weakreflist),
        .tp_methods = mcrf::treenode_py::methods,
        .tp_getset = mcrf::treenode_py::getsetters,
        .tp_init = (initproc)mcrf::treenode_py::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            auto* self = (PyTreeNodeObject*)type->tp_alloc(type, 0);
            if (self) {
                new (&self->data) std::shared_ptr<mcrf::TreeNode>(std::make_shared<mcrf::TreeNode>());
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };

    inline PyTypeObject PyTreeNodeChildrenType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.TreeNodeChildren",
        .tp_basicsize = sizeof(PyTreeNodeChildrenObject),
        .tp_itemsize = 0,
        .tp_dealloc = mcrf::treenode_py::children_dealloc,
        .tp_repr = mcrf::treenode_py::children_repr,
        .tp_as_sequence = &mcrf::treenode_py::children_as_sequence,
        .tp_as_mapping = &mcrf::treenode_py::children_as_mapping,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "A TreeNode's children (node.children): a list-like view. Supports len(), indexing\n"
            "(negative too), iteration, `in`, append(), extend(), insert(), remove(), pop(), clear(),\n"
            "index(), item assignment and deletion. Adding a node moves it from its old parent.\n"
        ),
        // No tp_clear: the view only holds its node's wrapper, and the wrapper's tp_clear breaks
        // a cycle through the node's data.
        .tp_traverse = mcrf::treenode_py::children_traverse,
        .tp_methods = mcrf::treenode_py::children_methods,
    };
}
