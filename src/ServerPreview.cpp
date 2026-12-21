#include "../include/ServerPreview.hpp"
#include "../include/AssetManager.hpp"
#include "../include/ChatUI.hpp"

#include <algorithm>
#include <cstring>
#include <cstdint>
#include <string>

namespace
{
    std::size_t utf8CharLen(unsigned char lead)
    {
        if ((lead & 0x80) == 0) return 1;
        if ((lead & 0xE0) == 0xC0) return 2;
        if ((lead & 0xF0) == 0xE0) return 3;
        if ((lead & 0xF8) == 0xF0) return 4;
        return 1;
    }

    char secretGlyph(std::size_t index, int bucket)
    {
        static constexpr char charset[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!@#$%^&*?";
        constexpr std::size_t charsetSize = sizeof(charset) - 1;
        std::uint32_t hash = static_cast<std::uint32_t>(index) * 2654435761u;
        hash ^= static_cast<std::uint32_t>(bucket) * 0x9E3779B1u;
        hash = (hash ^ (hash >> 16)) * 0x85EBCA6Bu;
        hash = (hash ^ (hash >> 13)) * 0xC2B2AE35u;
        hash ^= hash >> 16;
        return charset[hash % charsetSize];
    }

    void drawServerText(const std::string& text, const ImVec4& defaultColor, bool wrap)
    {
        const auto segments = ChatUI::parseBBCode(text, defaultColor);
        bool first = true;
        const int secretBucket = static_cast<int>(ImGui::GetTime() * 15.0);
        std::size_t secretIndex = 0;
        for (const auto& segment : segments)
        {
            if (segment.text.empty()) continue;
            if (!first) ImGui::SameLine(0.0f, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, segment.color);
            if (wrap) ImGui::PushTextWrapPos(0.0f);

            if (segment.secret)
            {
                std::string masked;
                masked.reserve(segment.text.size());
                for (std::size_t pos = 0; pos < segment.text.size();)
                {
                    if (segment.text[pos] == '\n')
                    {
                        masked.push_back('\n');
                        ++pos;
                        continue;
                    }
                    const std::size_t len = std::min(utf8CharLen(static_cast<unsigned char>(segment.text[pos])), segment.text.size() - pos);
                    masked.push_back(secretGlyph(secretIndex++, secretBucket));
                    pos += len;
                }
                ImGui::TextUnformatted(masked.c_str());
            }
            else if (segment.rainbow)
            {
                std::size_t pos = 0;
                while (pos < segment.text.size())
                {
                    const unsigned char lead = static_cast<unsigned char>(segment.text[pos]);
                    std::size_t len = utf8CharLen(lead);
                    len = std::min(len, segment.text.size() - pos);
                    float r = segment.color.x, g = segment.color.y, b = segment.color.z;
                    if (segment.rainbow)
                    {
                        const float hue = static_cast<float>((secretIndex * 25) % 360) / 360.0f;
                        ImGui::ColorConvertHSVtoRGB(hue, 1.0f, 1.0f, r, g, b);
                    }
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(r, g, b, segment.color.w));
                    if (pos > 0) ImGui::SameLine(0.0f, 0.0f);
                    ImGui::TextUnformatted(segment.text.data() + pos, segment.text.data() + pos + len);
                    ImGui::PopStyleColor();
                    ++secretIndex;
                    pos += len;
                }
            }
            else
            {
                ImGui::TextUnformatted(segment.text.c_str());
                if (segment.bold)
                {
                    const ImVec2 min = ImGui::GetItemRectMin();
                    ImGui::GetWindowDrawList()->AddText(ImVec2(min.x + 1.0f, min.y), ImGui::GetColorU32(segment.color), segment.text.c_str());
                }
            }

            if (wrap) ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            first = false;
        }
    }
}


