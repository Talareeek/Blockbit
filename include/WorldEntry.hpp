#ifndef WORLD_ENTRY_HPP
#define WORLD_ENTRY_HPP

#include "UIElement.hpp"
#include "AssetManager.hpp"

#include "Platform.hpp"

#include <filesystem>
#include <string>

class WorldEntry : public UIElement
{
private:

    std::string name;
    std::filesystem::path path;

    bool play_requested   = false;
    bool host_requested   = false;
    bool delete_requested = false;

    bb::Sound click_sound{AssetManager::getSound(AssetManager::SoundID::Click)};

public:

    bb::FloatRect clip_rect{{0.0f, 0.0f}, {0.0f, 0.0f}};

    WorldEntry() = default;
    WorldEntry(const std::string& name, const std::filesystem::path& path);

    const std::string& getName() const;
    const std::filesystem::path& getPath() const;

    bool wasPlayRequested() const;
    bool wasHostRequested() const;
    bool wasDeleteRequested() const;
    void clearRequests();

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

extern void drawFitText(bb::RenderWindow& window, const std::string& str, const bb::FloatRect& box, bool center, bb::Color fill, float outline_thickness, bb::Color outline);

#endif // WORLD_ENTRY_HPP
