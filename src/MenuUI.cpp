#include "../include/MenuUI.hpp"

#include <algorithm>
#include <cmath>

namespace MenuUI
{
    namespace
    {
        void appendQuad(bb::VertexArray& vertices, bb::Vector2f a, bb::Vector2f b,
                        bb::Vector2f c, bb::Vector2f d, bb::Color color)
        {
            vertices.append({a, color, {}});
            vertices.append({b, color, {}});
            vertices.append({c, color, {}});
            vertices.append({a, color, {}});
            vertices.append({c, color, {}});
            vertices.append({d, color, {}});
        }

        void appendTextRun(bb::RenderWindow& window, AssetManager::FontID font,
                           const std::string& text, bb::Vector2f position,
                           unsigned int size, bb::Color color)
        {
            if(text.empty()) return;
            bb::Text object(AssetManager::getFont(font), text, size);
            object.setFillColor(color);
            object.setPosition(position);
            window.draw(object);
        }
    }

    bb::FloatRect getVisibleBounds(bb::Vector2u window_size)
    {
        const float w = std::max(1.0f, static_cast<float>(window_size.x));
        const float h = std::max(1.0f, static_cast<float>(window_size.y));
        const float scale = std::min(w / REFERENCE_WIDTH, h / REFERENCE_HEIGHT);
        const float view_w = w / scale;
        const float view_h = h / scale;
        const float offset_x = (view_w - REFERENCE_WIDTH) * 0.5f;
        const float offset_y = (view_h - REFERENCE_HEIGHT) * 0.5f;
        return bb::FloatRect({-offset_x, -offset_y}, {view_w, view_h});
    }

    bb::View makeMenuView(bb::Vector2u window_size)
    {
        return bb::View(getVisibleBounds(window_size));
    }

    bb::Vector2f mapScreenToMenu(bb::Vector2u window_size, bb::Vector2i pixel)
    {
        const bb::FloatRect bounds = getVisibleBounds(window_size);
        const float w = std::max(1.0f, static_cast<float>(window_size.x));
        const float h = std::max(1.0f, static_cast<float>(window_size.y));
        return {
            bounds.position.x + (static_cast<float>(pixel.x) / w) * bounds.size.x,
            bounds.position.y + (static_cast<float>(pixel.y) / h) * bounds.size.y
        };
    }

    bb::View makeClipView(bb::Vector2u window_size, const bb::FloatRect& menu_rect)
    {
        const bb::FloatRect bounds = getVisibleBounds(window_size);
        bb::View view(menu_rect);
        view.setViewport(bb::FloatRect(
            {
                (menu_rect.position.x - bounds.position.x) / bounds.size.x,
                (menu_rect.position.y - bounds.position.y) / bounds.size.y
            },
            {
                menu_rect.size.x / bounds.size.x,
                menu_rect.size.y / bounds.size.y
            }
        ));
        return view;
    }

    bb::Color withAlpha(bb::Color color, int alpha)
    {
        color.a = static_cast<std::uint8_t>(std::clamp(alpha, 0, 255));
        return color;
    }

    bb::Color multiplyColor(bb::Color color, float factor)
    {
        auto channel = [factor](std::uint8_t value)
        {
            return static_cast<std::uint8_t>(std::clamp(std::lround(value * factor), 0L, 255L));
        };
        return {channel(color.r), channel(color.g), channel(color.b), color.a};
    }

    void drawRect(bb::RenderWindow& window, float x, float y, float w, float h, bb::Color color)
    {
        if(w <= 0.0f || h <= 0.0f) return;
        bb::RectangleShape rect({w, h});
        rect.setPosition({x, y});
        rect.setFillColor(color);
        window.draw(rect);
    }

    void drawRect(bb::RenderWindow& window, const bb::FloatRect& rect, bb::Color color)
    {
        drawRect(window, rect.position.x, rect.position.y, rect.size.x, rect.size.y, color);
    }

    void drawBorderedRect(bb::RenderWindow& window, const bb::FloatRect& content,
                          bb::Color fill, bb::Color border, float border_width)
    {
        if(content.size.x <= 0.0f || content.size.y <= 0.0f) return;
        if(border_width > 0.0f)
        {
            drawRect(window, content.position.x - border_width,
                     content.position.y - border_width,
                     content.size.x + border_width * 2.0f,
                     content.size.y + border_width * 2.0f, border);
        }
        else
        {
            drawRect(window, content, fill);
            return;
        }
        drawRect(window, content, fill);
    }

    void drawBevel(bb::RenderWindow& window, const bb::FloatRect& content, float thickness,
                   bb::Color light, bb::Color dark)
    {
        if(thickness <= 0.0f) return;
        const float x = content.position.x;
        const float y = content.position.y;
        const float w = content.size.x;
        const float h = content.size.y;
        if(w <= 0.0f || h <= 0.0f) return;

        // inset 4px 4px -> light top/left; inset -4px -4px -> dark bottom/right.
        drawRect(window, x, y, w, thickness, light);
        drawRect(window, x, y, thickness, h, light);
        drawRect(window, x, y + h - thickness, w, thickness, dark);
        drawRect(window, x + w - thickness, y, thickness, h, dark);
    }

