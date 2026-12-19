#pragma once
// #730 (plan-730 §1.6, §11 D5): the data a TreeView shows, as a C++ interface.
//
// A model hands out stable keys; the view keeps view state only (expanded keys, the selection,
// the visible rows) and asks row() for the rows it draws, so a repaint costs O(visible rows).
// Two models ship: mcrf::NodeTreeModel over mcrfpy.TreeNode (TreeNode.h), and
// mcrf::SceneTreeModel, the native scene explorer over the live drawable tree
// (SceneTreeModel.h), which never creates a Python wrapper to display anything.
#include "Common.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mcrf {

using TreeKey = uint64_t;   // stable per item, never reused by a model; 0 is the (hidden) root

// What an item is, shown as a marker on its row. None: not an engine object (a TreeNode).
// CppOnly: an engine object with no live Python wrapper. Python: it has one.
enum class Backing : uint8_t { None, CppOnly, Python };

struct TreeRow {
    std::string label, detail;              // detail is drawn muted after the label
    std::string icon;                       // one glyph, or empty
    std::optional<bool> checked;            // a check box (explorer: visible)
    std::optional<sf::Color> color;         // the label's colour; nullopt: theme.text
    bool emphasized = false;                // bold (the active scene)
    Backing backing = Backing::None;
};

struct PropertyInfo {
    std::string name, type, value;
    bool writable = false;
};

class TreeModel {
public:
    virtual ~TreeModel() = default;

    // Changes whenever anything below may have changed (rows, children, validity).
    virtual uint64_t generation() const = 0;
    virtual bool hasChildren(TreeKey key) const = 0;                 // without loading
    virtual void children(TreeKey key, std::vector<TreeKey>& out) = 0;
    virtual TreeRow row(TreeKey key) = 0;                            // per visible row, per repaint
    virtual TreeKey parent(TreeKey key) const = 0;                   // 0 for a top-level item
    virtual bool valid(TreeKey key) const = 0;

    // Whether the item shows an expander although it has no children yet (lazy loading: the
    // view's expand hook may fill it). A lazy item that stays empty after expanding is a leaf.
    virtual bool lazy(TreeKey key) const { return false; }
    // The view expanded `key` once: a lazy item stops being lazy (empty after it: a leaf).
    virtual void loaded(TreeKey key) {}
    // The check box was toggled by the user. False: the item has no check box (nothing changed).
    virtual bool setChecked(TreeKey key, bool checked) { return false; }

    // On demand only (a selection, an explicit refresh, a detail pane), never per frame:
    virtual std::string describe(TreeKey key) { return {}; }
    virtual void properties(TreeKey key, std::vector<PropertyInfo>& out) {}
    virtual bool setProperty(TreeKey key, const std::string& name, const std::string& value,
                             std::string& error)
    {
        error = "read-only";
        return false;
    }
};

}  // namespace mcrf
