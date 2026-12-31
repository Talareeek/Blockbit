#include "../include/MenuGameState.hpp"
#include "../include/Account.hpp"
#include "../include/Game.hpp"
#include "../include/GameRegistries.hpp"
#include "../include/AssetManager.hpp"
#include "../include/Render.hpp"
#include "../include/Settings.hpp"
#include "../include/StructureEditorGameState.hpp"
#include "../include/TransportFactory.hpp"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <utility>

namespace
{
    constexpr float IP_DEBOUNCE_SECONDS = 0.5f;
#ifndef __EMSCRIPTEN__
    constexpr auto  PROBE_CONNECT_TIMEOUT = std::chrono::milliseconds(1500);
    constexpr auto  PROBE_RESPONSE_TIMEOUT = std::chrono::milliseconds(2500);
#endif

    // Proportions matching the 1440x900 menu layout.
    constexpr float LEFT_X          = 80.0f / 1440.0f;
    constexpr float LEFT_W          = 360.0f / 1440.0f;
    constexpr float LOGO_Y          = 70.0f / 900.0f;
    constexpr float LOGO_W          = 390.0f / 1440.0f;
    constexpr float BTN_H           = 54.0f / 900.0f;

    constexpr float PACKS_Y         = 320.0f / 900.0f;
    constexpr float SETTINGS_Y      = 390.0f / 900.0f;
    constexpr float EDITOR_Y        = 460.0f / 900.0f;
    constexpr float ACCOUNT_Y       = 530.0f / 900.0f;
    constexpr float QUIT_Y          = 615.0f / 900.0f;

    constexpr float PANEL_X         = 850.0f / 1440.0f;
    constexpr float PANEL_Y         = 230.0f / 900.0f;
    constexpr float PANEL_W         = 520.0f / 1440.0f;
    constexpr float PANEL_H         = 560.0f / 900.0f;

    bool parseHostPort(const std::string& text, std::string& host, uint16_t& port)
    {
        if (text.empty()) return false;

        host = text;
        port = 34500;

        // Keep an optional ws:// / wss:// prefix in `host` so the transport
        // can decide whether to upgrade to TLS (required by HTTPS pages), but
        // skip over it when looking for the port separator.
        std::size_t search_from = 0;
        const auto scheme_pos = text.find("://");
        if (scheme_pos != std::string::npos)
            search_from = scheme_pos + 3;

        auto colon = text.find(':', search_from);
        if (colon != std::string::npos)
        {
            host = text.substr(0, colon);
            std::string port_str = text.substr(colon + 1);
            try
            {
                int parsed = std::stoi(port_str);
                if (parsed <= 0 || parsed > 65535) return false;
                port = static_cast<uint16_t>(parsed);
            }
            catch (...)
            {
                return false;
            }
        }

        return !host.empty();
    }
}

