#include "../include/TextButton.hpp"

#include "../include/AssetManager.hpp"
#include "../include/Settings.hpp"

#include <algorithm>

TextButton::TextButton() : UIElement({0.0f, 0.0f}, {100.0f, 24.0f})
{
    this->text = "Option";
    this->hoverColor = Settings::ui.main_color;
    this->onClick = [](){};
}

TextButton::TextButton(const UIElement::ScreenRelative& screenRelative, const std::string& text, std::function<void()> onClick) : UIElement(screenRelative)
{
    this->text = text;
    this->hoverColor = Settings::ui.main_color;
    this->onClick = std::move(onClick);
}

void TextButton::setColors(bb::Color idle, bb::Color hovered)
{
    idleColor = idle;
    hoverColor = hovered;
}

void TextButton::handleEvent(const bb::Event& event)
{
    if(event.is<bb::Event::MouseButtonPressed>())
    {
        if(event.getIf<bb::Event::MouseButtonPressed>()->button == bb::Mouse::Button::Left)
        {
            bb::IntRect rect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
            bb::Vector2i mousePos = event.getIf<bb::Event::MouseButtonPressed>()->position;

            if(rect.contains(mousePos))
            {
                sound.setVolume(100);
                sound.play();
                onClick();
            }
        }
    }
    else if (event.getIf<bb::Event::MouseMoved>())
    {
        bb::IntRect rect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
        bb::Vector2i mousePos = event.getIf<bb::Event::MouseMoved>()->position;
        hover = rect.contains(mousePos);
    }
    else if(event.is<bb::Event::TouchBegan>())
    {
        bb::IntRect rect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
        bb::Vector2i touch_position = event.getIf<bb::Event::TouchBegan>()->position;
        hover = rect.contains(touch_position);
    }
    else if(event.is<bb::Event::TouchMoved>())
    {
        bb::IntRect rect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
        bb::Vector2i touch_position = event.getIf<bb::Event::TouchMoved>()->position;
        if(!rect.contains(touch_position)) hover = false;
    }
    else if(event.is<bb::Event::TouchEnded>())
    {
        bb::IntRect rect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
        bb::Vector2i touch_position = event.getIf<bb::Event::TouchEnded>()->position;
        if(rect.contains(touch_position))
        {
            sound.setVolume(100);
            sound.play();
            onClick();
        }
    }
}

void TextButton::update(float dt)
{
    float target = hover ? 1.0f : 0.0f;
    hoverT += (target - hoverT) * std::min(1.0f, dt * 12.0f);
}

void TextButton::render(bb::RenderWindow& window)
{
    bb::Color color
    (
        static_cast<std::uint8_t>(idleColor.r + (hoverColor.r - idleColor.r) * hoverT),
        static_cast<std::uint8_t>(idleColor.g + (hoverColor.g - idleColor.g) * hoverT),
        static_cast<std::uint8_t>(idleColor.b + (hoverColor.b - idleColor.b) * hoverT)
    );

    unsigned int characterSize = static_cast<unsigned int>(size.y * 0.65f);
    bb::Text textObj(AssetManager::getFont(AssetManager::FontID::PressStart2P), text, characterSize);

    bb::FloatRect bounds = textObj.getLocalBounds();
    float textScale = 1.0f;

    if(bounds.size.x > 0 && bounds.size.y > 0)
    {
        float scaleX = (size.x * 0.95f) / bounds.size.x;
        float scaleY = (size.y * 0.75f) / bounds.size.y;
        textScale = std::min(scaleX, scaleY);
    }

    float indent = size.x * 0.08f * hoverT;

    textObj.setOrigin({bounds.position.x, bounds.position.y + bounds.size.y / 2.0f});
    textObj.setPosition({position.x + indent, position.y + size.y / 2.0f});
    textObj.setScale({textScale, textScale});
    textObj.setFillColor(color);
    textObj.setOutlineThickness(1.0f);
    textObj.setOutlineColor(bb::Color(0, 0, 0, 180));

    window.draw(textObj);
}
