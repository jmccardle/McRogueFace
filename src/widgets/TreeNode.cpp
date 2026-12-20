#include "widgets/TreeNode.h"
#include "McRFPy_Doc.h"
#include "PyColor.h"
#include "widgets/WidgetCommon.h"
#include <algorithm>
#include <atomic>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace mcrf {

namespace {
std::atomic<uint64_t> g_next_key{1};
std::atomic<uint64_t> g_generation{1};

// Keep a node's wrapper alive across a move: releasing the old owner's pin before the new one
// takes it would otherwise free a wrapper only the pin held (and lose a subclass's identity).
PyRef keepWrapper(const TreeNode& n)
{
    if (n.serial_number == 0 || !python_alive()) return PyRef(nullptr);
    return PyRef(live_wrapper(n.serial_number));
}
}  // namespace

TreeNode::TreeNode() : key_(g_next_key.fetch_add(1)) {}

TreeNode::~TreeNode()
{
    // The children's pins would otherwise keep a child and its wrapper alive in a cycle that
    // nothing reports (the pin is only reported by the owner, and the owner is gone).
    for (auto& c : children_) {
        if (!c) continue;
        c->parent_.reset();
        c->py_identity.release();
    }
    if (data_) {
        PyObject* tmp = data_;
        data_ = nullptr;
        if (python_alive()) Py_DECREF(tmp);
    }
    if (serial_number) unregister_wrapper(serial_number);
}

void TreeNode::setData(PyObject* obj)
{
    PyObject* old = data_;
    data_ = (obj && obj != Py_None) ? Py_NewRef(obj) : nullptr;
    Py_XDECREF(old);
}

uint64_t TreeNode::nextGeneration() { return g_generation.fetch_add(1) + 1; }

void TreeNode::touch()
{
    TreeNode* top = this;
    std::shared_ptr<TreeNode> up;
    while ((up = top->parent_.lock())) top = up.get();
    top->tree_generation_ = nextGeneration();
}

bool TreeNode::isAncestorOf(const TreeNode& n) const
{
    for (auto p = n.parent(); p; p = p->parent())
        if (p.get() == this) return true;
    return false;
}

int TreeNode::indexOf(const TreeNode& child) const
{
    for (size_t i = 0; i < children_.size(); ++i)
        if (children_[i].get() == &child) return static_cast<int>(i);
    return -1;
}

bool TreeNode::canLink(const TreeNode& parent, const TreeNode& child)
{
    return &parent != &child && !child.isAncestorOf(parent);
}

void TreeNode::syncIdentityPin()
{
    py_identity.sync(hasOwner(), serial_number);
}

void TreeNode::detachChild(size_t index)
{
    std::shared_ptr<TreeNode> child = children_[index];   // alive until the pin is released
    children_.erase(children_.begin() + static_cast<long>(index));
    child->parent_.reset();
    touch();   // this node's tree changed (the child is a tree of its own now)
    child->syncIdentityPin();
}

void TreeNode::removeChildAt(size_t index)
{
    if (index >= children_.size()) throw std::out_of_range("TreeNode child index out of range");
    detachChild(index);
}

void TreeNode::removeFromParent()
{
    if (auto p = parent_.lock()) {
        const int i = p->indexOf(*this);
        if (i >= 0) p->detachChild(static_cast<size_t>(i));
        else parent_.reset();   // never: link() keeps both sides together
    } else if (root_of_) {
        root_of_->dropRoot();
    }
}

void TreeNode::link(const std::shared_ptr<TreeNode>& parent, size_t index, const std::shared_ptr<TreeNode>& child)
{
    if (!parent || !child) throw std::logic_error("TreeNode::link: null node");
    if (!canLink(*parent, *child)) throw std::logic_error("a TreeNode cannot be added under itself or its own descendant");
    PyRef keep = keepWrapper(*child);
    if (child->parent_.lock() == parent) {   // a move inside the same children list
        auto& v = parent->children_;
        const int old = parent->indexOf(*child);
        v.erase(v.begin() + old);
        index = std::min(index, v.size());
        v.insert(v.begin() + static_cast<long>(index), child);
        parent->touch();
        return;
    }
    child->removeFromParent();
    auto& v = parent->children_;
    index = std::min(index, v.size());
    v.insert(v.begin() + static_cast<long>(index), child);
    child->parent_ = parent;
    parent->touch();
    child->syncIdentityPin();
}

