#ifndef LABEL_HPP
#define LABEL_HPP

#include "UIElement.hpp"
#include <string>

class Label : public UIElement
{
private:

    std::string text;
    bb::Color color = bb::Color::White;

public:

    using UIElement::UIElement;

    void setText(const std::string& text);

    const std::string& getText() const;

    void setColor(const bb::Color& color);
    const bb::Color& getColor() const;

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};


class WLabel : public UIElement
{
private:

    std::wstring text;
    bb::Color color = bb::Color::White;

public:

    using UIElement::UIElement;

    void setText(const std::wstring& text);

    const std::wstring& getText() const;

    void setColor(const bb::Color& color);
    const bb::Color& getColor() const;

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

#endif // LABEL_HPP