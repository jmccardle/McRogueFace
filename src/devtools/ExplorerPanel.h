#pragma once
// #730 (plan-730-native-console §1.9, §2.6): the scene explorer, a Panel subclass on the engine
// overlay. Parts: a TreeView over a SceneTreeModel (scenes, their drawables, a grid's entities;
// never the engine overlay) in the top 65%, a read-only detail TextArea below, and the title-bar
// buttons ↻ (refresh and re-describe) and ☑/☐ (refresh automatically, D6: on by default, 2 Hz
// while the explorer is shown). The scene count is in the title.
//
//   - Refresh model (§2.6): the tree is re-read on open, when the current scene or the number of
//     scenes changes, on ↻ and, with the auto toggle on, every 500 ms on the DevTools clock. No
//     frame walks the scene graph otherwise; rows never run Python.
//   - Selecting a row shows SceneTreeModel::describe() in the detail pane: the repr of a live
//     wrapper (the only place user __repr__ runs; a raise shows as text), else a C++
//     description. ↻ re-describes.
//   - Activating (Enter or a right click): a scene row makes that scene current at once; a
//     drawable or entity row binds the object in __main__ as `_x` and echoes `_x = <repr>` in
//     the console (D7: an explicit request, so its wrapper is made and pinned on purpose -- the
//     overlay's one exception).
//   - The check box (a click on it, or Space) sets the drawable's visible.
//   - A keyboard sink (D3) as the other tools; Esc releases the overlay's focus.
#include "widgets/UIPanel.h"
#include <memory>
#include <string>
#include <vector>

class UITextArea;
class UIButton;
class UITreeView;

namespace mcrf {

class DevTools;
class SceneTreeModel;

class ExplorerPanel : public UIPanel {
public:
    explicit ExplorerPanel(DevTools& tools);
    ~ExplorerPanel() override;
    static std::shared_ptr<ExplorerPanel> create(DevTools& tools, mcrf::Vector2f size);

    void resize(float w, float h) override;
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;

    // Re-read the tree (and, with `describe`, the selected row's detail).
    void refresh(bool describe);
    // The DevTools clock, while the explorer is shown: the scene-change check and the auto refresh.
    void tick(int now_ms);
    bool autoRefresh() const { return auto_refresh_; }
    void setAutoRefresh(bool on);
    void applyFont(unsigned px);

    const std::shared_ptr<UITreeView>& tree() const { return tree_; }
    const std::shared_ptr<UITextArea>& detail() const { return detail_; }
    const std::shared_ptr<SceneTreeModel>& model() const { return model_; }
    std::vector<std::shared_ptr<UIDrawable>> widgets() const;

private:
    void buildParts();
    void showDetail(uint64_t key);
    bool activate(uint64_t key);
    void updateTitle();

    DevTools& tools_;
    std::weak_ptr<ExplorerPanel> self_explorer_;
    std::shared_ptr<SceneTreeModel> model_;
    std::shared_ptr<UITreeView> tree_;
    std::shared_ptr<UITextArea> detail_;
    std::shared_ptr<UIButton> refresh_btn_, auto_btn_;
    bool auto_refresh_ = true;
    bool scenes_expanded_ = false;   // scenes open by default, once (row 88)
    std::string last_scene_;
    size_t last_scene_count_ = 0;
    int last_refresh_ms_ = -1;
};

}  // namespace mcrf