void TreeNode::replaceChildren(const std::shared_ptr<TreeNode>& parent, const std::vector<std::shared_ptr<TreeNode>>& list)
{
    std::unordered_set<const TreeNode*> seen;
    for (const auto& c : list) {
        if (!c) throw std::logic_error("TreeNode::replaceChildren: null node");
        if (!canLink(*parent, *c)) throw std::logic_error("a TreeNode cannot be added under itself or its own descendant");
        if (!seen.insert(c.get()).second) throw std::logic_error("the same TreeNode is named twice");
    }
    std::vector<PyRef> keep;
    for (const auto& c : list) keep.push_back(keepWrapper(*c));
    // Out of their old places first (nodes already here stay where they are for now).
    for (const auto& c : list)
        if (c->parent_.lock() != parent) c->removeFromParent();
    std::vector<std::shared_ptr<TreeNode>> old = std::move(parent->children_);
    parent->children_ = list;
    for (const auto& c : list) c->parent_ = parent;
    for (const auto& c : old)
        if (!seen.count(c.get())) c->parent_.reset();
    parent->touch();
    for (const auto& c : list) c->syncIdentityPin();
    for (const auto& c : old)
        if (!seen.count(c.get())) c->syncIdentityPin();
}

int TreeNode::traverseOwned(visitproc visit, void* arg)
{
    Py_VISIT(data_);
    for (const auto& c : children_) {
        if (!c) continue;
        if (c->py_identity.pinned()) MCRF_VISIT(c->py_identity.visit(visit, arg));
        else if (c.use_count() == 1) MCRF_VISIT(c->traverseOwned(visit, arg));
    }
    return 0;
}

void TreeNode::clearOwned()
{
    // Decide first, act second: a released wrapper can run Python that edits this node.
    std::vector<std::shared_ptr<TreeNode>> unpin, descend;
    for (const auto& c : children_) {
        if (!c) continue;
        if (c->py_identity.pinned()) unpin.push_back(c);
        else if (c.use_count() == 1) descend.push_back(c);
    }
    PyObject* d = data_;
    data_ = nullptr;
    Py_XDECREF(d);
    for (auto& c : descend) c->clearOwned();
    for (auto& c : unpin) c->py_identity.release();
}

// =============================================================================================
// NodeTreeModel
// =============================================================================================

NodeTreeModel::~NodeTreeModel()
{
    if (root_) {
        root_->root_of_ = nullptr;
        root_->py_identity.release();
    }
}

void NodeTreeModel::setRoot(const std::shared_ptr<TreeNode>& node)
{
    if (node == root_) return;
    PyRef keep = node ? keepWrapper(*node) : PyRef(nullptr);
    if (node) node->removeFromParent();
    if (root_) dropRoot();
    if (node) {
        root_ = node;
        node->root_of_ = this;
        own_generation_ = TreeNode::nextGeneration();
        node->syncIdentityPin();
    }
}

void NodeTreeModel::dropRoot()
{
    std::shared_ptr<TreeNode> old = std::move(root_);
    root_.reset();
    if (!old) return;
    old->root_of_ = nullptr;
    own_generation_ = TreeNode::nextGeneration();
    old->syncIdentityPin();
}

void NodeTreeModel::setShowRoot(bool on)
{
    if (on == show_root_) return;
    show_root_ = on;
    own_generation_ = TreeNode::nextGeneration();
}

bool NodeTreeModel::contains(const TreeNode& n) const
{
    const TreeNode* p = &n;
    std::shared_ptr<TreeNode> up;
    while ((up = p->parent())) p = up.get();
    return p->root_of_ == this;
}

uint64_t NodeTreeModel::generation() const
{
    return std::max(own_generation_, root_ ? root_->treeGeneration() : 0);
}

void NodeTreeModel::prune() const
{
    for (auto it = nodes_.begin(); it != nodes_.end();) {
        auto n = it->second.lock();
        if (n && contains(*n)) ++it;
        else it = nodes_.erase(it);
    }
    pruned_size_ = nodes_.size();
}