MenuGameState::MenuGameState(Game* game) : GameState(game), serverPreview(&statusPacket)
{
    if(!blockbit_logo.loadFromFile("resources/textures/blockbit_logo.png")) throw std::runtime_error("Failed loading resources/textures/blockbit_logo.png");

    UIElement::ScreenRelative packsRelative   {{LEFT_X, PACKS_Y},    {LEFT_W, BTN_H}, UIElement::ScreenRelative::ScaleMode::Stretch};
    UIElement::ScreenRelative settingsRelative{{LEFT_X, SETTINGS_Y}, {LEFT_W, BTN_H}, UIElement::ScreenRelative::ScaleMode::Stretch};
    UIElement::ScreenRelative editorRelative  {{LEFT_X, EDITOR_Y},   {LEFT_W, BTN_H}, UIElement::ScreenRelative::ScaleMode::Stretch};
    UIElement::ScreenRelative profileRelative {{LEFT_X, ACCOUNT_Y},  {LEFT_W, BTN_H}, UIElement::ScreenRelative::ScaleMode::Stretch};
#ifndef __EMSCRIPTEN__
    UIElement::ScreenRelative quitRelative    {{LEFT_X, QUIT_Y},     {LEFT_W, BTN_H}, UIElement::ScreenRelative::ScaleMode::Stretch};
#endif

    std::filesystem::path savesPath = getWorldsPath();
    std::filesystem::create_directories(savesPath);
    worldList = WorldList(savesPath, game);

#ifndef __EMSCRIPTEN__
    quit = Button(quitRelative, bb::Color(156, 59, 59), "Quit", [this]()
    {
        this->show_exit_confirmation = true;
    });
    quit.updateScreenRelative(game->getWindow().getSize());
#endif

    settings = Button(settingsRelative, bb::Color(107, 107, 107), "Settings", [this]()
    {
        this->game->getSettingsWindow().show();
    });
    settings.updateScreenRelative(game->getWindow().getSize());

    structure_editor = Button(editorRelative, bb::Color(92, 104, 118), "Structure editor", [this]()
    {
        this->game->pushState(this, std::make_unique<StructureEditorGameState>(this->game));
    });
    structure_editor.updateScreenRelative(game->getWindow().getSize());

    packs = Button(packsRelative, bb::Color(79, 143, 199), "Packs", [this]()
    {
        this->show_pack_window = true;
    });
    packs.updateScreenRelative(game->getWindow().getSize());

    profile = Button(profileRelative, bb::Color(107, 107, 107), "Profile", [this]()
    {
        std::snprintf(this->profile_name_buf, sizeof(this->profile_name_buf), "%s", Account::username.c_str());
        this->show_profile_modal = true;
    });
    profile.updateScreenRelative(game->getWindow().getSize());

#ifndef __EMSCRIPTEN__
    backgroundTexture = generateBackground();
#endif

    bb::Music background_music = std::move(AssetManager::getMusic(AssetManager::MusicID::Dream));
    background_music.setVolume(25.0f);
    background_music.setLooping(true);
    game->jukebox.playMusic(background_music);
}

MenuGameState::~MenuGameState()
{
    cancelActiveProbe();
#ifndef __EMSCRIPTEN__
    if (probeThread.joinable()) probeThread.detach();
#endif

    game->jukebox.reset();
}

void MenuGameState::cancelActiveProbe()
{
    if (activeProbe) activeProbe->cancelled = true;
#ifdef __EMSCRIPTEN__
    if (probeClient)
    {
        probeClient->disconnect();
        probeClient.reset();
    }
    activeProbe.reset();
    probeElapsed = 0.0f;
    probeRequestSent = false;
#endif
}

void MenuGameState::beginProbe(const std::string& text)
{
    std::string host;
    uint16_t port = 0;
    if (!parseHostPort(text, host, port)) return;

    cancelActiveProbe();
#ifndef __EMSCRIPTEN__
    if (probeThread.joinable()) probeThread.detach();
#endif

    auto state = std::make_shared<ProbeState>();
    activeProbe = state;

#ifdef __EMSCRIPTEN__
    auto client = makeClientTransport();
    if (!client->connect(host, port))
    {
        std::cerr << "[ServerPreview] connect failed: " << client->getLastError() << '\n';
        activeProbe.reset();
        return;
    }
    probeClient = std::move(client);
    probeElapsed = 0.0f;
    probeRequestSent = false;
#else
    probeThread = std::thread([state, host, port]()
    {
        try
        {
            auto client = makeClientTransport();

            auto connect_deadline = std::chrono::steady_clock::now() + PROBE_CONNECT_TIMEOUT;
            if (!client->connect(host, port))
            {
                state->done = true;
                return;
            }
            while (!state->cancelled && !client->isConnected()
                   && std::chrono::steady_clock::now() < connect_deadline)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                client->poll();
            }
            if (state->cancelled || !client->isConnected())
            {
                client->disconnect();
                state->done = true;
                return;
            }

            client->send(serializePlainPacket(PacketType::StatusRequest), TransportLane::Control);

            auto deadline = std::chrono::steady_clock::now() + PROBE_RESPONSE_TIMEOUT;
            while (!state->cancelled && client->isConnected() && std::chrono::steady_clock::now() < deadline)
            {
                auto packets = client->poll();
                for (auto& received : packets)
                {
                    if (received.type != PacketType::StatusResponse) continue;

                    PacketReader reader(received.payload.data(), received.payload.size());
                    StatusResponsePacket response = deserializeStatusResponse(reader);

                    {
                        std::lock_guard<std::mutex> lock(state->mutex);
                        state->packet = std::move(response);
                    }
                    state->success = true;
                    state->done = true;
                    client->disconnect();
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }

            client->disconnect();
        }
        catch (const std::exception& e)
        {
            std::cerr << "[ServerPreview] probe failed: " << e.what() << '\n';
        }
        catch (...)
        {
            std::cerr << "[ServerPreview] probe failed: unknown exception\n";
        }
        state->done = true;
    });
#endif
}