bb::Texture getTextureFromIcon(const uint8_t* icon)
{
    constexpr unsigned WIDTH  = 64;
    constexpr unsigned HEIGHT = 64;

    std::vector<std::uint8_t> rgba(WIDTH * HEIGHT * 4);

    const auto* raw = reinterpret_cast<const std::uint8_t*>(icon);

    for (std::size_t i = 0; i < WIDTH * HEIGHT; ++i)
    {
        std::uint16_t px = static_cast<std::uint16_t>(raw[i * 2]) | (static_cast<std::uint16_t>(raw[i * 2 + 1]) << 8);

        std::uint8_t r5 = (px >> 11) & 0x1F;
        std::uint8_t g6 = (px >> 5)  & 0x3F;
        std::uint8_t b5 =  px        & 0x1F;

        std::uint8_t r8 = (r5 << 3) | (r5 >> 2);
        std::uint8_t g8 = (g6 << 2) | (g6 >> 4);
        std::uint8_t b8 = (b5 << 3) | (b5 >> 2);

        rgba[i * 4 + 0] = r8;
        rgba[i * 4 + 1] = g8;
        rgba[i * 4 + 2] = b8;
        rgba[i * 4 + 3] = 255;
    }

    bb::Image image(bb::Vector2u(WIDTH, HEIGHT), rgba.data());

    bb::Texture texture;
    if (!texture.loadFromImage(image)) throw std::runtime_error("Cannot recreate server icon");

    return texture;
}

ServerPreview::ServerPreview(StatusResponsePacket* packet) : packet{packet}
{

}

void ServerPreview::setPacket(StatusResponsePacket* packet)
{
    this->packet = packet;
    has_icon_texture = false;
}

void ServerPreview::handleEvent(const bb::Event& event)
{

}

void ServerPreview::update(float dt)
{

}

void ServerPreview::render(bb::RenderWindow& window)
{
    if (!packet) return;
    if (size.x <= 0.0f || size.y <= 0.0f) return;

    ImGui::SetNextWindowPos(ImVec2(position.x, position.y));
    ImGui::SetNextWindowSize(ImVec2(size.x, size.y));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 180.0f / 255.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(120.0f / 255.0f, 200.0f / 255.0f, 255.0f / 255.0f, 180.0f / 255.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoInputs;

    ImGui::Begin("##server_preview", nullptr, flags);

    float padding = 8.0f;
    float icon_side = std::min({size.y - padding * 2.0f, 64.0f});

    if (!has_icon_texture || std::memcmp(cached_icon, packet->icon, 8192) != 0)
    {
        icon_texture = getTextureFromIcon(packet->icon);
        std::memcpy(cached_icon, packet->icon, 8192);
        has_icon_texture = true;
    }

    ImVec2 window_pos = ImGui::GetWindowPos();

    ImGui::SetCursorPos(ImVec2(padding, padding));
    if (icon_side > 0.0f)
        ImGui::Image(static_cast<ImTextureID>(icon_texture.getNativeHandle()),
                     ImVec2(icon_side, icon_side));

    ImGui::SameLine();
    ImGui::BeginGroup();
    drawServerText(packet->name, ImGui::GetStyleColorVec4(ImGuiCol_Text), false);
    drawServerText(packet->description, ImVec4(0.78f, 0.78f, 0.78f, 1.0f), true);
    if (!packet->tags.empty())
    {
        std::string tags;
        for (const auto& tag : packet->tags)
        {
            if (!tags.empty()) tags += "  ";
            tags += "#" + tag;
        }
        ImGui::TextColored(ImVec4(0.55f, 0.82f, 0.68f, 1.0f), "%s", tags.c_str());
    }
    ImGui::EndGroup();

    std::string players = std::to_string(packet->players_amount) + " / " + std::to_string(packet->max_players);
    ImVec2 players_size = ImGui::CalcTextSize(players.c_str());
    ImGui::SetCursorScreenPos(ImVec2(window_pos.x + size.x - padding - players_size.x,
                                      window_pos.y + size.y - padding - players_size.y));
    ImGui::TextColored(ImVec4(0.7f, 0.86f, 1.0f, 1.0f), "%s", players.c_str());

    std::string datetime_str = dateAndHourString(packet->date, packet->hour);
    ImVec2 datetime_size = ImGui::CalcTextSize(datetime_str.c_str());
    ImGui::SetCursorScreenPos(ImVec2(window_pos.x + padding,
                                      window_pos.y + size.y - padding - datetime_size.y));
    ImGui::TextColored(ImVec4(0.7f, 0.86f, 1.0f, 1.0f), "%s", datetime_str.c_str());

    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
}