    void drawRectUnion(bb::RenderWindow& window, const std::vector<bb::FloatRect>& rects,
                       bb::Color color)
    {
        if(rects.empty()) return;

        std::vector<float> xs;
        xs.reserve(rects.size() * 2);
        for(const auto& rect : rects)
        {
            if(rect.size.x <= 0.0f || rect.size.y <= 0.0f) continue;
            xs.push_back(rect.position.x);
            xs.push_back(rect.position.x + rect.size.x);
        }
        if(xs.empty()) return;
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

        bb::VertexArray vertices(bb::PrimitiveType::Triangles);
        for(std::size_t xi = 0; xi + 1 < xs.size(); ++xi)
        {
            const float x0 = xs[xi];
            const float x1 = xs[xi + 1];
            if(x1 <= x0) continue;
            const float mid_x = (x0 + x1) * 0.5f;

            std::vector<float> ys;
            for(const auto& rect : rects)
            {
                if(rect.size.x <= 0.0f || rect.size.y <= 0.0f) continue;
                if(mid_x < rect.position.x || mid_x > rect.position.x + rect.size.x) continue;
                ys.push_back(rect.position.y);
                ys.push_back(rect.position.y + rect.size.y);
            }
            if(ys.empty()) continue;
            std::sort(ys.begin(), ys.end());
            ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

            for(std::size_t yi = 0; yi + 1 < ys.size(); ++yi)
            {
                const float y0 = ys[yi];
                const float y1 = ys[yi + 1];
                if(y1 <= y0) continue;
                const float mid_y = (y0 + y1) * 0.5f;

                bool covered = false;
                for(const auto& rect : rects)
                {
                    if(mid_x >= rect.position.x && mid_x <= rect.position.x + rect.size.x &&
                       mid_y >= rect.position.y && mid_y <= rect.position.y + rect.size.y)
                    {
                        covered = true;
                        break;
                    }
                }
                if(!covered) continue;
                appendQuad(vertices, {x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, color);
            }
        }
        window.draw(vertices);
    }

    bb::Vector2f measureText(AssetManager::FontID font, const std::string& text, unsigned int size)
    {
        if(text.empty()) return {0.0f, static_cast<float>(size)};
        bb::Text object(AssetManager::getFont(font), text, size);
        const bb::FloatRect bounds = object.getLocalBounds();
        return {bounds.size.x, static_cast<float>(size)};
    }

    void drawText(bb::RenderWindow& window, AssetManager::FontID font, const std::string& text,
                  bb::Vector2f position, unsigned int size, bb::Color color)
    {
        appendTextRun(window, font, text, position, size, color);
    }

    void drawTextCentered(bb::RenderWindow& window, AssetManager::FontID font,
                          const std::string& text, const bb::FloatRect& box,
                          unsigned int size, bb::Color color)
    {
        if(text.empty()) return;
        const bb::Vector2f measured = measureText(font, text, size);
        const bb::Vector2f position{
            box.position.x + (box.size.x - measured.x) * 0.5f,
            box.position.y + (box.size.y - static_cast<float>(size)) * 0.5f
        };
        drawText(window, font, text, position, size, color);
    }

    void drawTextCenteredShadowed(bb::RenderWindow& window, AssetManager::FontID font,
                                  const std::string& text, const bb::FloatRect& box,
                                  unsigned int size, bb::Color color, bb::Color shadow,
                                  bb::Vector2f shadow_offset)
    {
        if(text.empty()) return;
        const bb::Vector2f measured = measureText(font, text, size);
        const bb::Vector2f position{
            box.position.x + (box.size.x - measured.x) * 0.5f,
            box.position.y + (box.size.y - static_cast<float>(size)) * 0.5f
        };
        drawText(window, font, text, position + shadow_offset, size, shadow);
        drawText(window, font, text, position, size, color);
    }

    void drawSpacedText(bb::RenderWindow& window, AssetManager::FontID font,
                        const std::string& text, bb::Vector2f position, unsigned int size,
                        float spacing, bb::Color color)
    {
        if(text.empty()) return;
        bb::Text full(AssetManager::getFont(font), text, size);
        std::size_t index = 0;
        for(std::size_t pos = 0; pos < text.size(); ++index)
        {
            const unsigned char lead = static_cast<unsigned char>(text[pos]);
            std::size_t length = 1;
            if((lead & 0xE0) == 0xC0) length = 2;
            else if((lead & 0xF0) == 0xE0) length = 3;
            else if((lead & 0xF8) == 0xF0) length = 4;
            length = std::min(length, text.size() - pos);

            const std::string glyph = text.substr(pos, length);
            const float x = position.x + full.getCharacterPosition(pos) +
                            static_cast<float>(index) * spacing;
            appendTextRun(window, font, glyph, {x, position.y}, size, color);
            pos += length;
        }
    }

    std::string ellipsize(AssetManager::FontID font, const std::string& value,
                          unsigned int size, float max_width)
    {
        if(max_width <= 0.0f) return {};
        if(measureText(font, value, size).x <= max_width) return value;

        std::string result = value;
        while(!result.empty())
        {
            // Remove one UTF-8 code point from the end.
            std::size_t start = result.size() - 1;
            while(start > 0 && (static_cast<unsigned char>(result[start]) & 0xC0) == 0x80) --start;
            result.erase(start);
            if(measureText(font, result + "...", size).x <= max_width)
                return result + "...";
        }
        return "...";
    }
}