void MenuGameState::handleEvent(const bb::Event& event)
{
    if (show_exit_confirmation || show_pack_window || show_profile_modal) return;

    worldList.handleEvent(event);
#ifndef __EMSCRIPTEN__
    quit.handleEvent(event);
#endif
    settings.handleEvent(event);
    structure_editor.handleEvent(event);
    packs.handleEvent(event);
    profile.handleEvent(event);
}

void MenuGameState::update(float dt)
{
    auto size = game->getWindow().getSize();

#ifndef __EMSCRIPTEN__
    quit.updateScreenRelative(size);
#endif
    settings.updateScreenRelative(size);
    structure_editor.updateScreenRelative(size);
    packs.updateScreenRelative(size);
    profile.updateScreenRelative(size);
    worldList.updateScreenRelative(size);

    worldList.position = {size.x * PANEL_X, size.y * PANEL_Y};
    worldList.size = {size.x * PANEL_W, size.y * PANEL_H};

    worldList.update(dt);
#ifndef __EMSCRIPTEN__
    quit.update(dt);
#endif
    settings.update(dt);
    structure_editor.update(dt);
    packs.update(dt);
    profile.update(dt);

#ifdef __EMSCRIPTEN__
    if (activeProbe && probeClient)
    {
        probeElapsed += dt;
        if (!probeRequestSent && probeClient->isConnected())
        {
            probeClient->send(serializePlainPacket(PacketType::StatusRequest), TransportLane::Control);
            probeRequestSent = true;
        }

        if (probeRequestSent)
        {
            for (auto& received : probeClient->poll())
            {
                if (received.type != PacketType::StatusResponse) continue;
                PacketReader reader(received.payload.data(), received.payload.size());
                activeProbe->packet = deserializeStatusResponse(reader);
                activeProbe->success = true;
                activeProbe->done = true;
                break;
            }
        }

        if ((!probeRequestSent && !probeClient->isConnecting()) || probeElapsed >= 4.0f)
        {
            if (!activeProbe->success.load())
            {
                const std::string error = probeClient->getLastError();
                std::cerr << "[ServerPreview] probe failed/timed out"
                          << (error.empty() ? "" : ": ") + error << '\n';
            }
            activeProbe->done = true;
        }

        if (activeProbe->done)
        {
            probeClient->disconnect();
            probeClient.reset();
        }
    }
#endif

    if (activeProbe && activeProbe->done)
    {
        if (activeProbe->success)
        {
            std::lock_guard<std::mutex> lock(activeProbe->mutex);
            statusPacket = activeProbe->packet;
            hasStatus = true;
        }
        activeProbe.reset();
#ifndef __EMSCRIPTEN__
        if (probeThread.joinable()) probeThread.detach();
#endif
    }

    std::string currentIp = worldList.getIpText();

    if (currentIp != lastIp)
    {
        lastIp = currentIp;
        ipDebounce = 0.0f;
        debouncePending = true;
        hasStatus = false;
        cancelActiveProbe();
    }
    else if (debouncePending)
    {
        ipDebounce += dt;
        if (ipDebounce >= IP_DEBOUNCE_SECONDS)
        {
            debouncePending = false;
            if (!currentIp.empty()) beginProbe(currentIp);
        }
    }

    bb::FloatRect preview_rect = worldList.serverPreviewArea();
    serverPreview.position = preview_rect.position;
    serverPreview.size = preview_rect.size;
    serverPreview.update(dt);
}

