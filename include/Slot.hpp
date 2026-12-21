#ifndef SLOT_HPP
#define SLOT_HPP

#include "UIElement.hpp"
#include "Item.hpp"

class Slot : public UIElement
{

private:

    bool hovered = false;

    bb::Vector2f mouse_pos;

public:

    ItemStack item_stack;

    using UIElement::UIElement;

    Slot();
    Slot(const bb::Vector2f& relative_position, const float size, bool show_item_info = true);

    void setItemStack(const ItemStack& stack);

    void setHovered(bool hovered);
    bool getHovered() const;

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
    void render(bb::RenderContext& window);

    bool show_item_info = false;

    bb::Color background_color{0, 0, 0, 128};
    bb::Color outline_color{bb::Color::Black};

    bool clicked = false;
    bool right_clicked = false;
};

#endif // SLOT_HPP