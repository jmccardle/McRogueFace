#include "UITestScene.h"
#include "ActionCode.h"
#include "Resources.h"
#include "McRFPy_API.h"

UITestScene::UITestScene(GameEngine* g) : Scene(g)
{
    registerAction(ActionCode::KEY + sf::Keyboard::Grave, "debug_menu");

    text.setString("No scene was activated. Did scripts/game.py fail? (see the console)");
    text.setCharacterSize(24);


    //registerAction(ActionCode::KEY + sf::Keyboard::Space, "start_game");
    //registerAction(ActionCode::KEY + sf::Keyboard::Up, "up");
    //registerAction(ActionCode::KEY + sf::Keyboard::Down, "down");
    
    // note - you can't use the pointer to UI elements in constructor.
    // The scene map is still being assigned to, so this object can't be looked up. 
    /*
    auto ui = Resources::game->scene_ui("uitest");
    if (ui)
    {
        std::cout << "Got back a UI vector from Resources::game.\n";
    } else {
        std::cout << "No UI vector was returned.\n";
    }
    */

}

// #451: the demo elements hold GL textures (a PyTexture, a grid's render texture), so they
// are built by the first render, not with the engine: a process that never shows this scene
// never needs a display for it.
void UITestScene::buildElements()
{
    built = true;
    text.setFont(game->getFont());
    // Create a UI element or three?
    auto e1 = std::make_shared<UIFrame>(100,150,400,400);
    e1->box.setPosition(100, 150);
    e1->box.setSize(mcrf::Vector2f(400,400));
    e1->box.setFillColor(mcrf::Color(255, 0, 0));
    //e1.fillColor(mcrf::Color(255,0,0));
    //if (ui) ui->push_back(e1);
    ui_elements->push_back(e1);

    auto e1a = std::make_shared<UIFrame>(50,50,200,200);
    e1a->box.setPosition(50, 50);
    e1a->box.setSize(mcrf::Vector2f(200,200));
    e1a->box.setFillColor(mcrf::Color(0, 255, 0));
    //e1a.fillColor(mcrf::Color(0, 255, 0));
    e1->children->push_back(e1a);
    
    auto e1aa = std::make_shared<UIFrame>(5,5,100,100);
    e1aa->box.setPosition(5, 5);
    e1aa->box.setSize(mcrf::Vector2f(100,100));
    e1aa->box.setFillColor(mcrf::Color(0, 0, 255));
    //e1aa.fillColor(mcrf::Color(0, 0, 255));  
    e1a->children->push_back(e1aa);
    
    auto e2 = std::make_shared<UICaption>();
    e2->setFont(McRFPy_API::defaultFont());  // #478: font and metrics together
    e2->text.setString("Hello World.");
    //e2.text.setColor(mcrf::Color(255, 255, 255));
    e2->text.setPosition(50, 250);
    
    //if (ui) ui->push_back(e2);
    ui_elements->push_back(e2);
    //ui_elements.push_back(&e1);
    //ui_elements.push_back(&e2);

    //t.loadFromFile("./assets/kenney_tinydungeon.png");
    //t.setSmooth(false);
    //auto* indextex = new IndexTexture(t, 16, 12, 11);
    //Resources::game->textures.push_back(*indextex);

    auto ptex = std::make_shared<PyTexture>("./assets/kenney_tinydungeon.png", 16, 16);

    //std::cout << Resources::game->textures.size() << " textures loaded.\n";
    auto e3 = std::make_shared<UISprite>(ptex, 84, mcrf::Vector2f(10, 10), 4.0);

    // Make UISprite more like IndexSprite: this is bad
    //e3->x = 10; e3->y = 10;
    //e3->texture_index = 0;
    //e3->sprite_index = 84;
    //e3->scale = 4.0f;
    //e3->update();

    // This goes to show how inconvenient the default constructor is. It should be removed
    //e3->itex = &Resources::game->textures[0];
    //e3->sprite.setTexture(e3->itex->texture);
    //e3->sprite_index = 84;
    //e3->sprite.setTextureRect(e3->itex->spriteCoordinates(e3->sprite_index));
    //e3->setPosition(10, 10);
    //e3->setScale(4.0f);

    e1aa->children->push_back(e3);



    auto e4 = std::make_shared<UISprite>(
            ptex, //indextex, //&Resources::game->textures[0],
            85, mcrf::Vector2f(90, 10), 4.0);
    e1aa->children->push_back(e4);
    //std::cout << "UISprite built: " << e4->sprite.getPosition().x << " " << e4->sprite.getPosition().y << " " << e4->sprite.getScale().x << " " <<
    //    e4->sprite_index << " " << std::endl;

    /*
    // note - you can't use the pointer to UI elements in constructor.
    // The scene map is still being assigned to, so this object can't be looked up. 
    if (ui)
    std::cout << "pointer to ui_elements now shows size=" << ui->size() << std::endl;
    */

    // Grid test. #361: the map (GridData) and the camera onto it (UIGridView) are
    // separate objects now -- only the view goes in the scene.
    auto e5 = std::make_shared<GridData>(4, 4, ptex);
    auto e5_view = std::make_shared<UIGridView>();
    e5_view->grid_data = e5;
    e5_view->position = mcrf::Vector2f(550, 150);
    e5_view->box.setPosition(e5_view->position);
    e5_view->box.setSize(mcrf::Vector2f(200, 200));
    e5_view->zoom = 2.0;
    e5_view->center_camera();
    e5_view->ensureRenderTextureSize();
    e5->registerView(e5_view);

    // #150 - GridPoint no longer has color/tilesprite properties
    // Use layers for visual rendering; GridPoint only has walkable/transparent
    // The default "tilesprite" TileLayer is created automatically
    // Example: e5->layers[0]->at(x, y) = tile_index for TileLayer
    e5->setWalkable(0, 0, true);   // #332
    e5->setTransparent(0, 0, true);

    ui_elements->push_back(e5_view);

    //UIEntity test:
    // asdf
    // TODO - reimplement UISprite style rendering within UIEntity class. Entities don't have a screen pixel position, they have a grid position, and grid sets zoom when rendering them.
    auto e5a = std::make_shared<UIEntity>(); // Default constructor - lazy initialization
    //auto e5as = UISprite(indextex, 85, mcrf::Vector2f(0, 0), 1.0);
    //e5a->sprite = e5as; // will copy constructor even exist for UISprite...?
    e5a->sprite = UISprite(ptex, 85, mcrf::Vector2f(0, 0), 1.0);
    e5a->position = mcrf::Vector2f(1, 0);

    e5a->moveToGrid(e5);  // #447: list, spatial hash and back-reference together

}

