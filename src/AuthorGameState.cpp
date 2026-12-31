#include "../include/AuthorGameState.hpp"
#include "../include/Game.hpp"
#include "../include/MenuGameState.hpp"
#include "../include/AssetManager.hpp"

void AuthorGameState::update(float dt)
{
    length += dt;

    if(AuthorGameState::ANIMATION_LENGTH <= length)
    {
        Game* temp_game = game;

        game->popState(this);

        temp_game->pushState(this, std::make_unique<MenuGameState>(temp_game));
    }
}

void AuthorGameState::handleEvent(const bb::Event& event)
{

}

void AuthorGameState::render(bb::RenderWindow& window)
{
    window.setView(window.getDefaultView());
    window.setTitle("Blockbit by Talarek");

    bb::RectangleShape logo;
    logo.setTexture(&AssetManager::getUITexture(AssetManager::UITextureID::Logo));

    logo.setSize({static_cast<float>(logo.getTexture()->getSize().x), static_cast<float>(logo.getTexture()->getSize().y)});

    float factor = (static_cast<float>(window.getSize().x) / 3.0f) / static_cast<float>(logo.getTexture()->getSize().x);
    logo.setScale({factor, factor});

    logo.setPosition({(static_cast<float>(window.getSize().x) - static_cast<float>(logo.getGlobalBounds().size.x)) / 2.0f, (static_cast<float>(window.getSize().y) - static_cast<float>(logo.getGlobalBounds().size.y)) / 2.0f});

    window.draw(logo);
}

//23