TreeKey NodeTreeModel::remember(const std::shared_ptr<TreeNode>& n)
{
    nodes_[n->key()] = n;
    if (nodes_.size() > 2 * pruned_size_ + 64) prune();   // amortized O(1) per entry
    return n->key();
}

TreeKey NodeTreeModel::keyOf(const std::shared_ptr<TreeNode>& n)
{
    if (!n || !contains(*n)) return 0;
    if (n == root_ && !show_root_) return 0;
    return remember(n);
}

std::shared_ptr<TreeNode> NodeTreeModel::node(TreeKey key) const
{
    if (key == 0) return nullptr;
    auto it = nodes_.find(key);
    if (it == nodes_.end()) return nullptr;
    auto n = it->second.lock();
    if (!n) {
        nodes_.erase(it);
        return nullptr;
    }
    return n;
}

bool NodeTreeModel::valid(TreeKey key) const
{
    if (key == 0) return true;
    auto n = node(key);
    if (!n || !contains(*n)) return false;
    return show_root_ || n != root_;
}

bool NodeTreeModel::hasChildren(TreeKey key) const
{
    if (key == 0) return root_ && (show_root_ || !root_->children().empty());
    auto n = node(key);
    return n && !n->children().empty();
}

void NodeTreeModel::children(TreeKey key, std::vector<TreeKey>& out)
{
    out.clear();
    std::shared_ptr<TreeNode> n;
    if (key == 0) {
        if (!root_) return;
        if (show_root_) {
            out.push_back(remember(root_));
            return;
        }
        n = root_;
    } else {
        n = node(key);
        if (!n) return;
    }
    out.reserve(n->children().size());
    for (const auto& c : n->children()) out.push_back(remember(c));
}

TreeKey NodeTreeModel::parent(TreeKey key) const
{
    auto n = node(key);
    if (!n) return 0;
    auto p = n->parent();
    if (!p || (p == root_ && !show_root_)) return 0;
    return const_cast<NodeTreeModel*>(this)->remember(p);   // the caller may ask about it next
}

TreeRow NodeTreeModel::row(TreeKey key)
{
    TreeRow r;
    auto n = node(key);
    if (!n) return r;
    r.label = n->text;
    r.detail = n->detail;
    r.icon = n->icon;
    r.checked = n->checked;
    r.color = n->color;
    r.emphasized = n->bold;
    r.backing = Backing::None;
    return r;
}

bool NodeTreeModel::lazy(TreeKey key) const
{
    auto n = node(key);
    return n && n->lazy;
}

void NodeTreeModel::loaded(TreeKey key)
{
    auto n = node(key);
    if (n && n->lazy) {
        n->lazy = false;
        n->touch();
    }
}

bool NodeTreeModel::setNodeChecked(TreeKey key, bool checked)
{
    auto n = node(key);
    if (!n || !n->checked) return false;
    if (*n->checked != checked) {
        n->checked = checked;
        n->touch();
    }
    return true;
}

int NodeTreeModel::traverseRoot(visitproc visit, void* arg) const
{
    if (!root_) return 0;
    if (root_->py_identity.pinned()) return root_->py_identity.visit(visit, arg);
    if (root_.use_count() == 1) return root_->traverseOwned(visit, arg);
    return 0;
}

void NodeTreeModel::clearRoot()
{
    if (!root_) return;
    if (root_->py_identity.pinned()) root_->py_identity.release();
    else if (root_.use_count() == 1) root_->clearOwned();
}

// =============================================================================================
// Python
// =============================================================================================

