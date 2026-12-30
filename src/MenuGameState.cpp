#include "../include/MenuGameState.hpp"
#include "../include/Game.hpp"
#include "../include/GameRegistries.hpp"
#include "../include/AssetManager.hpp"
#include "../include/Render.hpp"
#include "../include/Settings.hpp"
#include "../include/StructureEditorGameState.hpp"
#include "../include/TransportFactory.hpp"

#include <imgui.h>

#include <chrono>
#include <iostream>
#include <utility>

namespace
{
    constexpr float IP_DEBOUNCE_SECONDS = 0.5f;
#ifndef __EMSCRIPTEN__
    constexpr auto  PROBE_CONNECT_TIMEOUT = std::chrono::milliseconds(1500);
    constexpr auto  PROBE_RESPONSE_TIMEOUT = std::chrono::milliseconds(2500);
#endif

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


    UIElement::ScreenRelative packsRelative   {{0.015f, 0.72f}, {0.17f, 0.035f}, UIElement::ScreenRelative::ScaleMode::Stretch};
    UIElement::ScreenRelative editorRelative  {{0.015f, 0.77f}, {0.17f, 0.035f}, UIElement::ScreenRelative::ScaleMode::Stretch};
    UIElement::ScreenRelative settingsRelative{{0.015f, 0.82f}, {0.17f, 0.035f}, UIElement::ScreenRelative::ScaleMode::Stretch};
#ifndef __EMSCRIPTEN__
    UIElement::ScreenRelative quitRelative    {{0.015f, 0.87f}, {0.17f, 0.035f}, UIElement::ScreenRelative::ScaleMode::Stretch};
#endif

    std::filesystem::path savesPath = getWorldsPath();
    std::filesystem::create_directories(savesPath);
    worldList = WorldList(savesPath, game);

#ifndef __EMSCRIPTEN__
    quit = TextButton(quitRelative, "Quit", [this]()
    {
        this->show_exit_confirmation = true;
    });
    quit.setColors(bb::Color(210, 210, 210), bb::Color(230, 80, 80));
    quit.updateScreenRelative(game->getWindow().getSize());
#endif

    settings = TextButton(settingsRelative, "Settings", [this]()
    {
        this->game->getSettingsWindow().show();
    });
    settings.setColors(bb::Color(210, 210, 210), Settings::ui.main_color);
    settings.updateScreenRelative(game->getWindow().getSize());

    structure_editor = TextButton(editorRelative, "Structure editor", [this]()
    {
        this->game->pushState(this, std::make_unique<StructureEditorGameState>(this->game));
    });
    structure_editor.setColors(bb::Color(210, 210, 210), Settings::ui.main_color);
    structure_editor.updateScreenRelative(game->getWindow().getSize());

    packs = TextButton(packsRelative, "Packs", [this]()
    {
        this->show_pack_window = true;
    });
    packs.setColors(bb::Color(210, 210, 210), Settings::ui.main_color);
    packs.updateScreenRelative(game->getWindow().getSize());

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
    // Browser networking is callback driven and Emscripten pthreads are not
    // enabled. Keep the status probe in the game tick instead of creating a
    // worker thread while the user types an address.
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
            // Route through the same transport factory as a real join.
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
                // Drain any buffered messages/callbacks so the connection state
                // actually progresses while we wait for the data channel.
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
    worldList.handleEvent(event);
#ifndef __EMSCRIPTEN__
    quit.handleEvent(event);
#endif
    settings.handleEvent(event);
    structure_editor.handleEvent(event);
    packs.handleEvent(event);
}

