#ifndef TEXT_BUTTON_HPP
#define TEXT_BUTTON_HPP

#include <string>
#include <functional>

#include "UIElement.hpp"
#include "AssetManager.hpp"

#include "Platform.hpp"

class TextButton : public UIElement
{
private:
    std::string text;
    bb::Color idleColor{200, 200, 200};
    bb::Color hoverColor;
    std::function<void()> onClick;

    bb::Sound sound{AssetManager::getSound(AssetManager::SoundID::Click)};

    bool hover = false;
    float hoverT = 0.0f;

public:

    TextButton();
    TextButton(const UIElement::ScreenRelative& screenRelative, const std::string& text, std::function<void()> onClick = [](){});

    void setColors(bb::Color idle, bb::Color hovered);

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

#endif // TEXT_BUTTON_HPP
