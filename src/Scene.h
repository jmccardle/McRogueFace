#pragma once

// macros for scene input
#define ACTION(X, Y) (name.compare(X) == 0 && type.compare(Y) == 0)
#define ACTIONONCE(X) ((name.compare(X) == 0 && type.compare("start") == 0 && !actionState[name]))
#define ACTIONAFTER(X) ((name.compare(X) == 0 && type.compare("end") == 0))

#include "Common.h"
#include "render/RenderContext.h"   // #755: what render() draws through
#include <list>
#include "UI.h"
#include "PyCallable.h"
#include "ChildZ.h"
//#include "GameEngine.h"

class GameEngine; // forward declare

class Scene
{
protected:
    bool hasEnded = false;
    bool paused = false;
    std::map<int, std::string> actions;
    std::map<std::string, bool> actionState;
    GameEngine* game;

    void simulate(int);
    void registerAction(int, std::string);


public:
    //Scene();
    Scene(GameEngine*);
    // #373: releases the Python-identity pins of ui_elements. Virtual because Scene is
    // a polymorphic base held and deleted by GameEngine through a Scene*.
    virtual ~Scene();
    virtual void update() = 0;
    // Draws into ctx's current target (the caller opens the scope, #755).
    virtual void render(mcrf::render::RenderContext& ctx) = 0;
    virtual void doAction(std::string, std::string) = 0;
    bool hasAction(std::string);
    bool hasAction(int);
    std::string action(int);


    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> ui_elements;
    // #430: cache key for the Scene.children collection wrapper. The collection has
    // no C++ object of its own, so its identity lives on the scene; unregistered in
    // ~Scene.
    uint64_t children_serial = 0;
    ChildZ ui_elements_z;   // #552: highest z_index in ui_elements

    //PyObject* key_callable;
    std::unique_ptr<PyKeyCallable> key_callable;
    void key_register(PyObject*);
    void key_unregister();

    // #495: scene.on_text -- called with the text a key press types (layout, dead keys, IME)
    std::unique_ptr<PyTextCallable> text_callable;
    void text_register(PyObject*);
    void text_unregister();

    // #730 (plan 5): the drawable that keyboard input goes to after scene.on_key / on_text, one
    // per scene. A weak_ptr: no Python reference, nothing for #468. `focus_notified`: it has
    // been given its on_focus (or is being given it), so it is owed an on_unfocus. `focus_serial`
    // counts focus changes: a change whose callbacks a nested change overtook stops there.
    // Changed only through PyScene::setFocus.
    std::weak_ptr<UIDrawable> focus;
    bool focus_notified = false;
    uint64_t focus_serial = 0;

    // #730 (plan-730 §6.2, decision D3): the scene's popup layer. Engine-owned native drawables
    // (a Button's tooltip) drawn after ui_elements, in game coordinates: in screenshots, not in
    // children or find(), never hit-tested, never given a Python wrapper. Changed only through
    // addPopup / removePopup.
    std::vector<std::shared_ptr<UIDrawable>> popups;
    void addPopup(const std::shared_ptr<UIDrawable>& d);
    void removePopup(const UIDrawable* d);

    // #118: Scene-level UIDrawable-like properties for animations/transitions
    mcrf::Vector2f position{0.0f, 0.0f};  // Offset applied to all ui_elements
    bool visible = true;                 // Controls rendering of scene
    float opacity = 1.0f;                // Applied to all ui_elements (0.0-1.0)

    // Animation support for scene properties
    bool setProperty(const std::string& name, float value);
    bool setProperty(const std::string& name, const mcrf::Vector2f& value);
    float getProperty(const std::string& name) const;
};