void MenuGameState::render(bb::RenderWindow& window)
{
    const float win_w = static_cast<float>(window.getSize().x);
    const float win_h = static_cast<float>(window.getSize().y);

    window.setView(bb::View(bb::FloatRect({0.0f, 0.0f}, {win_w, win_h})));

#ifdef __EMSCRIPTEN__
    renderSky(window, bb::Color(35, 75, 135), bb::Color(130, 185, 225));
#else
    bb::Sprite background(backgroundTexture);
    background.setPosition({0.0f, 0.0f});
    background.setScale
    (
        {
            win_w / background.getTexture()->getSize().x,
            win_h / background.getTexture()->getSize().y
        }
    );
    window.draw(background);
#endif

    // Top-left logo (matches mockup title position)
    bb::RectangleShape logo;
    logo.setTexture(&blockbit_logo);
    logo.setSize({static_cast<float>(blockbit_logo.getSize().x), static_cast<float>(blockbit_logo.getSize().y)});

    const float logoWidth = win_w * LOGO_W;
    const float factor = logoWidth / static_cast<float>(blockbit_logo.getSize().x);
    logo.setScale({factor, factor});
    logo.setPosition({win_w * LEFT_X, win_h * LOGO_Y});
    window.draw(logo);

    // Left menu buttons
    packs.render(window);
    settings.render(window);
    structure_editor.render(window);
    profile.render(window);
#ifndef __EMSCRIPTEN__
    quit.render(window);
#endif

    // Right Worlds / Servers panel
    worldList.render(window);
    if (hasStatus && worldList.multiplayerActive()) serverPreview.render(window);

    renderExitConfirmation();
    renderPackWindow();
    renderProfileModal();
}

