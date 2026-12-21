#ifndef BUTTON_HPP
#define BUTTON_HPP

#include <string>
#include <functional>

#include "UIElement.hpp"
#include "AssetManager.hpp"

#include "Platform.hpp"

class Button : public UIElement
{
private:
    std::string text;
    bb::Color color;
    std::function<void()> onClick;

    bool Clicked = false;

    bb::Sound sound{AssetManager::getSound(AssetManager::SoundID::Click)};

    bool hover = false;

    float scale = 1.0f;

public:

    Button();
    Button(const bb::Vector2f& position, const bb::Vector2f& size, bb::Color color, const std::string& text, std::function<void()> onClick = [](){});
    Button(const UIElement::ScreenRelative& screenRelative, bb::Color color, const std::string& text, std::function<void()> onClick = [](){});

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;

    void setText(std::string text);

    bool clicked();
};

#endif // BUTTON_HPP