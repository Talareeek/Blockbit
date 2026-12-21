#include "../include/Checkbox.hpp"
#include "../include/AssetManager.hpp"

namespace
{
    constexpr float BOX_SIZE_RATIO = 0.9f;
    constexpr float BOX_PADDING_RATIO = 0.1f;
}

Checkbox::Checkbox(bb::Vector2f position, bb::Vector2f size, bool value, std::string label)
    : UIElement(position, size), label(std::move(label)), value(value) {}

Checkbox::Checkbox(UIElement::ScreenRelative screen_relative, bool value, std::string label)
    : UIElement(screen_relative), label(std::move(label)), value(value) {}

bool Checkbox::getValue() const
{
    return value;
}

void Checkbox::setValue(bool v)
{
    value = v;
}

void Checkbox::setLabel(const std::string& l)
{
    label = l;
}

const std::string& Checkbox::getLabel() const
{
    return label;
}

void Checkbox::handleEvent(const bb::Event& event)
{
    if (auto* m = event.getIf<bb::Event::MouseButtonPressed>())
    {
        if (m->button == bb::Mouse::Button::Left)
        {
            float box_side = size.y * BOX_SIZE_RATIO;
            float box_y = position.y + (size.y - box_side) * 0.5f;

            bb::FloatRect box_rect({ position.x, box_y }, { box_side, box_side });

            bb::Vector2f mp{ static_cast<float>(m->position.x), static_cast<float>(m->position.y) };

            if (box_rect.contains(mp))
            {
                value = !value;
            }
        }
    }
}

void Checkbox::update(float /*dt*/)
{

}

void Checkbox::render(bb::RenderWindow& window)
{
    float box_side = size.y * BOX_SIZE_RATIO;
    float box_y = position.y + (size.y - box_side) * 0.5f;

    bb::RectangleShape box({ box_side, box_side });
    box.setPosition({ position.x, box_y });
    box.setFillColor(bb::Color(60, 60, 60));
    box.setOutlineThickness(1.5f);
    box.setOutlineColor(bb::Color(20, 20, 20));
    window.draw(box);

    if (value)
    {
        float pad = box_side * BOX_PADDING_RATIO;
        bb::RectangleShape check({ box_side - 2.0f * pad, box_side - 2.0f * pad });
        check.setPosition({ position.x + pad, box_y + pad });
        check.setFillColor(bb::Color(120, 180, 240));
        window.draw(check);
    }

    if (!label.empty())
    {
        unsigned font_size = static_cast<unsigned>(box_side * 0.75f);
        if (font_size == 0) font_size = 1;

        bb::Text label_text(AssetManager::getFont(AssetManager::FontID::PressStart2P), label, font_size);
        label_text.setFillColor(bb::Color::White);
        label_text.setOutlineThickness(1.0f);
        label_text.setOutlineColor(bb::Color::Black);

        auto bounds = label_text.getLocalBounds();
        label_text.setOrigin({ bounds.position.x, bounds.position.y + bounds.size.y * 0.5f });
        label_text.setPosition({ position.x + box_side + size.x * 0.02f, box_y + box_side * 0.5f });

        window.draw(label_text);
    }
}