namespace treenode_py {

namespace W = mcrf::widgets;

PyObject* pyobject_for(const std::shared_ptr<TreeNode>& node)
{
    if (!node) Py_RETURN_NONE;
    PyObject* obj = cached_wrapper<PyTreeNodeObject>(node->serial_number, &mcrfpydef::PyTreeNodeType,
        [&](PyTreeNodeObject* o) {
            new (&o->data) std::shared_ptr<TreeNode>(node);
            o->weakreflist = nullptr;
        });
    if (obj) node->syncIdentityPin();   // the converter pins the wrapper it makes (#443)
    return obj;
}

std::shared_ptr<TreeNode> from_arg(PyObject* obj, const char* what)
{
    if (!PyObject_TypeCheck(obj, &mcrfpydef::PyTreeNodeType)) {
        PyErr_Format(PyExc_TypeError, "%s must be a TreeNode, not %.200s", what, Py_TYPE(obj)->tp_name);
        return nullptr;
    }
    auto& d = ((PyTreeNodeObject*)obj)->data;
    if (!d) PyErr_SetString(PyExc_RuntimeError, "TreeNode is not initialized");
    return d;
}

namespace {

TreeNode* self_node(PyObject* self)
{
    auto& d = ((PyTreeNodeObject*)self)->data;
    if (!d) PyErr_SetString(PyExc_RuntimeError, "TreeNode is not initialized");
    return d.get();
}

bool icon_from(PyObject* value, std::string& out)
{
    std::string s;
    if (!W::pyLabel(value, s, "icon")) return false;
    if (W::decode(s).size() > 1) {
        PyErr_SetString(PyExc_ValueError, "icon is one character or ''");
        return false;
    }
    out = std::move(s);
    return true;
}

bool checked_from(PyObject* value, std::optional<bool>& out)
{
    if (value == Py_None) {
        out.reset();
        return true;
    }
    bool b;
    if (!W::pyBool(value, b, "checked")) return false;
    out = b;
    return true;
}

bool color_from(PyObject* value, std::optional<mcrf::Color>& out)
{
    if (value == Py_None) {
        out.reset();
        return true;
    }
    mcrf::Color c;
    if (!PyColor::to_color(value, c)) return false;
    out = c;
    return true;
}

// Every item a TreeNode, before anything changes.
bool node_list(PyObject* iterable, std::vector<std::shared_ptr<TreeNode>>& out, const char* what)
{
    PyRef seq(PySequence_Fast(iterable, "children must be an iterable of TreeNode"));
    if (!seq) return false;
    const Py_ssize_t n = PySequence_Fast_GET_SIZE(seq.get());
    out.reserve(static_cast<size_t>(n));
    for (Py_ssize_t i = 0; i < n; ++i) {
        auto c = from_arg(PySequence_Fast_GET_ITEM(seq.get(), i), what);
        if (!c) return false;
        out.push_back(std::move(c));
    }
    return true;
}

bool commit_children(const std::shared_ptr<TreeNode>& parent, const std::vector<std::shared_ptr<TreeNode>>& list)
{
    try {
        TreeNode::replaceChildren(parent, list);
    } catch (const std::logic_error& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return false;
    }
    return true;
}

PyObject* children_view(PyObject* node_wrapper)
{
    auto* v = PyObject_GC_New(PyTreeNodeChildrenObject, &mcrfpydef::PyTreeNodeChildrenType);
    if (!v) return nullptr;
    v->owner = Py_NewRef(node_wrapper);
    PyObject_GC_Track((PyObject*)v);
    return (PyObject*)v;
}

// ---- getters / setters ----------------------------------------------------------------------

#define NODE_OR_FAIL(ret) TreeNode* n = self_node(self); if (!n) return ret

PyObject* get_text(PyObject* self, void*) { NODE_OR_FAIL(nullptr); return W::pyStr(n->text); }
int set_text(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "text") || !W::pyLabel(v, n->text, "text")) return -1;
    n->touch();
    return 0;
}
PyObject* get_detail(PyObject* self, void*) { NODE_OR_FAIL(nullptr); return W::pyStr(n->detail); }
int set_detail(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "detail") || !W::pyLabel(v, n->detail, "detail")) return -1;
    n->touch();
    return 0;
}
PyObject* get_icon(PyObject* self, void*) { NODE_OR_FAIL(nullptr); return W::pyStr(n->icon); }
int set_icon(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "icon") || !icon_from(v, n->icon)) return -1;
    n->touch();
    return 0;
}
PyObject* get_checked(PyObject* self, void*)
{
    NODE_OR_FAIL(nullptr);
    if (!n->checked) Py_RETURN_NONE;
    return PyBool_FromLong(*n->checked);
}
int set_checked(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "checked") || !checked_from(v, n->checked)) return -1;
    n->touch();
    return 0;
}
PyObject* get_color(PyObject* self, void*)
{
    NODE_OR_FAIL(nullptr);
    if (!n->color) Py_RETURN_NONE;
    return PyColor(*n->color).pyObject();
}
int set_color(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "color") || !color_from(v, n->color)) return -1;
    n->touch();
    return 0;
}
PyObject* get_bold(PyObject* self, void*) { NODE_OR_FAIL(nullptr); return PyBool_FromLong(n->bold); }
int set_bold(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "bold") || !W::pyBool(v, n->bold, "bold")) return -1;
    n->touch();
    return 0;
}
PyObject* get_lazy(PyObject* self, void*) { NODE_OR_FAIL(nullptr); return PyBool_FromLong(n->lazy); }
int set_lazy(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "lazy") || !W::pyBool(v, n->lazy, "lazy")) return -1;
    n->touch();
    return 0;
}
PyObject* get_data(PyObject* self, void*)
{
    NODE_OR_FAIL(nullptr);
    return Py_NewRef(n->data() ? n->data() : Py_None);
}
int set_data(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "data")) return -1;
    n->setData(v);
    return 0;
}
PyObject* get_parent(PyObject* self, void*)
{
    NODE_OR_FAIL(nullptr);
    return pyobject_for(n->parent());
}
PyObject* get_children(PyObject* self, void*)
{
    NODE_OR_FAIL(nullptr);
    return children_view(self);
}
int set_children(PyObject* self, PyObject* v, void*)
{
    NODE_OR_FAIL(-1);
    if (W::refuseDelete(v, "children")) return -1;
    std::vector<std::shared_ptr<TreeNode>> list;
    if (!node_list(v, list, "children item")) return -1;
    return commit_children(((PyTreeNodeObject*)self)->data, list) ? 0 : -1;
}

