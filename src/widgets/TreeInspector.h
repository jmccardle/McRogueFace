#pragma once
// #730 (plan-730 §1.6, §11 D5): inspecting and acting on the items of a tree, for the native
// scene explorer. Separate from mcrf::TreeModel (TreeModel.h), which only describes the tree a
// TreeView draws: TreeView never includes or calls this. The explorer holds an inspector next to
// the model it shows (SceneTreeModel is both) and wires the view's hooks to it, e.g. the check
// box (UITreeView::check_hook -> setChecked).
#include "widgets/TreeModel.h"
#include <string>
#include <vector>

namespace mcrf {

struct PropertyInfo {
    std::string name, type, value;
    bool writable = false;
};

class TreeInspector {
public:
    virtual ~TreeInspector() = default;

    // On demand only (a selection, an explicit refresh, a detail pane), never per frame: it may
    // run user code (a repr).
    virtual std::string describe(TreeKey key) = 0;
    virtual void properties(TreeKey key, std::vector<PropertyInfo>& out) { (void)key; (void)out; }
    virtual bool setProperty(TreeKey key, const std::string& name, const std::string& value, std::string& error)
    {
        (void)key; (void)name; (void)value;
        error = "read-only";
        return false;
    }
    // The action behind an item's check box (the explorer: `visible`). False: it has none.
    virtual bool setChecked(TreeKey key, bool checked) { (void)key; (void)checked; return false; }
};

}  // namespace mcrf
