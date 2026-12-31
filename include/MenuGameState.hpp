#ifndef MENU_GAME_STATE_HPP
#define MENU_GAME_STATE_HPP

#include "GameState.hpp"
#include "Button.hpp"
#include "WorldList.hpp"
#include "ServerPreview.hpp"
#include "Packet.hpp"
#ifdef __EMSCRIPTEN__
#include "ClientTransport.hpp"
#endif

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif
#include <unordered_map>

class MenuGameState : public GameState
{
private:

    bb::Texture blockbit_logo;
#ifndef __EMSCRIPTEN__
    Button quit;
#endif
    Button settings;
    Button structure_editor;
    Button packs;
    Button profile;
    WorldList worldList;

    // Loaded on demand the first time the Packs window opens; indexed by
    // pack id so ImGui::Image can bind the bb::Texture directly.
    std::unordered_map<std::string, bb::Texture> pack_icon_cache;
    bool show_pack_window = false;
    bool show_profile_modal = false;
    char profile_name_buf[32] = {};

    StatusResponsePacket statusPacket{};
    bool hasStatus = false;
    ServerPreview serverPreview;

    std::string lastIp;
    float ipDebounce = 0.0f;
    bool debouncePending = false;

    struct ProbeState
    {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
        std::atomic<bool> success{false};
        std::mutex mutex;
        StatusResponsePacket packet;
    };

    std::shared_ptr<ProbeState> activeProbe;
#ifdef __EMSCRIPTEN__
    std::unique_ptr<ClientTransport> probeClient;
    float probeElapsed = 0.0f;
    bool probeRequestSent = false;
#else
    std::thread probeThread;
#endif

    bb::Texture backgroundTexture;

    bool show_exit_confirmation = false;

    void beginProbe(const std::string& text);
    void cancelActiveProbe();

    void renderExitConfirmation();
    void renderPackWindow();
    void renderProfileModal();

public:

    MenuGameState(Game* game);
    ~MenuGameState();

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;

    void onObscured() override;
    void onRevealed() override;

    bool renderWhenObscured() override
    {
        return false;
    }
};

#endif // MENU_GAME_STATE_HPP