PyObject* py_detach(PyObject* self, PyObject*)
{
    NODE_OR_FAIL(nullptr);
    n->removeFromParent();
    Py_RETURN_NONE;
}

}  // namespace

PyGetSetDef getsetters[] = {
    {"text", get_text, set_text, MCRF_PROPERTY(text, "The row's label (str, one line)."), nullptr},
    {"detail", get_detail, set_detail, MCRF_PROPERTY(detail, "Text drawn muted after the label (str, one line)."), nullptr},
    {"icon", get_icon, set_icon, MCRF_PROPERTY(icon, "One character drawn before the label, or '' (str)."), nullptr},
    {"checked", get_checked, set_checked,
     MCRF_PROPERTY(checked, "The check box (bool | None): ticked or not; None: the row has no check box."), nullptr},
    {"color", get_color, set_color,
     MCRF_PROPERTY(color, "The label's colour (Color | None); None: the theme's text colour."), nullptr},
    {"bold", get_bold, set_bold, MCRF_PROPERTY(bold, "Draw the label in bold (bool)."), nullptr},
    {"lazy", get_lazy, set_lazy,
     MCRF_PROPERTY(lazy, "Show an expander before the node has children (bool); the first expansion calls the "
                         "view's on_expand(node)."),
     nullptr},
    {"data", get_data, set_data, MCRF_PROPERTY(data, "Any object, for your own use (Any). Default None."), nullptr},
    {"parent", get_parent, nullptr, MCRF_PROPERTY(parent, "The parent node (TreeNode | None, read-only)."), nullptr},
    {"children", get_children, set_children,
     MCRF_PROPERTY(children, "The children (TreeNodeChildren, list-like). Assigning a list replaces them at once; "
                             "each node moves here from its old parent."),
     nullptr},
    {NULL}
};

PyMethodDef methods[] = {
    {"detach", (PyCFunction)py_detach, METH_NOARGS,
     MCRF_METHOD(TreeNode, detach,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove the node from its parent (or from the TreeView it is the root of).")
     )},
    {NULL}
};

