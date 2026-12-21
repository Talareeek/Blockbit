#ifndef UI_LAYOUT_HPP
#define UI_LAYOUT_HPP

#include "UIElement.hpp"

class UILayout : public UIElement
{
public:

    std::vector<UIElement*> elements;

    float margin;
    float spacing;

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

class VerticalStackLayout : public UILayout
{
public:

    void updateToBounds(bb::FloatRect bounds) override;
};

class HorizontalStackLayout : public UILayout
{
public:

    void updateToBounds(bb::FloatRect bounds) override;
};


#endif // UI_LAYOUT_HPP