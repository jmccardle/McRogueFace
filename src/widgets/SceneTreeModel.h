#pragma once
// #730 (plan-730 §1.6, §11 D5): the native scene explorer's model: scenes, their drawables
// (a drawable's children as the hit-test sees them: a Frame's children, a Grid's overlay
// children, a Panel's parts) and a Grid's entities, read from C++ only.
//
// The display rule: this model NEVER creates a Python wrapper. row() reads C++ state (type,
// name, child count, visible) and marks the row Backing::Python when a live wrapper exists
// (mcrf::live_wrapper), Backing::CppOnly otherwise. describe() returns repr(wrapper) only when one
// is alive (it runs user code, so call it on selection or a refresh, never per frame), and a C++
// description otherwise. Wrapper creation would pin the object (#443) and, for an overlay
// drawable, break the overlay's rules.
//
// Keys are this model's own (drawables that were never wrapped have no serial): one per object,
// never reused, kept with a weak reference, so a key whose object is gone stops being valid.
// generation() moves only on refresh(): the caller decides when the tree is re-read (the
// explorer refreshes on demand or on a scene change), so a frame never walks the scene graph.
#include "widgets/TreeInspector.h"
#include "widgets/TreeModel.h"
#include <memory>
#include <string>
#include <unordered_map>

class UIDrawable;
class UIEntity;

namespace mcrf {

class SceneTreeModel : public TreeModel, public TreeInspector {
public:
    // Re-read the tree at the next use (views rebuild), forgetting objects that are gone.
    void refresh();

    uint64_t generation() const override { return generation_; }
    bool hasChildren(TreeKey key) const override;
    void children(TreeKey key, std::vector<TreeKey>& out) override;
    TreeRow row(TreeKey key) override;
    TreeKey parent(TreeKey key) const override;
    bool valid(TreeKey key) const override;
    // TreeInspector. The check box is `visible` (a minimized Panel's part: the visibility it
    // gets back on restore); scenes have none. A toggle moves the generation (rows re-read).
    bool setChecked(TreeKey key, bool checked) override;
    std::string describe(TreeKey key) override;

    // For the explorer: the scene name of a scene row ("" for other rows).
    std::string sceneName(TreeKey key) const;
    // For the explorer's activation (D7): the object of a drawable / entity row (null for any
    // other row, or one whose object is gone). The model itself never wraps them.
    std::shared_ptr<UIDrawable> drawableAt(TreeKey key) const;
    std::shared_ptr<UIEntity> entityAt(TreeKey key) const;
    // Public for the explorer (step 4) and tests: a drawable's type name ("Frame", ...).
    static const char* typeName(const UIDrawable& d);

private:
    enum class Kind : uint8_t { Scene, Drawable, Entity };
    struct Entry {
        Kind kind;
        TreeKey parent = 0;
        std::string scene;                  // Kind::Scene
        std::weak_ptr<UIDrawable> drawable; // Kind::Drawable
        std::weak_ptr<UIEntity> entity;     // Kind::Entity
        const void* object = nullptr;       // the address object_keys_ has it under
    };
    const Entry* entry(TreeKey key) const;
    TreeKey keyForScene(const std::string& name);
    TreeKey keyFor(const std::shared_ptr<UIDrawable>& d, TreeKey parent);
    TreeKey keyFor(const std::shared_ptr<UIEntity>& e, TreeKey parent);

    uint64_t generation_ = 1;
    TreeKey next_key_ = 1;
    std::unordered_map<TreeKey, Entry> entries_;
    std::unordered_map<std::string, TreeKey> scene_keys_;
    std::unordered_map<const void*, TreeKey> object_keys_;
};

}  // namespace mcrf