void MenuGameState::renderExitConfirmation()
{
    if(!show_exit_confirmation) return;

    const bb::Vector2u window_size = game->getWindow().getSize();
    const ImVec2 size(360.0f, 140.0f);
    const ImVec2 position(
        (static_cast<float>(window_size.x) - size.x) * 0.5f,
        (static_cast<float>(window_size.y) - size.y) * 0.5f
    );

    ImGui::SetNextWindowPos(position, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize
                           | ImGuiWindowFlags_NoMove
                           | ImGuiWindowFlags_NoCollapse
                           | ImGuiWindowFlags_NoSavedSettings;

    bool open = true;
    if(ImGui::Begin("Quit", &open, flags))
    {
        const char* text = "Do you want to quit?";
        const ImVec2 text_size = ImGui::CalcTextSize(text);
        ImGui::SetCursorPosX((size.x - text_size.x) * 0.5f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8.0f);
        ImGui::TextUnformatted(text);

        ImGui::Dummy(ImVec2(0.0f, 12.0f));

        const float button_width = 110.0f;
        const float spacing = 20.0f;
        ImGui::SetCursorPosX((size.x - button_width * 2.0f - spacing) * 0.5f);

        ImGui::PushStyleColor(ImGuiCol_Button, platformColorToImGuiColor(bb::Color::Green));

        if(ImGui::Button("Yes", ImVec2(button_width, 0.0f)))
        {
            show_exit_confirmation = false;
            game->popState(this);
        }

        ImGui::PopStyleColor();


        ImGui::PushStyleColor(ImGuiCol_Button, platformColorToImGuiColor(bb::Color::Red));

        ImGui::SameLine(0.0f, spacing);
        if(ImGui::Button("No", ImVec2(button_width, 0.0f)))
        {
            show_exit_confirmation = false;
        }

        ImGui::PopStyleColor();
    }
    ImGui::End();

    if(!open) show_exit_confirmation = false;
}

void MenuGameState::renderPackWindow()
{
    if (!show_pack_window) return;

    const bb::Vector2u window_size = game->getWindow().getSize();
    const ImVec2 size(520.0f, 420.0f);
    const ImVec2 position(
        (static_cast<float>(window_size.x) - size.x) * 0.5f,
        (static_cast<float>(window_size.y) - size.y) * 0.5f
    );

    ImGui::SetNextWindowPos(position, ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);

    bool open = true;
    if (ImGui::Begin("Content Packs", &open,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
    {
        const auto& packs_list = gameRegistries().loaded_packs;
        ImGui::Text("%zu pack(s) loaded", packs_list.size());
        ImGui::Separator();

        for (const auto& p : packs_list)
        {
            bb::Texture* icon = nullptr;
            if (!p.icon_path.empty())
            {
                auto it = pack_icon_cache.find(p.id);
                if (it == pack_icon_cache.end())
                {
                    bb::Texture tex;
                    if (tex.loadFromFile(p.icon_path))
                    {
                        auto [ins, _] = pack_icon_cache.emplace(p.id, std::move(tex));
                        icon = &ins->second;
                    }
                }
                else icon = &it->second;
            }

            const float row_h = p.description.empty() ? 60.0f : 90.0f;
            ImGui::BeginChild(("##pack_" + p.id).c_str(),
                              ImVec2(0, row_h), true, ImGuiWindowFlags_NoScrollbar);
            if (icon)
            {
                ImGui::Image(static_cast<ImTextureID>(icon->getNativeHandle()), ImVec2(48.0f, 48.0f));
            }
            else
            {
                ImGui::Dummy(ImVec2(48.0f, 48.0f));
            }
            ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::Text("%s  v%s", p.id.c_str(), p.version.c_str());
            if (!p.description.empty())
                ImGui::TextWrapped("%s", p.description.c_str());
            ImGui::TextDisabled("hash: %016llx", static_cast<unsigned long long>(p.hash));
            ImGui::EndGroup();
            ImGui::EndChild();
        }
    }
    ImGui::End();

    if (!open) show_pack_window = false;
}

void MenuGameState::renderProfileModal()
{
    if (!show_profile_modal) return;

    const bb::Vector2u window_size = game->getWindow().getSize();
    const ImVec2 size(380.0f, 160.0f);
    const ImVec2 position(
        (static_cast<float>(window_size.x) - size.x) * 0.5f,
        (static_cast<float>(window_size.y) - size.y) * 0.5f
    );

    ImGui::SetNextWindowPos(position, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize
                                 | ImGuiWindowFlags_NoMove
                                 | ImGuiWindowFlags_NoCollapse
                                 | ImGuiWindowFlags_NoSavedSettings;

    bool open = true;
    if (ImGui::Begin("Player Profile", &open, flags))
    {
        ImGui::TextUnformatted("Username");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##profile_username", profile_name_buf, sizeof(profile_name_buf));
        ImGui::Dummy(ImVec2(0.0f, 10.0f));

        if (ImGui::Button("Save", ImVec2(110.0f, 0.0f)))
        {
            const std::string trimmed(profile_name_buf);
            if (!trimmed.empty()) Account::username = trimmed;
            show_profile_modal = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110.0f, 0.0f)))
        {
            show_profile_modal = false;
        }
    }
    ImGui::End();

    if (!open) show_profile_modal = false;
}

void MenuGameState::onObscured()
{
    GameState::onObscured();

    game->jukebox.reset();
}

void MenuGameState::onRevealed()
{
    GameState::onRevealed();

    worldList.refresh();
}