int init(PyTreeNodeObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"text", "detail", "icon", "children", "checked", "color", "bold", "lazy", "data", nullptr};
    PyObject *text = nullptr, *detail = nullptr, *icon = nullptr, *children = nullptr, *checked = nullptr,
             *color = nullptr, *bold = nullptr, *lazy = nullptr, *data = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOO", const_cast<char**>(kwlist), &text, &detail, &icon,
                                     &children, &checked, &color, &bold, &lazy, &data))
        return -1;
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "TreeNode is not initialized");
        return -1;
    }
    TreeNode& n = *self->data;
    // Parse everything first; change the node only when all of it is valid.
    std::string t, d, ic;
    std::optional<bool> ch;
    std::optional<mcrf::Color> col;
    bool b = false, lz = false;
    std::vector<std::shared_ptr<TreeNode>> list;
    if (text && !W::pyLabel(text, t, "text")) return -1;
    if (detail && !W::pyLabel(detail, d, "detail")) return -1;
    if (icon && !icon_from(icon, ic)) return -1;
    if (checked && !checked_from(checked, ch)) return -1;
    if (color && !color_from(color, col)) return -1;
    if (bold && !W::pyBool(bold, b, "bold")) return -1;
    if (lazy && !W::pyBool(lazy, lz, "lazy")) return -1;
    if (children && !node_list(children, list, "children item")) return -1;
    if (register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    if (!commit_children(self->data, list)) return -1;
    n.text = std::move(t);
    n.detail = std::move(d);
    n.icon = std::move(ic);
    n.checked = ch;
    n.color = col;
    n.bold = b;
    n.lazy = lz;
    n.setData(data);
    n.touch();
    n.syncIdentityPin();
    return 0;
}