void MenuGameState::update(float dt)
{
    auto size = game->getWindow().getSize();

    const float sidebarWidth = size.x * 0.20f;
    const float logoWidth = sidebarWidth * 0.80f;
    const float logoAspect = static_cast<float>(blockbit_logo.getSize().y) / static_cast<float>(blockbit_logo.getSize().x);
    const float logoHeight = logoWidth * logoAspect;
    const float logoBottom = size.y * 0.03f + logoHeight;

    accountSlotPosition = {sidebarWidth * 0.10f, logoBottom + size.y * 0.03f};
    accountSlotSize = {sidebarWidth * 0.80f, size.y * 0.06f};

#ifndef __EMSCRIPTEN__
    quit.updateScreenRelative(size);
#endif
    settings.updateScreenRelative(size);
    settings.setColors(bb::Color(210, 210, 210), Settings::ui.main_color);
    structure_editor.updateScreenRelative(size);
    structure_editor.setColors(bb::Color(210, 210, 210), Settings::ui.main_color);
    packs.updateScreenRelative(size);
    packs.setColors(bb::Color(210, 210, 210), Settings::ui.main_color);
    worldList.updateScreenRelative(size);

    worldList.position = {size.x * 0.75f, 0.0f};
    worldList.size = {size.x * 0.25f, static_cast<float>(size.y)};

    worldList.update(dt);
#ifndef __EMSCRIPTEN__
    quit.update(dt);
#endif
    settings.update(dt);
    structure_editor.update(dt);
    packs.update(dt);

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
    window.setView(bb::View(bb::FloatRect({0.0f, 0.0f}, {static_cast<float>(window.getSize().x), static_cast<float>(window.getSize().y)})));

#ifdef __EMSCRIPTEN__
    renderSky(window, bb::Color(35, 75, 135), bb::Color(130, 185, 225));
#else
    bb::Sprite background(backgroundTexture);
    background.setPosition({0.0f, 0.0f});
    background.setScale
    (
        {
            static_cast<float>(window.getSize().x) / background.getTexture()->getSize().x,
            static_cast<float>(window.getSize().y) / background.getTexture()->getSize().y
        }
    );
    window.draw(background);
#endif

    const float sidebarWidth = window.getSize().x * 0.20f;
    const float windowHeight = static_cast<float>(window.getSize().y);

    bb::RectangleShape sidebar({sidebarWidth, windowHeight});
    sidebar.setPosition({0.0f, 0.0f});
    const bb::Color main = Settings::ui.main_color;
    sidebar.setFillColor(bb::Color(10, 12, 18, 200));
    sidebar.setOutlineThickness(2.0f);
    sidebar.setOutlineColor(bb::Color(main.r, main.g, main.b, 120));
    window.draw(sidebar);

    bb::RectangleShape sidebarEdge({3.0f, windowHeight});
    sidebarEdge.setPosition({sidebarWidth, 0.0f});
    sidebarEdge.setFillColor(bb::Color(main.r, main.g, main.b, 180));
    window.draw(sidebarEdge);

    bb::RectangleShape logo;
    logo.setTexture(&blockbit_logo);
    logo.setSize({static_cast<float>(blockbit_logo.getSize().x), static_cast<float>(blockbit_logo.getSize().y)});

    const float logoWidth = sidebarWidth * 0.80f;
    const float factor = logoWidth / static_cast<float>(blockbit_logo.getSize().x);
    logo.setScale({factor, factor});
    logo.setPosition({sidebarWidth * 0.10f, windowHeight * 0.03f});
    window.draw(logo);

    worldList.render(window);

    if (hasStatus && worldList.multiplayerActive()) serverPreview.render(window);
    settings.render(window);
#ifndef __EMSCRIPTEN__
    quit.render(window);
#endif
    structure_editor.render(window);
    packs.render(window);


    float height = static_cast<float>(window.getSize().y);
    float center_x = static_cast<float>(window.getSize().x / 2);

    bb::Sprite logo_sprite(blockbit_logo);

    logo_sprite.setScale({(height * 0.25f) / static_cast<float>(blockbit_logo.getSize().y), (height * 0.25f) / static_cast<float>(blockbit_logo.getSize().y)});

    logo_sprite.setOrigin({logo_sprite.getLocalBounds().size.x / 2.0f, 0.0f});

    logo_sprite.setPosition({center_x, 0.0f});

    //window.draw(logo_sprite);

    account.performImGui(accountSlotPosition, accountSlotSize);

    renderExitConfirmation();
    renderPackWindow();    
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
            // Load the icon on first encounter — lazy so a pack without one
            // or a pack never viewed costs nothing.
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