void UITestScene::update()
{
    //std::cout << "MenuScene update" << std::endl;
}

void UITestScene::doAction(std::string name, std::string type)
{
    //std::cout << "MenuScene doAction: " << name << ", " << type << std::endl;
    //if (name.compare("start_game") == 0 and type.compare("start") == 0)
    if(ACTION("start_game", "start"))
        game->changeScene("py");
    else if ACTIONONCE("debug_menu") {
        McRFPy_API::REPL();
    }
    /*
    else if(ACTIONONCE("up"))
        game->getWindow().setSize(mcrf::Vector2u(1280, 800));
    else if(ACTIONONCE("down"))
        game->getWindow().setSize(mcrf::Vector2u(1024, 768));
    */
}

void UITestScene::render()
{
    if (!built) buildElements();
    game->getRenderTarget().clear();
    game->getRenderTarget().draw(text);
    
    // draw all UI elements
    //for (auto e: ui_elements)
    //auto ui = Resources::game->scene_ui("uitest");
    //if (ui)
    auto vec = *ui_elements;
    for (auto e: vec)
    {
        //std::cout << "Rendering element\n";
        if (e)
            e->render();
    }
    
    //e1.render(mcrf::Vector2f(0, 0));
    
    //e1.render(mcrf::Vector2f(-100, -100));
    
    // Display is handled by GameEngine
    
    //McRFPy_API::REPL();
}
