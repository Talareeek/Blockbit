#include "../include/Button.hpp"

#include "../include/AssetManager.hpp"

#include <algorithm>
#include <cmath>

namespace
{
    bb::Color scaleColor(bb::Color c, float factor)
    {
        auto ch = [factor](std::uint8_t v)
        {
            return static_cast<std::uint8_t>(std::clamp(std::lround(v * factor), 0L, 255L));
        };
        return {ch(c.r), ch(c.g), ch(c.b), c.a};
    }

    void drawFilledRect(bb::RenderWindow& window, bb::Vector2f pos, bb::Vector2f sz, bb::Color fill)
    {
        if (sz.x <= 0.0f || sz.y <= 0.0f) return;
        bb::RectangleShape rect(sz);
        rect.setPosition(pos);
        rect.setFillColor(fill);
        window.draw(rect);
    }
}

Button::Button() : UIElement({0.0f, 0.0f}, {100.0f, 50.0f})
{
    this->text = "Button";
    this->color = bb::Color::Blue;
    this->onClick = [](){};
}

Button::Button(const bb::Vector2f& position, const bb::Vector2f& size, bb::Color color, const std::string& text, std::function<void()> onClick) : UIElement(position, size)
{
    this->text = text;
    this->color = color;
    this->onClick = std::move(onClick);
}

Button::Button(const UIElement::ScreenRelative& screenRelative, bb::Color color, const std::string& text, std::function<void()> onClick) : UIElement(screenRelative)
{
    this->text = text;
    this->color = color;
    this->onClick = std::move(onClick);
}

void Button::handleEvent(const bb::Event& event)
{
    if(event.is<bb::Event::MouseButtonPressed>())
    {
        if(event.getIf<bb::Event::MouseButtonPressed>()->button == bb::Mouse::Button::Left)
        {
            bb::IntRect buttonRect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
            bb::Vector2i mousePos = event.getIf<bb::Event::MouseButtonPressed>()->position;

            if(buttonRect.contains(mousePos))
            {
                sound.setVolume(100);
                sound.play();
                onClick();
                Clicked = true;
            }
        }
    }
    else if (event.getIf<bb::Event::MouseMoved>())
    {
        bb::IntRect buttonRect({{static_cast<int>(position.x), static_cast<int>(position.y)}, {static_cast<int>(size.x), static_cast<int>(size.y)}});
        bb::Vector2i mousePos = event.getIf<bb::Event::MouseMoved>()->position;
        hover = buttonRect.contains(mousePos);
    }
}

void Button::update(float dt)
{
    float targetScale = hover ? 1.04f : 1.0f;
    scale = scale + (targetScale - scale) * std::min(1.0f, dt * 12.0f);
    Clicked = false;
}

void Button::render(bb::RenderWindow& window)
{
    const bb::Vector2f center = position + size * 0.5f;
    const bb::Vector2f scaled_size{size.x * scale, size.y * scale};
    const bb::Vector2f top_left = center - scaled_size * 0.5f;

    const float border_t = std::clamp(scaled_size.y * 0.065f, 2.0f, 4.0f);
    const float bevel_t  = std::clamp(scaled_size.y * 0.065f, 2.0f, 4.0f);
    const float shadow_o = std::clamp(scaled_size.y * 0.07f, 2.0f, 5.0f);

    const bb::Color fill_color = hover ? scaleColor(color, 1.14f) : color;
    const bb::Color border_color = scaleColor(color, 0.45f);
    const bb::Color bevel_light(255, 255, 255, hover ? 75 : 55);
    const bb::Color bevel_dark(0, 0, 0, 75);

    // Drop shadow
    drawFilledRect(window, top_left + bb::Vector2f{shadow_o, shadow_o}, scaled_size, bb::Color(0, 0, 0, 80));

    // Outer border + main fill
    drawFilledRect(window, top_left, scaled_size, border_color);
    const bb::Vector2f inner_pos{top_left.x + border_t, top_left.y + border_t};
    const bb::Vector2f inner_sz{
        std::max(0.0f, scaled_size.x - border_t * 2.0f),
        std::max(0.0f, scaled_size.y - border_t * 2.0f)
    };
    drawFilledRect(window, inner_pos, inner_sz, fill_color);

    // Inner 3D bevel (light top/left, dark bottom/right)
    if (inner_sz.x > bevel_t * 2.0f && inner_sz.y > bevel_t * 2.0f)
    {
        drawFilledRect(window, inner_pos, {inner_sz.x, bevel_t}, bevel_light);
        drawFilledRect(window, inner_pos, {bevel_t, inner_sz.y}, bevel_light);
        drawFilledRect(window, {inner_pos.x, inner_pos.y + inner_sz.y - bevel_t}, {inner_sz.x, bevel_t}, bevel_dark);
        drawFilledRect(window, {inner_pos.x + inner_sz.x - bevel_t, inner_pos.y}, {bevel_t, inner_sz.y}, bevel_dark);
    }

    // Centered label
    const unsigned int font_size = static_cast<unsigned int>(std::max(10.0f, scaled_size.y * 0.42f));
    bb::Text textObj(AssetManager::getFont(AssetManager::FontID::PressStart2P), text, font_size);

    const bb::FloatRect bounds = textObj.getLocalBounds();
    float text_scale = 1.0f;
    if (bounds.size.x > 0.0f && bounds.size.y > 0.0f)
    {
        const float scaleX = (inner_sz.x * 0.86f) / bounds.size.x;
        const float scaleY = (inner_sz.y * 0.58f) / bounds.size.y;
        text_scale = std::min({1.0f, scaleX, scaleY});
    }

    textObj.setOrigin({bounds.position.x + bounds.size.x * 0.5f, bounds.position.y + bounds.size.y * 0.5f});
    textObj.setPosition(center);
    textObj.setScale({text_scale, text_scale});
    textObj.setFillColor(bb::Color::White);
    textObj.setOutlineThickness(1.5f);
    textObj.setOutlineColor(bb::Color(0, 0, 0, 200));

    window.draw(textObj);
}

void Button::setText(std::string text)
{
    this->text = std::move(text);
}

bool Button::clicked()
{
    return Clicked;
}
