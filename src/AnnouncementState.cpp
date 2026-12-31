#include "../include/AnnouncementState.hpp"
#include "../include/Render.hpp"
#include "../include/InputManager.hpp"
#include "../include/Game.hpp"
#include "../include/AssetManager.hpp"

AnnouncementState::AnnouncementState(Game* game, std::string text) : GameState(game), text{text}
{
    background_texture = generateBackground();
}

void AnnouncementState::handleEvent(const bb::Event& event)
{

}

void AnnouncementState::update(float dt)
{
    if(InputManager::isLazyKeyPressed(bb::Keyboard::Key::Escape))
    {
        game->popState(this);
    }
}

void AnnouncementState::render(bb::RenderWindow& window)
{
    window.setView(window.getDefaultView());
    bb::Sprite background(background_texture);
    background.setPosition({0.0f, 0.0f});
    background.setScale
    (
        {
            static_cast<float>(window.getSize().x) / background.getTexture()->getSize().x,
            static_cast<float>(window.getSize().y) / background.getTexture()->getSize().y
        }
    );
    window.draw(background);


    bb::Text text(AssetManager::getFont(AssetManager::FontID::PressStart2P), this->text, 20);

    text.setPosition({10.0f, 10.0f});

    window.draw(text);

}