PyObject* repr(PyTreeNodeObject* self)
{
    std::ostringstream ss;
    if (!self->data) ss << "<TreeNode (invalid internal object)>";
    else ss << "<TreeNode '" << self->data->text << "' " << self->data->children().size() << " children>";
    const std::string s = ss.str();
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

int traverse(PyObject* self, visitproc visit, void* arg)
{
    auto& d = ((PyTreeNodeObject*)self)->data;
    if (!d || !owns_exclusively(d.use_count(), d->py_identity.holds(self) ? 1 : 0)) return 0;
    return d->traverseOwned(visit, arg);
}

int clear(PyObject* self)
{
    auto& d = ((PyTreeNodeObject*)self)->data;
    if (d && owns_exclusively(d.use_count(), d->py_identity.holds(self) ? 1 : 0)) d->clearOwned();
    return 0;
}

void dealloc(PyObject* self)
{
    auto* o = (PyTreeNodeObject*)self;
    PyObject_GC_UnTrack(self);
    if (o->weakreflist) PyObject_ClearWeakRefs(self);
    o->data.~shared_ptr<TreeNode>();
    Py_TYPE(self)->tp_free(self);
}

// =============================================================================================
// node.children
// =============================================================================================

namespace {

const std::shared_ptr<TreeNode>& owner_ptr(PyObject* self)
{
    return ((PyTreeNodeObject*)((PyTreeNodeChildrenObject*)self)->owner)->data;
}
TreeNode* owner_of(PyObject* self) { return owner_ptr(self).get(); }

bool norm_index(PyObject* self, Py_ssize_t& i, bool for_insert)
{
    const Py_ssize_t n = static_cast<Py_ssize_t>(owner_of(self)->children().size());
    if (for_insert) {
        if (i < 0) i = std::max<Py_ssize_t>(0, i + n);
        i = std::min(i, n);
        return true;
    }
    if (i < 0) i += n;
    if (i < 0 || i >= n) {
        PyErr_SetString(PyExc_IndexError, "TreeNode child index out of range");
        return false;
    }
    return true;
}

bool link_py(PyObject* self, Py_ssize_t index, PyObject* item)
{
    auto child = from_arg(item, "child");
    if (!child) return false;
    try {
        TreeNode::link(owner_ptr(self), static_cast<size_t>(index), child);
    } catch (const std::logic_error& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return false;
    }
    return true;
}

Py_ssize_t ch_len(PyObject* self) { return static_cast<Py_ssize_t>(owner_of(self)->children().size()); }

PyObject* ch_item(PyObject* self, Py_ssize_t i)
{
    if (!norm_index(self, i, false)) return nullptr;
    return pyobject_for(owner_of(self)->children()[static_cast<size_t>(i)]);
}

int ch_contains(PyObject* self, PyObject* item)
{
    if (!PyObject_TypeCheck(item, &mcrfpydef::PyTreeNodeType)) return 0;
    auto& d = ((PyTreeNodeObject*)item)->data;
    return d && d->parent().get() == owner_of(self) ? 1 : 0;
}

PyObject* ch_subscript(PyObject* self, PyObject* key)
{
    if (PySlice_Check(key)) {
        Py_ssize_t start, stop, step;
        if (PySlice_Unpack(key, &start, &stop, &step) < 0) return nullptr;
        const auto& v = owner_of(self)->children();
        const Py_ssize_t len = PySlice_AdjustIndices(static_cast<Py_ssize_t>(v.size()), &start, &stop, step);
        PyRef out(PyList_New(len));
        if (!out) return nullptr;
        for (Py_ssize_t k = 0, i = start; k < len; ++k, i += step) {
            PyObject* w = pyobject_for(v[static_cast<size_t>(i)]);
            if (!w) return nullptr;
            PyList_SET_ITEM(out.get(), k, w);
        }
        return out.release();
    }
    Py_ssize_t i = PyNumber_AsSsize_t(key, PyExc_IndexError);
    if (i == -1 && PyErr_Occurred()) return nullptr;
    return ch_item(self, i);
}

int ch_ass_subscript(PyObject* self, PyObject* key, PyObject* value)
{
    if (PySlice_Check(key)) {
        PyErr_SetString(PyExc_TypeError, "TreeNode children do not support slice assignment; assign node.children");
        return -1;
    }
    Py_ssize_t i = PyNumber_AsSsize_t(key, PyExc_IndexError);
    if (i == -1 && PyErr_Occurred()) return -1;
    if (!norm_index(self, i, false)) return -1;
    TreeNode* owner = owner_of(self);
    if (!value) {
        owner->removeChildAt(static_cast<size_t>(i));
        return 0;
    }
    auto child = from_arg(value, "child");
    if (!child) return -1;
    if (child == owner->children()[static_cast<size_t>(i)]) return 0;
    // Replace in one commit (the new node leaves its old slot, the old one is detached).
    std::vector<std::shared_ptr<TreeNode>> list;
    for (const auto& c : owner->children())
        if (c != child) list.push_back(c);
    const auto& old = owner->children()[static_cast<size_t>(i)];
    auto at = std::find(list.begin(), list.end(), old);
    *at = child;
    return commit_children(owner_ptr(self), list) ? 0 : -1;
}

PyObject* ch_append(PyObject* self, PyObject* item)
{
    if (!link_py(self, ch_len(self), item)) return nullptr;
    Py_RETURN_NONE;
}

PyObject* ch_extend(PyObject* self, PyObject* iterable)
{
    std::vector<std::shared_ptr<TreeNode>> add;
    if (!node_list(iterable, add, "child")) return nullptr;
    std::vector<std::shared_ptr<TreeNode>> list;
    std::unordered_set<const TreeNode*> adding;
    for (auto& c : add) adding.insert(c.get());
    for (const auto& c : owner_of(self)->children())
        if (!adding.count(c.get())) list.push_back(c);
    list.insert(list.end(), add.begin(), add.end());
    if (!commit_children(owner_ptr(self), list)) return nullptr;
    Py_RETURN_NONE;
}

PyObject* ch_insert(PyObject* self, PyObject* args)
{
    Py_ssize_t i;
    PyObject* item;
    if (!PyArg_ParseTuple(args, "nO:insert", &i, &item)) return nullptr;
    norm_index(self, i, true);
    if (!link_py(self, i, item)) return nullptr;
    Py_RETURN_NONE;
}

PyObject* ch_index(PyObject* self, PyObject* item)
{
    if (PyObject_TypeCheck(item, &mcrfpydef::PyTreeNodeType) && ((PyTreeNodeObject*)item)->data) {
        const int i = owner_of(self)->indexOf(*((PyTreeNodeObject*)item)->data);
        if (i >= 0) return PyLong_FromLong(i);
    }
    PyErr_SetString(PyExc_ValueError, "TreeNode is not a child of this node");
    return nullptr;
}

PyObject* ch_remove(PyObject* self, PyObject* item)
{
    PyRef idx(ch_index(self, item));
    if (!idx) return nullptr;
    owner_of(self)->removeChildAt(PyLong_AsSize_t(idx.get()));
    Py_RETURN_NONE;
}

PyObject* ch_pop(PyObject* self, PyObject* args)
{
    Py_ssize_t i = -1;
    if (!PyArg_ParseTuple(args, "|n:pop", &i)) return nullptr;
    if (!norm_index(self, i, false)) return nullptr;
    auto child = owner_of(self)->children()[static_cast<size_t>(i)];
    PyRef w(pyobject_for(child));   // the wrapper first, so detaching it does not free it
    if (!w) return nullptr;
    owner_of(self)->removeChildAt(static_cast<size_t>(i));
    return w.release();
}

PyObject* ch_clear(PyObject* self, PyObject*)
{
    if (!commit_children(owner_ptr(self), {})) return nullptr;
    Py_RETURN_NONE;
}

}  // namespace

PySequenceMethods children_as_sequence = {
    .sq_length = ch_len,
    .sq_item = ch_item,
    .sq_contains = ch_contains,
};

PyMappingMethods children_as_mapping = {
    .mp_length = ch_len,
    .mp_subscript = ch_subscript,
    .mp_ass_subscript = ch_ass_subscript,
};

PyMethodDef children_methods[] = {
    {"append", (PyCFunction)ch_append, METH_O,
     MCRF_METHOD(TreeNodeChildren, append, MCRF_SIG("(node: TreeNode)", "None"),
         MCRF_DESC("Add a node at the end, moving it from its old parent (or its old place here)."),
         MCRF_RAISES("ValueError", "The node is the owner or one of its ancestors"))},
    {"extend", (PyCFunction)ch_extend, METH_O,
     MCRF_METHOD(TreeNodeChildren, extend, MCRF_SIG("(nodes: Iterable[TreeNode])", "None"),
         MCRF_DESC("Add nodes at the end, in one change."),
         MCRF_RAISES("ValueError", "A cycle, or a node named twice"))},
    {"insert", (PyCFunction)ch_insert, METH_VARARGS,
     MCRF_METHOD(TreeNodeChildren, insert, MCRF_SIG("(index: int, node: TreeNode)", "None"),
         MCRF_DESC("Insert a node before index (as list.insert), moving it from its old place."))},
    {"index", (PyCFunction)ch_index, METH_O,
     MCRF_METHOD(TreeNodeChildren, index, MCRF_SIG("(node: TreeNode)", "int"),
         MCRF_DESC("The node's position."), MCRF_RAISES("ValueError", "Not a child"))},
    {"remove", (PyCFunction)ch_remove, METH_O,
     MCRF_METHOD(TreeNodeChildren, remove, MCRF_SIG("(node: TreeNode)", "None"),
         MCRF_DESC("Remove a child."), MCRF_RAISES("ValueError", "Not a child"))},
    {"pop", (PyCFunction)ch_pop, METH_VARARGS,
     MCRF_METHOD(TreeNodeChildren, pop, MCRF_SIG("(index: int = -1)", "TreeNode"),
         MCRF_DESC("Remove and return the child at index."), MCRF_RAISES("IndexError", "Out of range"))},
    {"clear", (PyCFunction)ch_clear, METH_NOARGS,
     MCRF_METHOD(TreeNodeChildren, clear, MCRF_SIG("()", "None"), MCRF_DESC("Remove every child."))},
    {NULL}
};

PyObject* children_repr(PyObject* self)
{
    return PyUnicode_FromFormat("<TreeNodeChildren of '%s': %zd nodes>", owner_of(self)->text.c_str(), ch_len(self));
}

int children_traverse(PyObject* self, visitproc visit, void* arg)
{
    Py_VISIT(((PyTreeNodeChildrenObject*)self)->owner);
    return 0;
}

void children_dealloc(PyObject* self)
{
    PyObject_GC_UnTrack(self);
    Py_CLEAR(((PyTreeNodeChildrenObject*)self)->owner);
    Py_TYPE(self)->tp_free(self);
}

}  // namespace treenode_py
}  // namespace mcrf
