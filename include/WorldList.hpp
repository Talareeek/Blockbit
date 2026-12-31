#ifndef WORLD_LIST_HPP
#define WORLD_LIST_HPP

#include "UIElement.hpp"
#include "Button.hpp"
#include "InputField.hpp"
#include "WorldEntry.hpp"
#include "Game.hpp"

#include <iostream>
#include <filesystem>
#include <optional>
#include <utility>
#include <string>
#include <cstdint>

class WorldList : public UIElement
{
private:

    Game* game = nullptr;

    std::filesystem::path path;

    std::vector<WorldEntry> entries;

    InputField ipField;
    Button connectButton;

    Button createButton;

    std::optional<std::pair<std::string, uint16_t>> pendingConnect;

    float scroll_offset = 0.0f;
    float content_height = 0.0f;


    enum class Mode
    {
        HIDDEN,
        ANIMATION,
        VISIBLE
    } mode = Mode::VISIBLE;

    enum class AnimationDirection
    {
        LEFT,
        RIGHT
    } direction;

    static constexpr float ANIMATION_TOTAL_LENGTH = 0.2f;

    float animation_time = 0.0f;

    enum class Selection
    {
        SINGLEPLAYER,
        MULTIPLAYER
    } selection = Selection::SINGLEPLAYER;


    bb::FloatRect getListArea() const;
    bb::FloatRect getTabBarArea() const;
    bb::FloatRect getCreateButtonArea() const;
    bb::FloatRect getServerPreviewArea() const;

    void loadEntries();

public:

    WorldList() = default;
    WorldList(std::filesystem::path path, Game* game);

    void refresh();

    std::string getIpText() const { return ipField.getText(); }
    bool multiplayerActive() const { return mode == Mode::VISIBLE && selection == Selection::MULTIPLAYER; }
    bb::FloatRect serverPreviewArea() const { return getServerPreviewArea(); }

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

#endif // WORLD_LIST_HPP
