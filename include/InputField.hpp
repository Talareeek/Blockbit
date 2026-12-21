#ifndef INPUT_FIELD_HPP
#define INPUT_FIELD_HPP

#include <string>

#include "../include/UIElement.hpp"

class InputField : public UIElement
{
private:

    std::string text;
    std::string placeholder;
    bool focused = false;

    float cursor_timer = 0.0f;
    bool cursor_visible = true;

    std::size_t cursor_pos = 0;
    std::size_t view_start = 0;

public:

    using UIElement::UIElement;

    InputField();
    InputField(UIElement&& ui, std::string text, std::string placeholder = "");

    std::string getText() const;


    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

#endif // INPUT_FIELD_HPP