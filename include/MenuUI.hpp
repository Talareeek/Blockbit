#ifndef MENU_UI_HPP
#define MENU_UI_HPP

#include "Platform.hpp"
#include "AssetManager.hpp"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>

namespace MenuUI
{
    // The menu mockup is laid out on a 1440x900 canvas. All menu widgets use
    // these reference units and the render view is scaled to the window.
    constexpr float REFERENCE_WIDTH  = 1440.0f;
    constexpr float REFERENCE_HEIGHT = 900.0f;

    // Computes a view that centers the 1440x900 reference canvas inside the
    // window without stretching, expanding the outer bounds to cover the full
    // window aspect ratio.
    bb::View makeMenuView(bb::Vector2u window_size);
    bb::FloatRect getVisibleBounds(bb::Vector2u window_size);
    bb::Vector2f mapScreenToMenu(bb::Vector2u window_size, bb::Vector2i pixel);
    bb::View makeClipView(bb::Vector2u window_size, const bb::FloatRect& menu_rect);

    bb::Color withAlpha(bb::Color color, int alpha);
    bb::Color multiplyColor(bb::Color color, float factor);

    void drawRect(bb::RenderWindow& window, float x, float y, float w, float h, bb::Color color);
    void drawRect(bb::RenderWindow& window, const bb::FloatRect& rect, bb::Color color);

    // Border is drawn outside `content`, matching a CSS border on a content-box
    // element.
    void drawBorderedRect(bb::RenderWindow& window, const bb::FloatRect& content,
                          bb::Color fill, bb::Color border, float border_width);

    void drawBevel(bb::RenderWindow& window, const bb::FloatRect& content, float thickness,
                   bb::Color light, bb::Color dark);

    // Fills the union of axis-aligned rectangles without alpha seams where the
    // rectangles overlap.
    void drawRectUnion(bb::RenderWindow& window, const std::vector<bb::FloatRect>& rects,
                       bb::Color color);

    bb::Vector2f measureText(AssetManager::FontID font, const std::string& text, unsigned int size);

    void drawText(bb::RenderWindow& window, AssetManager::FontID font, const std::string& text,
                  bb::Vector2f position, unsigned int size, bb::Color color);

    void drawTextCentered(bb::RenderWindow& window, AssetManager::FontID font,
                          const std::string& text, const bb::FloatRect& box,
                          unsigned int size, bb::Color color);

    void drawTextCenteredShadowed(bb::RenderWindow& window, AssetManager::FontID font,
                                  const std::string& text, const bb::FloatRect& box,
                                  unsigned int size, bb::Color color, bb::Color shadow,
                                  bb::Vector2f shadow_offset);

    void drawSpacedText(bb::RenderWindow& window, AssetManager::FontID font,
                        const std::string& text, bb::Vector2f position, unsigned int size,
                        float spacing, bb::Color color);

    // Returns a copy of `value` shortened with "..." so it fits inside width.
    std::string ellipsize(AssetManager::FontID font, const std::string& value,
                          unsigned int size, float max_width);

    // Mimics the mockup's 60ms .bb-btn hover/active transition:
    // hover -> translateX(4px) + brightness(1.12)
    // active -> translateX(2px) translateY(1px).
    struct HoverFeedback
    {
        bool hovered = false;
        bool pressed = false;
        float offset_x = 0.0f;
        float offset_y = 0.0f;
        float brightness = 1.0f;

        void update(float dt)
        {
            const float target_x = pressed ? 2.0f : (hovered ? 4.0f : 0.0f);
            const float target_y = pressed ? 1.0f : 0.0f;
            const float target_brightness = hovered ? 1.12f : 1.0f;
            const float t = std::min(1.0f, dt / 0.06f);
            offset_x += (target_x - offset_x) * t;
            offset_y += (target_y - offset_y) * t;
            brightness += (target_brightness - brightness) * t;
        }
    };
}

#endif // MENU_UI_HPP
