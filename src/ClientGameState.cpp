#include "../include/ClientGameState.hpp"

#include "../include/Game.hpp"
#include "../include/GameCommon.hpp"
#include "../include/Entity.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/RenderComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/StaminaComponent.hpp"
#include "../include/OxygenComponent.hpp"
#include "../include/HungerComponent.hpp"
#include "../include/InventoryComponent.hpp"
#include "../include/AssetManager.hpp"
#include "../include/Chunk.hpp"
#include "../include/GameRegistries.hpp"
#include "../include/PauseScreenState.hpp"
#include "../include/InputManager.hpp"
#include "../include/AnimationSystem.hpp"
#include "../include/Render.hpp"
#include "../include/RenderSystem.hpp"
#include "../include/LoopbackServerTransport.hpp"
#include "../include/CompositeServerTransport.hpp"
#include "../include/TransportFactory.hpp"
#include "../include/PhysicsSystem.hpp"
#include "../include/PhysicsComponent.hpp"
#include "../include/AnnouncementState.hpp"
#include "../include/World.hpp"
#include "../include/Climate.hpp"
#include "../include/NetworkInterpolationComponent.hpp"
#include "../include/LightningBoltComponent.hpp"
#include "../include/ChestView.hpp"
#include "../include/InventoryView.hpp"
#include "../include/FurnaceView.hpp"
#include "../include/CraftingView.hpp"
#include "../include/UpgradeView.hpp"
#include <unordered_set>
#include "../include/LocalAdminSession.hpp"
#include "../include/NetworkAdminSession.hpp"
#include "../include/Settings.hpp"

#include <iostream>
#include <algorithm>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <cstdlib>
#include <thread>
#include <cfloat>

namespace
{
    struct NotificationGlyph
    {
        std::string text;
        ImU32 color;
        float width;
        bool bold;
        bool whitespace;
        bool newline;
    };

    struct NotificationLine
    {
        std::vector<NotificationGlyph> glyphs;
        float width = 0.0f;
    };

    struct NotificationCard
    {
        uint8_t index;
        const Notification* notification;
        float alpha;
        std::vector<NotificationLine> lines;

        float height(float line_height, float padding) const
        {
            return std::max(line_height + padding * 2.0f,
                            static_cast<float>(lines.size()) * line_height + padding * 2.0f);
        }
    };

    std::size_t notificationUtf8Length(unsigned char lead)
    {
        if ((lead & 0x80) == 0x00) return 1;
        if ((lead & 0xE0) == 0xC0) return 2;
        if ((lead & 0xF0) == 0xE0) return 3;
        if ((lead & 0xF8) == 0xF0) return 4;
        return 1;
    }

    char notificationSecretGlyph(std::size_t index, int bucket)
    {
        static constexpr char charset[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!@#$%^&*?";
        uint32_t hash = static_cast<uint32_t>(index) * 2654435761u;
        hash ^= static_cast<uint32_t>(bucket) * 0x9E3779B1u;
        hash = (hash ^ (hash >> 16)) * 0x85EBCA6Bu;
        hash = (hash ^ (hash >> 13)) * 0xC2B2AE35u;
        hash ^= hash >> 16;
        return charset[hash % (sizeof(charset) - 1)];
    }

    std::vector<NotificationGlyph> makeNotificationGlyphs(
        const Notification& notification, ImFont* font, float font_size, float alpha)
    {
        std::vector<NotificationGlyph> glyphs;
        const auto segments = ChatUI::parseBBCode(notification.content, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        const int secret_bucket = static_cast<int>(ImGui::GetTime() * 15.0);
        std::size_t rainbow_index = 0;
        std::size_t secret_index = 0;

        for (const auto& segment : segments)
        {
            for (std::size_t pos = 0; pos < segment.text.size();)
            {
                const std::size_t length = std::min(
                    notificationUtf8Length(static_cast<unsigned char>(segment.text[pos])),
                    segment.text.size() - pos);
                std::string text;
                if (segment.secret)
                    text.push_back(notificationSecretGlyph(secret_index, secret_bucket));
                else
                    text.assign(segment.text, pos, length);

                ImVec4 color = segment.color;
                if (segment.rainbow)
                {
                    const float hue = static_cast<float>((rainbow_index * 25) % 360) / 360.0f;
                    ImGui::ColorConvertHSVtoRGB(hue, 1.0f, 1.0f, color.x, color.y, color.z);
                }
                color.w *= alpha;

                const bool newline = text == "\n";
                const bool whitespace = !newline && (text == " " || text == "\t");
                const ImVec2 measured = font->CalcTextSizeA(
                    font_size, FLT_MAX, 0.0f, text.data(), text.data() + text.size());
                glyphs.push_back({
                    std::move(text),
                    ImGui::ColorConvertFloat4ToU32(color),
                    newline ? 0.0f : measured.x,
                    segment.bold,
                    whitespace,
                    newline
                });

                if (segment.rainbow) ++rainbow_index;
                if (segment.secret) ++secret_index;
                pos += length;
            }
        }
        return glyphs;
    }

    std::vector<NotificationLine> wrapNotification(
        const std::vector<NotificationGlyph>& glyphs, float max_width)
    {
        std::vector<NotificationLine> lines(1);
        auto new_line = [&] { lines.emplace_back(); };
        auto add_glyph = [&](const NotificationGlyph& glyph)
        {
            lines.back().glyphs.push_back(glyph);
            lines.back().width += glyph.width;
        };

        for (std::size_t pos = 0; pos < glyphs.size();)
        {
            if (glyphs[pos].newline)
            {
                new_line();
                ++pos;
                continue;
            }
            if (glyphs[pos].whitespace)
            {
                if (lines.back().glyphs.empty())
                {
                    ++pos;
                    continue;
                }

                std::size_t whitespace_end = pos;
                while (whitespace_end < glyphs.size() && glyphs[whitespace_end].whitespace)
                    ++whitespace_end;
                float whitespace_width = 0.0f;
                for (std::size_t i = pos; i < whitespace_end; ++i)
                    whitespace_width += glyphs[i].width;

                std::size_t word_end = whitespace_end;
                float word_width = 0.0f;
                while (word_end < glyphs.size() && !glyphs[word_end].whitespace && !glyphs[word_end].newline)
                    word_width += glyphs[word_end++].width;

                if (lines.back().width + whitespace_width + word_width > max_width)
                {
                    new_line();
                }
                else
                {
                    for (; pos < whitespace_end; ++pos) add_glyph(glyphs[pos]);
                }
                continue;
            }

            std::size_t word_end = pos;
            float word_width = 0.0f;
            while (word_end < glyphs.size() && !glyphs[word_end].whitespace && !glyphs[word_end].newline)
                word_width += glyphs[word_end++].width;
            if (!lines.back().glyphs.empty() && lines.back().width + word_width > max_width)
                new_line();

            for (; pos < word_end; ++pos)
            {
                if (!lines.back().glyphs.empty() && lines.back().width + glyphs[pos].width > max_width)
                    new_line();
                add_glyph(glyphs[pos]);
            }
        }

        return lines;
    }
}

ClientGameState::ClientGameState(Game* game, std::filesystem::path world_path, uint16_t network_port, std::string nickname) : GameState(game)
{
    game->getWindow().setTitle(std::string("Blockbit - ") + (network_port == 0 ? "Singleplayer" : "Host"));

    this->identity = makeIdentityFromNickname(std::move(nickname));

    auto loopback_pair = makeLoopbackPair();
    
    if(network_port == 0)
    {
        local_server.emplace(world_path, std::move(loopback_pair.serverSide));
    }
    else
    {
        auto composite = std::make_unique<CompositeServerTransport>();
        composite->add(std::move(loopback_pair.serverSide));
        composite->add(makeServerTransport(network_port));

        local_server.emplace(world_path, std::move(composite));
        remote_address = "0.0.0.0:" + std::to_string(network_port);
        std::cerr << "[Server] Listening on port " << network_port << '\n';
    }

    startLocalServerThread();

    admin_panel = std::make_unique<ServerAdminPanel>(std::make_unique<LocalAdminSession>(&local_server.value()));

    transport = std::move(loopback_pair.clientSide);
    transport->connect("loopback", 0);
    transport->send(serializePacket(LoginPacket{this->identity}), TransportLane::Control);
    login_sent = true;

    was_connected = true;
    connect_attempted = true;

    chat_ui.assignChat(&chat);
    chat_ui.setOnSend([this](std::wstring message)
    {
        if (!transport || !transport->isConnected()) return;
        transport->send(serializePacket(ChatMessagePacket{std::move(message)}), TransportLane::Control);
    });

    // Slash-prefixed input in Console → server, so operator/requires_* checks
    // live only in GameServer::processIncoming. Local commands (max-fps etc.)
    // still run through the normal commandDatabase path in Console::update.
    game->getConsole().assignCommandRelay([this](const std::wstring& command)
    {
        if (!transport || !transport->isConnected()) return;
        transport->send(serializePacket(CommandMessagePacket{command}), TransportLane::Control);
    });
}

ClientGameState::ClientGameState(Game* game, std::string name, unsigned int seed, GenerationProperties generation_properties, uint16_t network_port, std::string nickname) : GameState(game)
{
    game->getWindow().setTitle(std::string("Blockbit - ") + (network_port == 0 ? "Singleplayer" : "Host"));

    this->identity = makeIdentityFromNickname(std::move(nickname));

    auto loopback_pair = makeLoopbackPair();

    
    if(network_port == 0)
    {
        local_server.emplace(name, seed, generation_properties, std::move(loopback_pair.serverSide));
    }
    else
    {
        auto composite = std::make_unique<CompositeServerTransport>();
        composite->add(std::move(loopback_pair.serverSide));
        composite->add(makeServerTransport(network_port));

        local_server.emplace(name, seed, generation_properties, std::move(composite));
        remote_address = "0.0.0.0:" + std::to_string(network_port);
        std::cerr << "[Server] Listening on port " << network_port << '\n';
    }

    startLocalServerThread();

    admin_panel = std::make_unique<ServerAdminPanel>(std::make_unique<LocalAdminSession>(&local_server.value()));

    transport = std::move(loopback_pair.clientSide);
    transport->connect("loopback", 0);
    transport->send(serializePacket(LoginPacket{this->identity}), TransportLane::Control);
    login_sent = true;

    was_connected = true;
    connect_attempted = true;

    chat_ui.assignChat(&chat);
    chat_ui.setOnSend([this](std::wstring message)
    {
        if (!transport || !transport->isConnected()) return;
        transport->send(serializePacket(ChatMessagePacket{std::move(message)}), TransportLane::Control);
    });

    // Slash-prefixed input in Console → server, so operator/requires_* checks
    // live only in GameServer::processIncoming. Local commands (max-fps etc.)
    // still run through the normal commandDatabase path in Console::update.
    game->getConsole().assignCommandRelay([this](const std::wstring& command)
    {
        if (!transport || !transport->isConnected()) return;
        transport->send(serializePacket(CommandMessagePacket{command}), TransportLane::Control);
    });
}

ClientGameState::ClientGameState(Game* game, const std::string& host, uint16_t port, std::string nickname) : GameState(game)
{
    game->getWindow().setTitle("Blockbit - Multiplayer");

    pending_host = host;
    pending_port = port;
    remote_address = host + ":" + std::to_string(port);
    this->identity = makeIdentityFromNickname(std::move(nickname));

    transport = makeClientTransport();

    admin_panel = std::make_unique<ServerAdminPanel>(std::make_unique<NetworkAdminSession>(transport.get()));

    chat_ui.assignChat(&chat);
    chat_ui.setOnSend([this](std::wstring message)
    {
        if (!transport || !transport->isConnected()) return;
        transport->send(serializePacket(ChatMessagePacket{std::move(message)}), TransportLane::Control);
    });

    game->getConsole().writeLine(L"[Client] Will attempt connection to " + std::wstring(remote_address.begin(), remote_address.end()));
}

ClientGameState::~ClientGameState()
{
    stopLocalServerThread();
    if (local_server)
    {
        try
        {
            local_server->saveWorld();
            syncPersistentStorage();
        }
        catch (const std::exception& exception)
        {
            std::cerr << "[Client] Failed saving local world on exit: " << exception.what() << '\n';
        }
    }
    if (transport) transport->disconnect();

    game->getWindow().setTitle("Blockbit");
    game->getConsole().assignWorld(nullptr);
    game->getConsole().assignCommandRelay({});
}

void ClientGameState::saveLocalWorld()
{
    if (!local_server) return;
    {
        std::lock_guard<std::mutex> lock(local_server_mutex);
        local_server->saveWorld();
    }
    syncPersistentStorage();
}

void ClientGameState::startLocalServerThread()
{
    if (!local_server) return;
    stop_local_server_thread.store(false);
    local_server_unrecoverable.store(false);
    local_server_thread = std::thread([this]
    {
        const float tick_step = local_server->getTickStep();
        const auto step = std::chrono::duration<float>(tick_step);
        auto next_tick = std::chrono::steady_clock::now();
        while (!stop_local_server_thread.load())
        {
            const auto now = std::chrono::steady_clock::now();
            if (now < next_tick)
                std::this_thread::sleep_until(next_tick);

            uint32_t max_ticks_per_frame = 0;
            {
                std::lock_guard<std::mutex> lock(local_server_mutex);
                max_ticks_per_frame = local_server->getMaxTicksPerFrame();
            }
            const auto max_backlog = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                step * static_cast<float>(max_ticks_per_frame));
            const auto after_wait = std::chrono::steady_clock::now();
            if (after_wait - next_tick > max_backlog)
                next_tick = after_wait;

            next_tick += std::chrono::duration_cast<std::chrono::steady_clock::duration>(step);
            bool unrecoverable = false;
            {
                std::lock_guard<std::mutex> lock(local_server_mutex);
                local_server->update(tick_step);
                while (local_server->consumeTickSprint() && !local_server->isUnrecoverable())
                    local_server->update(tick_step);
                unrecoverable = local_server->isUnrecoverable();
            }
            if (unrecoverable)
            {
                local_server_unrecoverable.store(true);
                break;
            }
            std::this_thread::sleep_until(next_tick);
        }
    });
}

void ClientGameState::stopLocalServerThread()
{
    stop_local_server_thread.store(true);
    if (local_server_thread.joinable()) local_server_thread.join();
}

bool ClientGameState::hasPlayerEntity() const
{
    if (!local_player_entity_id.has_value()) return false;

    return local_world.doesEntityExist(local_player_entity_id.value());
}

void ClientGameState::tryInitializePlayerUI()
{
    if (player_ui_initialized) return;
    if (!hasPlayerEntity()) return;

    auto& player_entity = local_world.getEntity(local_player_entity_id.value());

    if (!player_entity.hasComponent<TransformComponent>()) return;

    //health-bar

    player_ui_initialized = true;
}

void ClientGameState::sendSnapshotAck(uint64_t tick, bool request_full_state)
{
    pending_ack_tick = tick;
    pending_ack_request_full_state = request_full_state;
    flushPendingSnapshotAck();
}

void ClientGameState::flushPendingSnapshotAck()
{
    if (!transport || pending_ack_tick == 0) return;
    if (!transport->isConnected()) return;

    SnapshotAckPacket ack;
    ack.tick = pending_ack_tick;
    ack.request_full_state = pending_ack_request_full_state;
    if (transport->send(serializePacket(ack), TransportLane::Control))
    {
        if (pending_ack_tick > last_acked_tick) last_acked_tick = pending_ack_tick;
        pending_ack_tick = 0;
        pending_ack_request_full_state = false;
    }
}

void ClientGameState::resetSessionState()
{
    std::vector<UUID> ids;
    ids.reserve(local_world.getEntities().size());
    for (const auto& [id, entity] : local_world.getEntities())
    {
        (void)entity;
        ids.push_back(id);
    }
    for (UUID id : ids) local_world.removeEntity(id);

    prev_damage_flash.clear();
    content_view.reset();
    player_ui_initialized = false;
    local_player_entity_id.reset();
    my_entity_id = UUID();
    local_render_initialized = false;
    local_render_entity_id = UUID();
    local_render_from = {};
    local_render_to = {};
    pending_inputs.clear();
    last_input_seq_applied = 0;
    latest_tick = 0;
    last_acked_tick = 0;
    snapshots_received = 0;
    has_received_snapshot = false;
    render_tick_anchored = false;
    render_tick_clock = 0.0;
    pending_ack_tick = 0;
    pending_ack_request_full_state = false;
    awaiting_full_reset = false;
    login_sent = false;
    session_connect_elapsed = 0.0f;
    idle_empty_input_batches_remaining = 0;
    last_sent_cursor.reset();
    inputs.clear();
}

void ClientGameState::applySnapshot(const SnapshotPacket& snapshot)
{
    // Snapshots travel on the unreliable unordered realtime lane. Drop any
    // duplicate or out-of-order older snapshot before it can roll back
    // latest_tick, ACKs, or authoritative entity state. Still re-ACK the
    // current tick so the server can retire pending additions/removals when
    // its previous ACK was lost.
    if (snapshots_received > 0 && snapshot.tick <= latest_tick)
    {
        sendSnapshotAck(latest_tick, awaiting_full_reset);
        return;
    }

    latest_tick = snapshot.tick;
    ++snapshots_received;
    last_snapshot_received_at = std::chrono::steady_clock::now();
    has_received_snapshot = true;
    if (!isLocalSession())
    {
        reconnect_attempts = 0;
        reconnect_pending = false;
        error_message.clear();
    }

    if (snapshot.last_input_seq > last_input_seq_applied)
        last_input_seq_applied = snapshot.last_input_seq;

    // Anchor the render clock the first time we actually know the server's
    // tick number. Subsequent frames advance it by wall-clock dt.
    if (!render_tick_anchored)
    {
        render_tick_clock = static_cast<double>(latest_tick) - interpolationDelayTicks();
        render_tick_anchored = true;
    }

    local_world.dayTime = snapshot.dayTime;
    local_world.days = snapshot.days;
    local_world.weather = snapshot.weather;

    if (snapshot.full_reset)
    {
        std::vector<UUID> ids;
        ids.reserve(local_world.getEntities().size());
        for (const auto& [id, entity] : local_world.getEntities())
        {
            (void)entity;
            ids.push_back(id);
        }
        for (UUID id : ids) local_world.removeEntity(id);

        prev_damage_flash.clear();
        content_view.reset();
        player_ui_initialized = false;
    }

    bool need_full_state = false;

    for (const auto& [id, tag] : snapshot.new_entities)
    {
        const bool existed = local_world.doesEntityExist(id);
        const bool is_local = (local_player_entity_id == id);

        if (existed)
        {
            // Retried new_entities (previous snapshot ACK lost) must be
            // idempotent: merge init components into the live entity instead
            // of removing and recreating it. That preserves client-only
            // state (UI, open view, interpolation history) for the local
            // player and avoids visible pop-in.
            auto& entity = local_world.getEntity(id);
            Tag payload = tag;
            entity.applyClientInit(payload);

            if (!is_local && entity.hasComponent<TransformComponent>())
            {
                if (!entity.hasComponent<NetworkInterpolationComponent>())
                    entity.addComponent<NetworkInterpolationComponent>(NetworkInterpolationComponent{});
                const auto& transform = entity.getComponent<TransformComponent>();
                entity.getComponent<NetworkInterpolationComponent>().pushSample(
                    snapshot.tick, transform.position, transform.rotation);
            }
            continue;
        }

        Entity entity(id);
        Tag payload = tag;
        entity.deserializeFromClientInit(payload);

        // Trigger a screen flash the first time we see each lightning entity.
        // Not gated on viewer position — storms light up the whole sky.
        if (entity.hasComponent<LightningBoltComponent>())
        {
            lightning_flash = LIGHTNING_FLASH_DURATION;
        }

        // Seed interpolation for remote entities at their spawn position so
        // the very first "updated_entities" sample has something to lerp
        // FROM instead of being teleported into place by the size==1 branch
        // of NetworkInterpolationSystem.
        if (!is_local && entity.hasComponent<TransformComponent>())
        {
            entity.addComponent<NetworkInterpolationComponent>(NetworkInterpolationComponent{});
            const auto& transform = entity.getComponent<TransformComponent>();
            entity.getComponent<NetworkInterpolationComponent>().pushSample(
                snapshot.tick, transform.position, transform.rotation);
        }

        local_world.addEntity(std::move(entity));

        if (is_local)
        {
            player_ui_initialized = false;
            content_view.reset();
        }
    }

    for (const auto& [id, tag] : snapshot.updated_entities)
    {
        if (!local_world.doesEntityExist(id))
        {
            // We missed the full init for an entity the server considers
            // known. Ask for a full reset instead of silently dropping deltas
            // (which would leave an invisible/stale entity forever).
            need_full_state = true;
            continue;
        }

        auto& entity = local_world.getEntity(id);
        entity.applyUpdate(tag);

        if (local_player_entity_id != id && entity.hasComponent<TransformComponent>())
        {
            if (!entity.hasComponent<NetworkInterpolationComponent>())
                entity.addComponent<NetworkInterpolationComponent>(NetworkInterpolationComponent{});

            const auto& transform = entity.getComponent<TransformComponent>();
            entity.getComponent<NetworkInterpolationComponent>().pushSample(snapshot.tick, transform.position, transform.rotation);
        }
    }

    for (UUID id : snapshot.removed_entities)
    {
        if (!local_world.doesEntityExist(id)) continue;

        if (local_player_entity_id == id)
        {
            player_ui_initialized = false;
            content_view.reset();
        }
        local_world.removeEntity(id);
    }

    if (need_full_state)
        awaiting_full_reset = true;
    else if (snapshot.full_reset)
        awaiting_full_reset = false;

    // Reconcile the local player. applyUpdate above has already snapped its
    // TransformComponent/PhysicsComponent back to the server-authoritative
    // state for whatever tick produced this snapshot — now drop acknowledged
    // pending inputs and replay the rest so the visible position is a
    // forward-prediction, not a lag-behind correction.
    reconcileLocalPlayer();

    sendSnapshotAck(snapshot.tick, awaiting_full_reset);
}

void ClientGameState::reconcileLocalPlayer()
{
    if (!local_player_entity_id.has_value()) return;
    if (!local_world.doesEntityExist(local_player_entity_id.value())) return;

    // Drop acknowledged pending batches (seq <= last_input_seq_applied).
    while (!pending_inputs.empty() && pending_inputs.front().seq <= last_input_seq_applied)
    {
        pending_inputs.pop_front();
    }

    // Replay what's left: each entry is one tick's worth of inputs the server
    // hasn't yet processed. Mirror the server tick pipeline exactly —
    // update intent from the batch, convert intent -> force, integrate.
    // Without the explicit applyMoveIntent call between prediction and
    // physics, replayed ticks would integrate with zero force (intent lives
    // in the component now; it is NOT directly written into physics.force by
    // applyLocalPlayerInputPrediction) and the reconciled prediction would
    // drift behind the server.
    const float tick_step = 1.0f / static_cast<float>(tick_rate);
    auto& player_entity = local_world.getEntity(local_player_entity_id.value());

    for (const auto& batch : pending_inputs)
    {
        applyLocalPlayerInputPrediction(local_world, batch.inputs,
                                        local_player_entity_id.value(), tick_step, latest_tick);
        applyMoveIntent(local_world, local_player_entity_id.value(), tick_step, latest_tick);
        applyLocalPlayerStaminaPrediction(local_world, local_player_entity_id.value(), tick_step);
        stepEntityPhysics(player_entity, local_world, tick_step, latest_tick);
    }

    // Keep the sub-tick render target in sync with the corrected predicted
    // position so a reconciliation doesn't leave the sprite stuck one tick
    // behind until the next simulation tick.
    syncLocalPlayerRenderTarget();
}

namespace
{
    constexpr double LOCAL_RENDER_SNAP_DISTANCE = 4.0;

    bool localRenderJumped(const bb::Vector2<double>& a, const bb::Vector2<double>& b)
    {
        const double dx = a.x - b.x;
        const double dy = a.y - b.y;
        return dx * dx + dy * dy >
               LOCAL_RENDER_SNAP_DISTANCE * LOCAL_RENDER_SNAP_DISTANCE;
    }
}

void ClientGameState::syncLocalPlayerRenderTarget()
{
    if (!local_player_entity_id.has_value() ||
        !local_world.doesEntityExist(local_player_entity_id.value()))
    {
        local_render_initialized = false;
        local_render_entity_id = UUID();
        return;
    }

    auto& entity = local_world.getEntity(local_player_entity_id.value());
    if (!entity.hasComponent<TransformComponent>())
    {
        local_render_initialized = false;
        local_render_entity_id = UUID();
        return;
    }

    const auto position = entity.getComponent<TransformComponent>().position;
    if (!local_render_initialized ||
        !(local_render_entity_id == local_player_entity_id.value()) ||
        localRenderJumped(position, local_render_to))
    {
        local_render_from = position;
        local_render_to = position;
        local_render_entity_id = local_player_entity_id.value();
        local_render_initialized = true;
        return;
    }

    local_render_to = position;
}

void ClientGameState::captureLocalPlayerTickPosition()
{
    if (!local_player_entity_id.has_value() ||
        !local_world.doesEntityExist(local_player_entity_id.value()))
    {
        local_render_initialized = false;
        return;
    }

    auto& entity = local_world.getEntity(local_player_entity_id.value());
    if (!entity.hasComponent<TransformComponent>())
    {
        local_render_initialized = false;
        return;
    }

    const auto position = entity.getComponent<TransformComponent>().position;
    if (!local_render_initialized ||
        !(local_render_entity_id == local_player_entity_id.value()) ||
        localRenderJumped(position, local_render_to))
    {
        local_render_from = position;
        local_render_to = position;
        local_render_entity_id = local_player_entity_id.value();
        local_render_initialized = true;
        return;
    }

    local_render_from = local_render_to;
    local_render_to = position;
}

void ClientGameState::updateLocalPlayerRenderPosition()
{
    if (!local_render_initialized || !local_player_entity_id.has_value()) return;
    if (!local_world.doesEntityExist(local_player_entity_id.value())) return;

    auto& entity = local_world.getEntity(local_player_entity_id.value());
    if (!entity.hasComponent<TransformComponent>()) return;

    const float tick_step = 1.0f / static_cast<float>(std::max<uint16_t>(tick_rate, 1));
    const float alpha = std::clamp(since_last_tick / tick_step, 0.0f, 1.0f);

    auto& transform = entity.getComponent<TransformComponent>();
    transform.render_position = {
        local_render_from.x + (local_render_to.x - local_render_from.x) * alpha,
        local_render_from.y + (local_render_to.y - local_render_from.y) * alpha
    };
}

void ClientGameState::processIncoming()
{
    if (!transport) return;

    std::vector<ReceivedPacket> packets;
    try { packets = transport->poll(); }
    catch (const std::bad_alloc&) { error_message = "Out of memory"; connection_failed = true; return; }

    for (auto& packet : packets)
    {
        try
        {
            PacketReader reader(packet.payload.data(), packet.payload.size());

            switch (packet.type)
            {
                case PacketType::Initialization:
                {
                    auto init = deserializeInitialization(reader);

                    tick_rate = init.tick_rate;

                    break;
                }
                case PacketType::PackList:
                {
                    auto list = deserializePackList(reader);
                    const auto& loaded = gameRegistries().loaded_packs;
                    std::size_t mismatches = 0;
                    std::unordered_set<std::string> server_pack_ids;

                    for (const auto& server_pack : list.packs)
                    {
                        server_pack_ids.insert(server_pack.id);
                        const LoadedPackSummary* local = nullptr;
                        for (const auto& p : loaded)
                            if (p.id == server_pack.id) { local = &p; break; }

                        if (!local)
                        {
                            std::cerr << "[Client] PackList: missing pack '"
                                      << server_pack.id << "' required by server\n";
                            ++mismatches;
                            continue;
                        }
                        if (local->hash != server_pack.hash)
                        {
                            std::cerr << "[Client] PackList: pack '" << server_pack.id
                                      << "' hash mismatch (server "
                                      << std::hex << server_pack.hash
                                      << " / local " << local->hash << std::dec
                                      << ", versions server=" << server_pack.version
                                      << " local=" << local->version << ")\n";
                            ++mismatches;
                        }
                    }

                    for (const auto& local : loaded)
                    {
                        if (!server_pack_ids.contains(local.id))
                        {
                            std::cerr << "[Client] PackList: extra local pack '"
                                      << local.id << "' is not loaded by the server\n";
                            ++mismatches;
                        }
                    }

                    if (mismatches > 0)
                    {
                        std::cerr << "[Client] " << mismatches
                                  << " pack mismatch(es) — disconnecting.\n";
                        if (transport) transport->disconnect();
                    }
                    else
                    {
                        std::cout << "[Client] PackList OK — "
                                  << list.packs.size() << " packs match\n";
                    }
                    break;
                }
                case PacketType::RegistrySync:
                {
                    // The server's registry map is authoritative for this
                    // connection. Until runtime ID remapping is supported,
                    // reject a client whose local map differs instead of
                    // letting subsequent chunk and inventory packets use
                    // incompatible IDs.
                    auto sync = deserializeRegistrySync(reader);
                    const auto& reg = gameRegistries();
                    std::size_t mismatches = 0;

                    auto validate = [&](const char* kind,
                                        const std::vector<RegistrySyncPacket::Entry>& entries,
                                        const auto& local)
                    {
                        std::unordered_set<RegistryKey> server_keys;
                        for (const auto& e : entries)
                        {
                            if (!server_keys.insert(e.key).second)
                            {
                                std::cerr << "[Client] RegistrySync: duplicate "
                                          << kind << " key '" << e.key << "'\n";
                                ++mismatches;
                                continue;
                            }
                            auto local_id = local.find(e.key);
                            if (!local_id.has_value())
                            {
                                std::cerr << "[Client] RegistrySync: missing " << kind
                                          << " key '" << e.key << "' locally\n";
                                ++mismatches;
                            }
                        }

                        std::size_t local_count = 0;
                        for (RuntimeID id = 0; id < local.size(); ++id)
                        {
                            if (!local.contains(id)) continue;
                            ++local_count;
                            if (!server_keys.contains(local.keyOf(id)))
                            {
                                std::cerr << "[Client] RegistrySync: local " << kind
                                          << " key '" << local.keyOf(id)
                                          << "' is absent from server registry\n";
                                ++mismatches;
                            }
                        }
                        if (local_count != entries.size())
                        {
                            std::cerr << "[Client] RegistrySync: " << kind
                                      << " registry size differs (server " << entries.size()
                                      << " / local " << local_count << ")\n";
                            ++mismatches;
                        }
                    };

                    validate("block", sync.blocks, reg.blocks);
                    validate("item",  sync.items,  reg.items);

                    if (mismatches == 0)
                    {
                        std::cout << "[Client] RegistrySync OK — "
                                  << sync.blocks.size() << " blocks, "
                                  << sync.items.size()  << " items\n";
                    }
                    else
                    {
                        std::cerr << "[Client] RegistrySync found " << mismatches
                                  << " mismatch(es) — disconnecting before world data is applied.\n";
                        if (transport) transport->disconnect();
                    }

                    break;
                }
                case PacketType::Chunk:
                {
                    auto initialization = deserializeChunk(reader);

                    auto& chunk = local_world.getChunks()[initialization.chunk.chunk_position];
                    chunk = initialization.chunk;

                    chunk.meshDirty = true;
                    local_world.getChunkMeshes()[initialization.chunk.chunk_position].built = false;
                    initialized = true;

                    break;
                }
                case PacketType::Snapshot:
                {
                    auto snapshot = deserializeSnapshot(reader);
                    applySnapshot(snapshot);

                    break;
                }
                case PacketType::BlockUpdate:
                {
                    auto block_update = deserializeBlockUpdate(reader);
                    Block old_block = local_world.getBlock(block_update.position.x, block_update.position.y);
                    local_world.setBlock(block_update.position, block_update.block);

                    // Client-predicted block-change effects — no extra wire cost,
                    // the BlockUpdate packet is already in flight. Break (solid→Air)
                    // spawns a fragment burst of the broken block's texture; a
                    // small Air→solid puff hints at placement.
                    if (old_block.id != block_update.block.id)
                    {
                        bb::Vector2<double> world_pos{
                            static_cast<double>(block_update.position.x) + 0.5,
                            static_cast<double>(block_update.position.y) + 0.5
                        };

                        if (block_update.block.id == Blocks::Air && old_block.id != Blocks::Air)
                        {
                            ParticleSpawnParams params;
                            params.effect   = ParticleEffect::BlockDust;
                            params.position = world_pos;
                            params.count    = 10;
                            params.spread   = 2.0f;
                            params.block_id = old_block.id;
                            particles.spawn(params);
                        }
                        else if (old_block.id == Blocks::Air && block_update.block.id != Blocks::Air)
                        {
                            ParticleSpawnParams params;
                            params.effect   = ParticleEffect::BlockDust;
                            params.position = world_pos;
                            params.count    = 4;
                            params.spread   = 1.0f;
                            params.block_id = block_update.block.id;
                            particles.spawn(params);
                        }
                    }
                    break;
                }
                case PacketType::Track:
                {
                    auto spawn = deserializeTrack(reader);
                    my_entity_id = spawn.id;
                    local_player_entity_id = my_entity_id;
                    local_render_initialized = false;
                    local_render_entity_id = UUID();
                    break;
                }
                case PacketType::StopTracking:
                {
                    local_player_entity_id = std::nullopt;
                    my_entity_id = UUID();
                    local_render_initialized = false;
                    local_render_entity_id = UUID();
                    player_ui_initialized = false;
                    content_view.reset();
                    break;
                }
                case PacketType::ChatMessage:
                {
                    auto message = deserializeChatMessage(reader);
                    chat.pushMessage(message.message);
                    // Mirror to the in-game console so the player sees it even
                    // if the chat panel is hidden — matters most for
                    // kick/ban/disconnect notifications fired just before the
                    // connection closes.
                    game->getConsole().writeLine(message.message);
                    break;
                }
                case PacketType::NotificationOverride:
                {
                    const auto notification = deserializeNotificationOverride(reader);
                    if (auto content = notifications.receive(notification.notification))
                        game->getConsole().writeLine(stringToWstring(*content));
                    break;
                }
                case PacketType::OpenView:
                {
                    auto open = deserializeOpenView(reader);

                    content_view.reset();

                    switch (open.type)
                    {
                        case ViewType::Chest:
                            content_view = std::make_unique<ClientChestView>();
                            break;
                        case ViewType::Inventory:
                            content_view = std::make_unique<ClientInventoryView>();
                            break;
                        case ViewType::Furnace:
                            content_view = std::make_unique<ClientFurnaceView>();
                            break;
                        case ViewType::Crafting:
                            content_view = std::make_unique<ClientCraftingView>();
                            break;
                        case ViewType::Upgrade:
                            content_view = std::make_unique<ClientUpgradeView>();
                            break;
                    }

                    break;
                }
                case PacketType::CloseView:
                {
                    (void)deserializeCloseView(reader);
                    content_view.reset();
                    break;
                }
                case PacketType::SetContent:
                {
                    auto set_content = deserializeSetContent(reader);
                    if (content_view)
                    {
                        content_view->handleContentUpdate(SetContentData{set_content.target, std::move(set_content.payload)});
                    }
                    break;
                }
                case PacketType::AdminResponse:
                {
                    if (admin_panel) admin_panel->onAdminResponsePacket(reader);
                    break;
                }
                case PacketType::ParticleBurst:
                {
                    auto burst = deserializeParticleBurst(reader);
                    ParticleSpawnParams params;
                    params.effect   = static_cast<ParticleEffect>(burst.effect);
                    params.position = burst.position;
                    params.count    = burst.count;
                    params.spread   = burst.spread;
                    params.block_id = burst.arg;
                    particles.spawn(params);
                    break;
                }
                case PacketType::Input:
                    break;
                default:
                    break;
            }
        }
        catch (const std::bad_alloc&)
        {
            std::cerr << "[Client] bad_alloc decoding packet\n";
            error_message = "Out of memory";
            connection_failed = true;
            return;
        }
        catch (const std::exception& exception)
        {
            std::cerr << "[Client] Bad packet: " << exception.what() << '\n';
        }
    }
}

void ClientGameState::updateViewTransform()
{
    bb::Vector2<double> base_center{0.0, 0.0};
    bool have_player = hasPlayerEntity();

    if (free_camera)
    {
        base_center = free_camera_position;
    }
    else if (have_player)
    {
        base_center = local_world.getEntity(local_player_entity_id.value())
                          .getComponent<TransformComponent>()
                          .renderCenter();
    }
    else
    {
        camera = base_center;
        view_scale = 1.0f;
        return;
    }

    double scale = 1.0;
    bb::Vector2<double> shift{0.0, 0.0};

#ifndef __ANDROID__
    // Zoom-out so you can see what's being pointed at past your reach: when the
    // cursor leaves the reach ring (dig/attack distance + 1) the view scales up
    // toward the cursor direction while the opposite edge stays anchored. Base
    // view center is used to compute cursor world coords so successive frames
    // don't feed shifted-camera values back into the distance calculation.
    // Disabled on Android: the touch overlay delivers the cursor directly in
    // world coords, so there's no "past-reach" mouse pointer to chase.
    bb::Vector2u win = game->getWindow().getSize();
    if (Settings::render.reach_zoom_enabled && !free_camera && have_player && !content_view && win.x > 0 && win.y > 0)
    {
        auto& player_transform = local_world.getEntity(local_player_entity_id.value()).getComponent<TransformComponent>();
        bb::Vector2<double> player_center = player_transform.renderCenter();

        double unit = static_cast<double>(win.y) / static_cast<double>(WORLD_UNIT_SIZE_FACTOR);
        bb::Vector2i mouse = bb::Mouse::getPosition(game->getWindow());

        double offset_x = (static_cast<double>(mouse.x) - static_cast<double>(win.x) * 0.5) / unit;
        double offset_y = (static_cast<double>(win.y) * 0.5 - static_cast<double>(mouse.y)) / unit;
        bb::Vector2<double> cursor_world{base_center.x + offset_x, base_center.y + offset_y};

        double dx = cursor_world.x - player_center.x;
        double dy = cursor_world.y - player_center.y;
        double distance = std::sqrt(dx * dx + dy * dy);

        constexpr double REACH_RADIUS = 4.0 + 1.0;
        double strength = static_cast<double>(Settings::render.reach_zoom_scale);

        if (distance > REACH_RADIUS && strength > 0.0)
        {
            double overshoot_ratio = (distance - REACH_RADIUS) / REACH_RADIUS;
            scale = 1.0 + overshoot_ratio * strength;

            double half_w_world = static_cast<double>(win.x) * 0.5 / unit;
            double half_h_world = static_cast<double>(win.y) * 0.5 / unit;
            double inv_dist = 1.0 / distance;

            shift.x = (dx * inv_dist) * (scale - 1.0) * half_w_world;
            shift.y = (dy * inv_dist) * (scale - 1.0) * half_h_world;
        }
    }

#endif

    camera = base_center + shift;
    view_scale = static_cast<float>(scale);
}

void ClientGameState::sendTickInputs(bool poll_inputs)
{
    if (!transport || !transport->isConnected()) return;
    if (my_entity_id == UUID()) return;

    if (poll_inputs && !free_camera)
    {
        auto polled = getInputs(local_world, camera, game->getWindow());
        inputs.insert(inputs.end(), std::make_move_iterator(polled.begin()), std::make_move_iterator(polled.end()));

        auto touch_frame = touch_overlay.collectFrameInputs();
        inputs.insert(inputs.end(),
                      std::make_move_iterator(touch_frame.begin()),
                      std::make_move_iterator(touch_frame.end()));

        auto gamepad_frame = gamepad.collectTickInputs();
        inputs.insert(inputs.end(),
                      std::make_move_iterator(gamepad_frame.begin()),
                      std::make_move_iterator(gamepad_frame.end()));
    }

    const float tick_step = 1.0f / static_cast<float>(tick_rate);

    const bool has_inputs = !inputs.empty();
    if (has_inputs)
    {
        idle_empty_input_batches_remaining = 4;
    }
    else if (pending_inputs.empty() && idle_empty_input_batches_remaining == 0)
    {
        // Truly idle and already acknowledged by the server — keep local
        // prediction updated (clears move_intent / regens stamina) without
        // spamming empty InputPackets at tick_rate.
        if (local_player_entity_id.has_value() && local_world.doesEntityExist(local_player_entity_id.value()))
        {
            applyLocalPlayerInputPrediction(local_world, inputs,
                                            local_player_entity_id.value(), tick_step, latest_tick);
        }
        return;
    }
    else if (idle_empty_input_batches_remaining > 0)
    {
        --idle_empty_input_batches_remaining;
    }

    const uint64_t seq = next_input_seq++;

    // Keep an authoritative copy of this tick's inputs so applySnapshot can
    // replay them after a reconciliation. Must happen BEFORE applying the
    // prediction locally, otherwise a snapshot that arrives this same tick
    // would see a partial state.
    pending_inputs.push_back(PendingInputBatch{seq, inputs});

    // Bound pending_inputs to a sane window so a long network stall can't
    // grow it without end. 240 batches at 120 Hz = 2 s of unack'd inputs,
    // comfortably beyond the HARD_CAP+drain window on the server side.
    while (pending_inputs.size() > 240) pending_inputs.pop_front();

    // Client-side prediction: apply this tick's forces on the local player.
    // The actual integration happens in onTick via stepEntityPhysics so that
    // physics advances even while chat/view-open keeps us from polling inputs.
    if (local_player_entity_id.has_value() && local_world.doesEntityExist(local_player_entity_id.value()))
    {
        applyLocalPlayerInputPrediction(local_world, pending_inputs.back().inputs,
                                        local_player_entity_id.value(), tick_step, latest_tick);
    }

    InputPacket packet;
    packet.id = my_entity_id;
    packet.seq = seq;
    packet.inputs = std::move(inputs);
    inputs.clear();

    transport->send(serializePacket(packet), TransportLane::Control);
}

static void drainViewEventsAndSend(ClientView* view, ClientTransport* transport)
{
    if (!view || !transport || !transport->isConnected()) return;

    auto events = view->drainPendingEvents();
    for (auto& event_data : events)
    {
        ViewEventPacket packet;
        packet.sender  = event_data.sender;
        packet.action  = event_data.action;
        packet.payload = std::move(event_data.payload);

        transport->send(serializePacket(packet), TransportLane::Control);
    }
}

void ClientGameState::onTick(float tick_step)
{
    if (acceptsPlayerInput())
    {
        if (transport && transport->isConnected())
        {
            sendTickInputs();
        }
    }
    else
    {
        inputs.clear();
        // Opening chat / a pause while moving used to stop polling inputs
        // without telling the server, leaving the last move_intent latched.
        // Flush a neutral batch (still bounded by the idle burst counter) so
        // both sides stop together.
        if (transport && transport->isConnected() && my_entity_id != UUID() &&
            idle_empty_input_batches_remaining > 0)
        {
            sendTickInputs(false);
        }
    }

    // Local player physics runs here — NOT inside PhysicsSystem's iteration
    // (which skips this entity). Having a single integration site makes
    // prediction + replay coherent: sendTickInputs updates the player's
    // move intent, applyMoveIntent translates intent -> force, stamina
    // prediction mirrors the server's StaminaSystem, and stepEntityPhysics
    // integrates. applySnapshot's reconcile replays the same sequence. Done
    // every tick so gravity/velocity keep advancing even when
    // acceptsPlayerInput is false (chat, pause, view open) and movement
    // stays continuous across ticks where no input batch was built this
    // frame — same continuity the server now has via its own
    // applyMoveIntent call.
    if (local_player_entity_id.has_value() && local_world.doesEntityExist(local_player_entity_id.value()))
    {
        auto& player_entity = local_world.getEntity(local_player_entity_id.value());
        applyMoveIntent(local_world, local_player_entity_id.value(), tick_step, latest_tick);
        applyLocalPlayerStaminaPrediction(local_world, local_player_entity_id.value(), tick_step);
        stepEntityPhysics(player_entity, local_world, tick_step, latest_tick);
    }

    captureLocalPlayerTickPosition();

    drainViewEventsAndSend(content_view.get(), transport.get());

    if (local_server_unrecoverable.load())
    {
        server_unrecoverable = true;
        return;
    }

}

void ClientGameState::handleEvent(const bb::Event& event)
{
    bool chat_was_active = chat_ui.isActive();
    chat_ui.handleEvent(event);
    if (chat_was_active && !chat_ui.isActive())
    {
        chat_close_cooldown = 0.3f;
    }

    if (chat_ui.isActive()) return;

    if (content_view)
    {
        if (auto key = event.getIf<bb::Event::KeyPressed>())
        {
            if (key->code == bb::Keyboard::Key::Escape || key->code == bb::Keyboard::Key::E)
            {
                if (transport && transport->isConnected())
                {
                    transport->send(serializePacket(CloseViewPacket{}), TransportLane::Control);
                }
                content_view.reset();
                view_close_cooldown = 0.3f;
                return;
            }
        }

        content_view->handleEvent(event);
        return;
    }

    if (auto key = event.getIf<bb::Event::KeyPressed>())
    {
        if (!chat_was_active && key->code == bb::Keyboard::Key::T)
        {
            chat_ui.open();
            return;
        }

        // Escape (and Android's hardware back, which SDL maps to Escape)
        // opens the pause menu. Also covered by the polling path below for
        // desktop key-hold ergonomics, but the event path is required on
        // Android where Back fires once per press.
        if (key->code == bb::Keyboard::Key::Escape &&
            view_close_cooldown <= 0.0f &&
            !chat_ui.isActive())
        {
            game->pushState(this, std::make_unique<PauseScreenState>(game, this));
            return;
        }

        if (key->code == bb::Keyboard::Key::F1)
        {
            hide_ui = !hide_ui;
        }
        else if (key->code == bb::Keyboard::Key::F2)
        {
            pending_screenshot = true;
        }
        else if (key->code == bb::Keyboard::Key::F9)
        {
            local_world.getChunkMeshes().clear();
            for (auto& [chunk_position, chunk] : local_world.getChunks())
            {
                chunk.meshDirty = true;
            }
            std::cout << "[Client] Cleared chunk meshes; they will be regenerated.\n";
        }
    }

    if(event.is<bb::Event::Resized>())
    {
        local_world.getChunkMeshes().clear();
    }


    bb::View game_view({0.0f, 0.0f}, {static_cast<float>(game->getWindow().getSize().x), static_cast<float>(game->getWindow().getSize().y)});
    game_view.setSize({game_view.getSize().x, -game_view.getSize().y});
    game->getWindow().setView(game_view);

#ifndef __ANDROID__
    // On desktop the mouse drives ATTACK_START / USE_START. On Android the
    // very same event stream contains synthesized mouse clicks (translated
    // from touches by Game::processEvent) so that menu widgets work — but
    // routing those through getInputsFromEvent would make every world tap
    // fire ATTACK_START. The touch overlay below handles gameplay inputs.
    auto new_inputs = ::getInputsFromEvent(event, camera, game->getWindow());
    inputs.insert(inputs.end(), std::make_move_iterator(new_inputs.begin()), std::make_move_iterator(new_inputs.end()));
#endif

    // Mobile touch controls parse the same event stream and append to the
    // same inputs vector. collectFrameInputs() runs below in update() for
    // held events (joystick direction, held jump); one-shot presses go
    // through here via handleEvent.
    touch_overlay.handleEvent(event, game->getWindow());

    if(local_server.has_value()) rcon.handleEvent(event);
    if (admin_panel)
    {
        std::lock_guard<std::mutex> lock(local_server_mutex);
        admin_panel->handleEvent(event);
    }
}

void ClientGameState::onAppSuspended()
{
    GameState::onAppSuspended();
}

void ClientGameState::onAppResumed()
{
    GameState::onAppResumed();

    if (isLocalSession() || connection_failed) return;
    if (!transport || !transport->isConnected()) return;
    if (latest_tick == 0) return;

    // The browser/app may have been suspended long enough for realtime
    // snapshots to be dropped and interpolation history to go stale. Ask the
    // server for a fresh full baseline instead of waiting for a timeout.
    awaiting_full_reset = true;
    sendSnapshotAck(latest_tick, true);
}

void ClientGameState::update(float dt)
{
    notifications.update(dt);

    if (isLocalSession())
    {
        persistent_save_sync_elapsed += dt;
        if (persistent_save_sync_elapsed >= 15.0f)
        {
            persistent_save_sync_elapsed = 0.0f;
            syncPersistentStorage();
        }
    }

    if (server_unrecoverable)
    {
        std::string title = "Server crashed";
        std::string reason = "Reason: too many consecutive tick exceptions";
        std::string hint = "Press ESC to go back";

        Game* temp_game = game;
        stopLocalServerThread();
        local_server.reset();
        game->popState(this);

        game->pushState(this, std::make_unique<AnnouncementState>(temp_game, title + '\n' + reason + '\n' + hint));

        return;
    }

    if (connection_failed)
    {
        resetSessionState();

        std::string title = was_connected ? "Disconnected" : "Cannot connect to server";
        std::string detail = remote_address.empty() ? "" : remote_address;
        std::string reason = error_message.empty() ? "" : ("Reason: " + error_message);
        std::string hint = "Press ESC to go back";

        Game* temp_game = game;
        game->popState(this);

        game->pushState(this, std::make_unique<AnnouncementState>(temp_game, title + '\n' + detail + '\n' + reason + '\n' + hint));

        return;
    }

    chat_ui.update(dt);
    if (chat_close_cooldown > 0.0f) chat_close_cooldown -= dt;
    if (view_close_cooldown > 0.0f) view_close_cooldown -= dt;

    if (!isLocalSession())
    {
        try
        {
            if (reconnect_pending)
            {
                reconnect_timer -= dt;
                if (reconnect_timer > 0.0f) return;
                reconnect_pending = false;
            }

            if (!connect_attempted && !connection_failed)
            {
                connect_attempted = true;
                error_message.clear();
                session_connect_elapsed = 0.0f;
                if (!transport->connect(pending_host, pending_port))
                {
                    error_message = transport->getLastError();
                    if (error_message.empty()) error_message = "Connection failed";

                    if (reconnect_attempts < MAX_RECONNECT_ATTEMPTS)
                    {
                        ++reconnect_attempts;
                        reconnect_pending = true;
                        reconnect_timer = RECONNECT_DELAY_SECONDS * reconnect_attempts;
                        connect_attempted = false;
                        std::cerr << "[Client] connect failed (" << error_message
                                  << "), retry " << reconnect_attempts << '/'
                                  << MAX_RECONNECT_ATTEMPTS << '\n';
                        return;
                    }

                    connection_failed = true;
                    std::cerr << "[Client] connect failed: " << error_message << '\n';
                    return;
                }
                was_connected = true;
                session_connect_elapsed = 0.0f;
                std::cerr << "[Client] connect initiated to " << remote_address << '\n';
            }

            if (was_connected && !login_sent && transport->isConnected())
            {
                if (transport->send(serializePacket(LoginPacket{identity}), TransportLane::Control))
                {
                    login_sent = true;
                    std::cerr << "[Client] Sent Login as \"" << identity.display_name << "\"\n";
                }
            }

            if (was_connected && !has_received_snapshot)
            {
                session_connect_elapsed += std::min(dt, 1.0f);
                if (session_connect_elapsed > HANDSHAKE_TIMEOUT_SECONDS)
                {
                    if (error_message.empty())
                        error_message = "Timed out waiting for server handshake";
                    std::cerr << "[Client] handshake timeout after "
                              << session_connect_elapsed << "s\n";
                    transport->disconnect();
                }
            }

            // isConnecting() carves out the async-handshake window;
            // the sync loopback transport keeps returning false here
            // so their failure behaviour is unchanged.
            if (!connection_failed && was_connected
                && !transport->isConnected() && !transport->isConnecting())
            {
                if (error_message.empty())
                {
                    error_message = transport->getLastError();
                    if (error_message.empty()) error_message = "Disconnected from server";
                }

                if (reconnect_attempts < MAX_RECONNECT_ATTEMPTS)
                {
                    ++reconnect_attempts;
                    std::cerr << "[Client] connection lost (" << error_message
                              << "), reconnect " << reconnect_attempts << '/'
                              << MAX_RECONNECT_ATTEMPTS << '\n';
                    transport->disconnect();
                    const std::string saved_error = error_message;
                    resetSessionState();
                    error_message = saved_error;
                    was_connected = false;
                    connect_attempted = false;
                    reconnect_pending = true;
                    reconnect_timer = RECONNECT_DELAY_SECONDS * reconnect_attempts;
                    return;
                }

                connection_failed = true;
            }

            if (connection_failed) return;
        }
        catch (const std::bad_alloc&)
        {
            std::cerr << "[Client] bad_alloc in update\n";
            connection_failed = true;
            error_message = "Out of memory while updating";
            return;
        }
        catch (const std::exception& exception)
        {
            std::cerr << "[Client] exception in update: " << exception.what() << '\n';
            connection_failed = true;
            error_message = exception.what();
            return;
        }
    }

    // Retry an ACK that could not be handed to the transport earlier (for
    // example right around a reconnect or while the control channel was
    // backpressured).
    if (transport)
    {
        try { flushPendingSnapshotAck(); }
        catch (const std::exception&) {}
    }

    // Drain transport packets once per rendered frame, independently of the
    // fixed simulation tick. Snapshot arrival must not wait for the next
    // client tick (or stop while a local-session overlay is on top).
    if (transport)
    {
        try
        {
            processIncoming();
        }
        catch (const std::exception& exception)
        {
            std::cerr << "[Client] exception while receiving packets: " << exception.what() << '\n';
            connection_failed = true;
            error_message = exception.what();
            return;
        }
    }

    tryInitializePlayerUI();

    // Poll the gamepad every real frame (not every tick) so the right-stick
    // cursor moves smoothly instead of stepping per tick.
    if (acceptsPlayerInput() && !content_view)
    {
        gamepad.update(dt, game->getWindow());
    }
    else
    {
        // Prevents a stale "button held" edge from firing ATTACK_START the
        // moment play resumes after chat / pause / an open content view.
        gamepad.reset();
    }

    float tick_step = 1.0f / static_cast<float>(tick_rate);

    if (local_server && !onTop())
    {
        since_last_tick = 0.0f;
        return;
    }

    // Clamp the real-frame dt that feeds the tick accumulator: a 1 s alt-tab
    // hitch otherwise queues ~tick_rate ticks into one frame, which we'll
    // immediately drop (cap below) AND then teleport remote entities via the
    // render-clock drift path. One frame's worth of ticks is already a lot.
    const float clamped_dt = std::min(dt, MAX_FRAME_DT);
    since_last_tick += clamped_dt;

    uint32_t max_ticks_this_frame = 10u;
    if (local_server)
    {
        std::lock_guard<std::mutex> lock(local_server_mutex);
        max_ticks_this_frame = local_server->getMaxTicksPerFrame();
    }
    uint32_t ticks_executed = 0;

    while(since_last_tick >= tick_step)
    {
        if (ticks_executed >= max_ticks_this_frame)
        {
            // Carry at most one tick_step forward so the next frame picks up
            // where we left off instead of silently discarding the backlog.
            // The excess is dropped — it would just snowball into another
            // over-cap frame otherwise.
            since_last_tick = std::min(since_last_tick, tick_step);
            break;
        }
        ++ticks_executed;

        updateViewTransform();

        if (player_ui_initialized)
        {
            float unit_size = game->getWindow().getView().getSize().y / static_cast<float>(WORLD_UNIT_SIZE_FACTOR);

            bb::View view{
                bb::Vector2f{
                    static_cast<float>(camera.x) * unit_size,
                    static_cast<float>(camera.y) * unit_size
                },
                bb::Vector2f{
                    static_cast<float>(game->getWindow().getSize().x) * view_scale,
                    static_cast<float>(game->getWindow().getSize().y) * view_scale
                }
            };

            view.setSize({view.getSize().x, -view.getSize().y});

            game->getWindow().setView(view);
        }

        onTick(tick_step);

        // Run client-side prediction physics per tick with tick_step, matching
        // the authoritative server's PhysicsSystem cadence. The local player
        // is explicitly skipped: it is integrated inside onTick (sendTickInputs
        // + stepEntityPhysics) and re-integrated during reconciliation. Any
        // other NetworkInterpolationComponent-owning entities short-circuit
        // at the top of PhysicsSystem.
        PhysicsSystem(local_world, tick_step, latest_tick,
                      local_player_entity_id.value_or(UUID{}));

        bb::View game_view(
            {0.0f, 0.0f},
            {
                static_cast<float>(game->getWindow().getSize().x) * view_scale,
                static_cast<float>(game->getWindow().getSize().y) * view_scale
            }
        );
        game_view.setSize({game_view.getSize().x, -game_view.getSize().y});
        game->getWindow().setView(game_view);

#ifdef __ANDROID__
        // On Android there is no mouse — route the aim through the touch
        // overlay. If a finger is currently down in the play area, that's
        // the aim; otherwise fall back to the tracked (local player) entity
        // so attacks/uses land on whatever the camera is following.
        bb::Vector2<double> aim{camera.x, camera.y};
        if (auto touch_world = touch_overlay.currentTouchWorldPos(game->getWindow(), camera))
        {
            aim = *touch_world;
        }
        else if (local_player_entity_id.has_value() &&
                 local_world.doesEntityExist(local_player_entity_id.value()) &&
                 local_world.getEntity(local_player_entity_id.value())
                     .hasComponent<TransformComponent>())
        {
            aim = local_world.getEntity(local_player_entity_id.value())
                      .getComponent<TransformComponent>().renderCenter();
        }
        ClientSnapshotPacket packet = {.cursor_x = aim.x, .cursor_y = aim.y};
        const bb::Vector2<double> sent_cursor = aim;
#else
        bb::Vector2<double> cursor_world;
        if (gamepad.isCursorActive())
        {
            std::optional<bb::Vector2<double>> player_center;
            if (local_player_entity_id.has_value() &&
                local_world.doesEntityExist(local_player_entity_id.value()) &&
                local_world.getEntity(local_player_entity_id.value()).hasComponent<TransformComponent>())
            {
                player_center = local_world.getEntity(local_player_entity_id.value())
                                    .getComponent<TransformComponent>().renderCenter();
            }
            cursor_world = gamepad.cursorWorldPosition(camera, player_center);
        }
        else
        {
            cursor_world = getMouseWorldPosition(camera, game->getWindow());
        }
        ClientSnapshotPacket packet = {.cursor_x = cursor_world.x, .cursor_y = cursor_world.y};
        const bb::Vector2<double> sent_cursor = cursor_world;
#endif

        const auto cursor_now = std::chrono::steady_clock::now();
        const bool cursor_changed = !last_sent_cursor.has_value() || *last_sent_cursor != sent_cursor;
        const bool cursor_due = (cursor_now - last_cursor_sent_at) >= std::chrono::milliseconds(33);
        const bool cursor_refresh = (cursor_now - last_cursor_sent_at) >= std::chrono::milliseconds(250);
        if ((cursor_changed && cursor_due) || cursor_refresh)
        {
            transport->send(serializePacket(packet), TransportLane::Control);
            last_sent_cursor = sent_cursor;
            last_cursor_sent_at = cursor_now;
        }

        since_last_tick -= tick_step;
    }

    // PhysicsSystem was moved into the tick loop above so prediction steps
    // with tick_step dt (matching the server). Keep observeDamageParticles
    // here because it only reads state and doesn't care about tick cadence.

    observeDamageParticles();

    for (auto& [id, entity] : local_world.getEntities())
    {
        if (!entity.hasComponent<HealthComponent>()) continue;
        auto& health = entity.getComponent<HealthComponent>();
        if (health.since_last_damaged < HealthComponent::DAMAGE_FLASH_DURATION)
        {
            health.since_last_damaged = std::min(health.since_last_damaged + dt, HealthComponent::DAMAGE_FLASH_DURATION);
        }
    }

    AnimationSystem(local_world, dt, latest_tick);

    updateAmbientParticles(dt);
    updateFootstepParticles(dt);
    updateWeatherIntensity(dt);
    particles.tick(dt, local_world);

    furnace_animation_timer += dt;
    if (furnace_animation_timer >= 1.0f)
    {
        furnace_animation_timer -= 1.0f;

        for (auto& [chunk_position, chunk] : local_world.getChunks())
        {
            for (int y = 0; y < CHUNK_HEIGHT; ++y)
            {
                for (int x = 0; x < CHUNK_WIDTH; ++x)
                {
                    if (chunk.blocks[y][x].id == Blocks::Furnace &&
                        !FurnaceState::unpack(chunk.blocks[y][x].metadata).lit)
                    {
                        chunk.meshDirty = true;
                        goto next_chunk;
                    }
                }
            }
            next_chunk:;
        }
    }

    // Advance the wall-clock render clock. Doing it here (not resetting it
    // per snapshot) is what gives the interpolator a non-integer render_tick
    // so it actually lerps BETWEEN two history samples instead of landing on
    // sample ticks every frame (and visually teleporting).
    if (render_tick_anchored)
    {
        const double tick_step_d = static_cast<double>(getTickStep(tick_rate));
        const double advance = static_cast<double>(clamped_dt) / tick_step_d;
        const double interpolation_delay_ticks = interpolationDelayTicks();

        // Soft catch-up instead of hard clamp: if we're too far behind
        // target_offset, spend this frame advancing 2x so the correction is
        // spread over a handful of frames rather than a teleport. If we're
        // comfortably inside the window, just advance 1x.
        const double target_offset = static_cast<double>(latest_tick) - interpolation_delay_ticks;
        const double behind = target_offset - render_tick_clock;

        double speed_factor = 1.0;
        if (behind > RENDER_CLOCK_MAX_LAG)
        {
            // Beyond the soft cap — accelerate the catch-up proportionally,
            // but still never teleport.
            speed_factor = std::min(4.0, 1.0 + behind / RENDER_CLOCK_MAX_LAG);
        }
        else if (behind > interpolation_delay_ticks)
        {
            speed_factor = 1.5;
        }
        else if (behind < -interpolation_delay_ticks)
        {
            // Rendered too far into the future (lost snapshots). Slow down
            // instead of freezing at latest_tick — NetworkInterpolationSystem
            // can dead-reckon briefly without ugly snaps.
            speed_factor = 0.5;
        }

        render_tick_clock += advance * speed_factor;

        // Hard safety: don't let render_tick_clock run arbitrarily past
        // latest_tick during a full disconnect. One full interpolation
        // window past latest_tick is the furthest we'll dead-reckon.
        const double hard_future_cap =
            static_cast<double>(latest_tick) + interpolation_delay_ticks;
        if (render_tick_clock > hard_future_cap)
            render_tick_clock = hard_future_cap;
    }

    NetworkInterpolationSystem(local_world, render_tick_clock);
    updateLocalPlayerRenderPosition();

    game->getConsole().assignWorld(local_server.has_value() ? &local_server->getWorld() : &local_world);

    if (content_view) content_view->update(dt);

    if(acceptsPlayerInput() && InputManager::isLazyKeyPressed(bb::Keyboard::Key::F3))
    {
        debug = !debug;
    }

    if(acceptsPlayerInput() && InputManager::isLazyKeyPressed(bb::Keyboard::Key::F4))
    {
        free_camera = !free_camera;
        if(free_camera) free_camera_position = camera;
    }

    if(acceptsPlayerInput() && free_camera)
    {
        bb::Vector2<double> direction{0.0, 0.0};
        if(bb::Keyboard::isKeyPressed(bb::Keyboard::Key::A)) direction.x -= 1.0;
        if(bb::Keyboard::isKeyPressed(bb::Keyboard::Key::D)) direction.x += 1.0;
        if(bb::Keyboard::isKeyPressed(bb::Keyboard::Key::W)) direction.y += 1.0;
        if(bb::Keyboard::isKeyPressed(bb::Keyboard::Key::S)) direction.y -= 1.0;
        double speed = FREE_CAMERA_SPEED * (bb::Keyboard::isKeyPressed(bb::Keyboard::Key::LShift) ? 3.0 : 1.0);
        free_camera_position.x += direction.x * speed * dt;
        free_camera_position.y += direction.y * speed * dt;
    }

    last_fps_update += dt;

    if(last_fps_update >= 1.0f)
    {
        last_fps_update -= 1.0f;

        fps = 1.0f / dt;

        fps_sum += fps;
        fps_registered++;
    }

    if (dt > 0.0f)
    {
        performance_sample_elapsed += dt;
        performance_sample_frames++;
    }

    if (performance_sample_elapsed >= 0.1f)
    {
        fps_history[performance_history_next] =
            static_cast<float>(performance_sample_frames) / performance_sample_elapsed;
        slt_history[performance_history_next] = has_received_snapshot
            ? std::chrono::duration<float, std::milli>(
                  std::chrono::steady_clock::now() - last_snapshot_received_at).count()
            : 0.0f;

        performance_history_next = (performance_history_next + 1) % PERFORMANCE_HISTORY_SIZE;
        performance_history_count = std::min(performance_history_count + 1, PERFORMANCE_HISTORY_SIZE);
        performance_sample_elapsed = 0.0f;
        performance_sample_frames = 0;
    }
}

void ClientGameState::renderNotifications(bb::RenderWindow& window) const
{
    if(!onTop()) return;
    const auto& active = notifications.active();
    if (active.empty()) return;

    const bb::Vector2u window_size = window.getSize();
    const ImVec2 display_size{static_cast<float>(window_size.x), static_cast<float>(window_size.y)};
    const float card_width = std::min(560.0f, display_size.x * 0.55f);
    const float font_size = std::clamp(display_size.x * 0.016f, 14.0f, 22.0f);
    const float line_height = font_size + 4.0f;
    const float padding = 12.0f;
    const float gap = 6.0f;
    const float text_width = card_width - padding * 2.0f;
    ImFont* font = ImGui::GetFont();
    if (!font || card_width <= padding * 2.0f) return;

    const float bottom = display_size.y * 0.8f - 10.0f;
    const float max_stack_height = std::max(0.0f, bottom - 10.0f);
    if (max_stack_height < line_height + padding * 2.0f) return;
    const std::size_t max_card_lines = std::min<std::size_t>(
        5, static_cast<std::size_t>((max_stack_height - padding * 2.0f) / line_height));

    std::vector<NotificationCard> cards;
    cards.reserve(active.size());
    for (const auto& [index, notification] : active)
    {
        if (notification.content.empty() || notification.duration <= 0.0f) continue;

        const float alpha = notification.duration < 1.0f
            ? std::clamp(notification.duration, 0.0f, 1.0f)
            : 1.0f;
        const auto glyphs = makeNotificationGlyphs(notification, font, font_size, alpha);
        auto lines = wrapNotification(glyphs, text_width);
        if (lines.size() > max_card_lines)
        {
            lines.resize(max_card_lines);
            NotificationLine& last_line = lines.back();
            const ImU32 ellipsis_color = last_line.glyphs.empty()
                ? ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 1.0f, 1.0f, alpha))
                : last_line.glyphs.back().color;
            const char ellipsis[] = "...";
            const float ellipsis_width = font->CalcTextSizeA(
                font_size, FLT_MAX, 0.0f, ellipsis, ellipsis + 3).x;
            while (!last_line.glyphs.empty() &&
                   last_line.width + ellipsis_width > text_width)
            {
                last_line.width -= last_line.glyphs.back().width;
                last_line.glyphs.pop_back();
            }
            last_line.glyphs.push_back({
                ellipsis,
                ellipsis_color,
                ellipsis_width,
                false,
                false,
                false
            });
        }
        cards.push_back({
            index,
            &notification,
            alpha,
            std::move(lines)
        });
    }

    std::sort(cards.begin(), cards.end(), [](const NotificationCard& left, const NotificationCard& right)
    {
        if (left.notification->important != right.notification->important)
            return left.notification->important;
        if (left.notification->duration != right.notification->duration)
            return left.notification->duration > right.notification->duration;
        return left.index < right.index;
    });

    if (cards.empty()) return;

    float stack_height = 0.0f;
    std::size_t visible_count = 0;
    for (const auto& card : cards)
    {
        const float card_height = card.height(line_height, padding);
        const float next_height = stack_height + (visible_count == 0 ? 0.0f : gap) + card_height;
        if (next_height > max_stack_height) break;
        stack_height = next_height;
        ++visible_count;
    }
    if (visible_count == 0) return;

    float y = bottom - stack_height;
    const float x = (display_size.x - card_width) * 0.5f;
    ImDrawList* draw_list = ImGui::GetForegroundDrawList();

    for (std::size_t card_index = 0; card_index < visible_count; ++card_index)
    {
        const auto& card = cards[card_index];
        const float card_height = card.height(line_height, padding);
        const ImVec2 min{x, y};
        const ImVec2 max{x + card_width, y + card_height};

        const ImU32 background = IM_COL32(12, 14, 20, static_cast<int>(190.0f * card.alpha));
        const ImU32 border = card.notification->important
            ? IM_COL32(255, 190, 65, static_cast<int>(230.0f * card.alpha))
            : IM_COL32(210, 220, 235, static_cast<int>(115.0f * card.alpha));
        draw_list->AddRectFilled(min, max, background);
        draw_list->AddRect(min, max, border, 0.0f, 0, card.notification->important ? 3.0f : 2.0f);
        if (card.notification->important)
            draw_list->AddRectFilled(ImVec2(min.x, min.y + 5.0f), ImVec2(min.x + 3.0f, max.y - 5.0f), border);

        const ImVec2 clip_min{min.x + padding, min.y + padding};
        const ImVec2 clip_max{max.x - padding, max.y - padding};
        draw_list->PushClipRect(clip_min, clip_max, true);
        for (std::size_t line_index = 0; line_index < card.lines.size(); ++line_index)
        {
            float text_x = clip_min.x;
            const float text_y = clip_min.y + static_cast<float>(line_index) * line_height;
            for (const auto& glyph : card.lines[line_index].glyphs)
            {
                if (!glyph.text.empty())
                {
                    draw_list->AddText(font, font_size, ImVec2(text_x, text_y), glyph.color,
                                       glyph.text.data(), glyph.text.data() + glyph.text.size());
                    if (glyph.bold)
                    {
                        draw_list->AddText(font, font_size, ImVec2(text_x + 1.0f, text_y), glyph.color,
                                           glyph.text.data(), glyph.text.data() + glyph.text.size());
                    }
                }
                text_x += glyph.width;
            }
        }
        draw_list->PopClipRect();

        y += card_height + gap;
    }
}

void ClientGameState::render(bb::RenderWindow& window)
{
    window.setView(bb::View(bb::FloatRect({0.0f, 0.0f}, {static_cast<float>(window.getSize().x), static_cast<float>(window.getSize().y)})));

    if (!isLocalSession() && !initialized)
    {
        auto [sky_top, sky_bottom] = getSkyGradientWeathered(solarPhase(local_world.getDayTime(), local_world.days), rain_intensity, thunder_intensity);
        renderSky(window, sky_top, sky_bottom);

        bb::Text waiting(AssetManager::getFont(AssetManager::FontID::PressStart2P), "Connecting to " + remote_address + "...", 28);
        waiting.setFillColor(bb::Color::White);
        waiting.setOutlineColor(bb::Color::Black);
        waiting.setOutlineThickness(2.0f);
        auto waiting_bounds = waiting.getLocalBounds();
        waiting.setPosition({(window.getSize().x - waiting_bounds.size.x) * 0.5f, window.getSize().y * 0.5f});
        window.draw(waiting);
        return;
    }


    // UPDATING CAMERA
    updateViewTransform();

    // GAME RENDER
    bb::View game_view(
        {0.0f, 0.0f},
        {
            static_cast<float>(window.getSize().x) * view_scale,
            static_cast<float>(window.getSize().y) * view_scale
        }
    );
    game_view.setSize({game_view.getSize().x, -game_view.getSize().y});
    window.setView(game_view);

    // SKY
    const float sun_phase = solarPhase(local_world.getDayTime(), local_world.days);
    auto [sky_top, sky_bottom] = getSkyGradientWeathered(sun_phase, rain_intensity, thunder_intensity);
    renderSky(window, sky_top, sky_bottom);

    renderStars(sun_phase, window);

    // SUN AND MOON
    renderSunAndMoon(sun_phase, window);

    // SKY OCCLUDER — paints the sky bottom color over every world cell that
    // is not sky-exposed, so the screen-space sky/stars above only show
    // through the gap over the terrain. The lightmap multiply in
    // RenderWorld then darkens the painted area down to near-black wherever
    // sky_light drops to zero. Placed before entities so entities still
    // draw on top of the occluder.
    RenderSkyOccluder(local_world, camera, window, sky_bottom);

    // Chunk background layer belongs behind entities; foreground blocks are
    // drawn later by RenderWorld.
    RenderWorldBackground(local_world, camera, window);

    // ENTITIES
    RenderEntities(local_world, camera, window, !content_view);

    // WORLD
    RenderWorld(local_world, camera, window);

    // PRECIPITATION — drawn after world blocks so drops occlude terrain,
    // before particles so block-break puffs sit on top. Clipped against the
    // top opaque block per column, so it doesn't leak into roofed areas.
    renderPrecipitation(local_world, camera, rain_intensity, thunder_intensity, window);

    // LIGHTNING ZIGZAGS — procedural, additive blend, in world space.
    renderLightningEntities(local_world, camera, window);

    // PARTICLES — draw after world so they appear on top of blocks and
    // entities. Pure visual layer, no snapshot dependency.
    particles.render(window, camera, local_world);

    // WORLD BORDER (impassable wall at World::BORDER_X)
    RenderBorder(camera, view_scale, window);

    // DESTRUCTION OVERLAY (Perlin-noise cracks over blocks being mined)
    RenderBlockDestruction(local_world, camera, window);

    // BLOCK OUTLINE
    if (hasPlayerEntity())
    {
        RenderBlockOutline(local_world, camera, getMouseBlockPosition(camera, window), local_player_entity_id.value(), window);
    }

    // DEBUG OVERLAYS
    if (Settings::debug.render_hitboxes)      RenderEntityHitboxes(local_world, camera, window);
    if (debug)                                RenderPlayerHitboxesClientPosition(local_world, camera, window);
    if (Settings::debug.render_chunk_borders) RenderChunkBorders(camera, window);
    if (Settings::debug.render_vectors)       RenderPhysicsVectors(local_world, camera, window);


    window.setView(bb::View(bb::FloatRect({0.0f, 0.0f}, {static_cast<float>(window.getSize().x), static_cast<float>(window.getSize().y)})));

    if (!hide_ui)
    {
        if(hasPlayerEntity())
        {
            auto& player_entity = local_world.getEntity(local_player_entity_id.value());
            auto& health = player_entity.getComponent<HealthComponent>();
            auto& inventory = player_entity.getComponent<InventoryComponent>();

            std::vector<BarData> bars{
                {static_cast<int>(health.max_health), static_cast<int>(health.health), bb::Color::Red, bb::Color(166, 28, 46)}
            };

            if (player_entity.hasComponent<StaminaComponent>())
            {
                auto& stamina = player_entity.getComponent<StaminaComponent>();
                bars.push_back({static_cast<int>(stamina.maxStamina),
                                static_cast<int>(stamina.stamina),
                                bb::Color(255, 220, 60),
                                bb::Color(230, 120, 30)});
            }

            if (player_entity.hasComponent<OxygenComponent>())
            {
                auto& oxygen = player_entity.getComponent<OxygenComponent>();
                bars.push_back({static_cast<int>(oxygen.max_oxygen),
                                static_cast<int>(oxygen.oxygen),
                                bb::Color(70, 180, 255),
                                bb::Color(30, 90, 180)});
            }

            if (player_entity.hasComponent<HungerComponent>())
            {
                auto& hunger = player_entity.getComponent<HungerComponent>();
                bars.push_back({static_cast<int>(hunger.max_hunger),
                                static_cast<int>(hunger.hunger),
                                bb::Color(181, 101, 29),
                                bb::Color(92, 48, 18)});
            }

            const bb::Vector2f bars_position{
                50.0f,
                static_cast<float>(window.getSize().y) - static_cast<float>(window.getSize().x) * 0.025f - 50.0f
            };
            renderBars(bars, bars_position, window);

            std::array<ItemStack, 9> array;
            std::copy_n(inventory.inventory.slots.begin(), array.size(), array.begin());
            renderHotbar(array, inventory.selectedSlot, window);
            renderNotifications(window);

            if (content_view) content_view->render(window);

            if(Settings::minimap.enabled) RenderMinimap(local_world, camera, window);

#ifdef __ANDROID__
            // Touch overlay sits on top of the HUD so the player's thumbs
            // can see where to grab. Only drawn on Android; nothing else
            // ever calls render() on this object.
            touch_overlay.render(window);
#endif

            // Gamepad cursor sits above the HUD so it's never hidden by the
            // hotbar / minimap. Only draws when the right stick is in use.
            if (!content_view)
            {
                std::optional<bb::Vector2<double>> player_center;
                if (local_player_entity_id.has_value() &&
                    local_world.doesEntityExist(local_player_entity_id.value()) &&
                    local_world.getEntity(local_player_entity_id.value()).hasComponent<TransformComponent>())
                {
                    player_center = local_world.getEntity(local_player_entity_id.value())
                                        .getComponent<TransformComponent>().renderCenter();
                }
                gamepad.render(window, camera, player_center);
            }
        }

        if(debug)
        {
            window.setView(bb::View({0.0f, 0.0f}, {static_cast<float>(window.getSize().x), static_cast<float>(window.getSize().y)}));
            bb::Text debug_text(AssetManager::getFont(AssetManager::FontID::PressStart2P), debugString(), 20);
            window.setView(bb::View(bb::FloatRect({0.0f, 0.0f}, {static_cast<float>(window.getSize().x), static_cast<float>(window.getSize().y)})));
            debug_text.setPosition({50.0f, 50.0f});
            debug_text.setFillColor(bb::Color::White);
            debug_text.setOutlineThickness(2.0f);
            debug_text.setOutlineColor(bb::Color::Black);
            window.draw(debug_text);

            const int history_size = static_cast<int>(performance_history_count);
            const int history_offset = performance_history_count == PERFORMANCE_HISTORY_SIZE
                ? static_cast<int>(performance_history_next)
                : 0;
            const float graph_width = 340.0f;
            const float graph_height = 210.0f;
            const float graph_x = std::max(10.0f, static_cast<float>(window.getSize().x) - graph_width - 20.0f);
            ImGui::SetNextWindowPos(ImVec2(graph_x, 50.0f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(graph_width, graph_height), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.75f);
            if (ImGui::Begin("##debug_performance_graphs", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs))
            {
                ImGui::TextUnformatted("FPS");
                ImGui::PlotLines("##fps_graph", fps_history.data(), history_size, history_offset,
                                 nullptr, 0.0f, FLT_MAX, ImVec2(-1.0f, 65.0f));
                ImGui::TextUnformatted("SLT (ms)");
                ImGui::PlotLines("##slt_graph", slt_history.data(), history_size, history_offset,
                                 nullptr, 0.0f, FLT_MAX, ImVec2(-1.0f, 65.0f));
            }
            ImGui::End();
        }
    }

    window.setView(bb::View(bb::FloatRect({0.0f, 0.0f}, {static_cast<float>(window.getSize().x), static_cast<float>(window.getSize().y)})));

    // LIGHTNING FLASH — fullscreen white overlay, under chat/UI so chat
    // remains readable during a strike.
    if (lightning_flash > 0.0f)
    {
        renderLightningFlash(lightning_flash / LIGHTNING_FLASH_DURATION, window);
    }

    chat_ui.render(window);

    if (pending_screenshot)
    {
        pending_screenshot = false;
        saveScreenshot(window);
    }

    if (local_server)
    {
        std::lock_guard<std::mutex> lock(local_server_mutex);
        rcon.performImGui(*local_server);
        if (admin_panel) admin_panel->performImGui();
    }
    else if (admin_panel)
    {
        admin_panel->performImGui();
    }
}

std::string ClientGameState::debugString()
{
    const int average_fps = fps_registered > 0 ? fps_sum / fps_registered : 0;
    std::string debug_string = "FPS: " + std::to_string(fps) + " AVG: " + std::to_string(average_fps) + '\n';

    if (has_received_snapshot)
    {
        const auto elapsed = std::chrono::steady_clock::now() - last_snapshot_received_at;
        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        debug_string += "SLT: " + std::to_string(milliseconds) + " ms\n";
        debug_string += "TICK: " + std::to_string(latest_tick) +
                        " LAST ACKED TICK: " + std::to_string(last_acked_tick) + '\n';
        debug_string += "SNAPSHOTS: " + std::to_string(snapshots_received) +
                        " PENDING INPUTS: " + std::to_string(pending_inputs.size()) + '\n';
        debug_string += "INPUT SEQ APPLIED: " + std::to_string(last_input_seq_applied) +
                        " SENT: " + std::to_string(next_input_seq > 0 ? next_input_seq - 1 : 0) + '\n';
    }
    else
    {
        debug_string += "SLT: --\n";
    }

    if (render_tick_anchored)
    {
        const double render_delay_ticks = static_cast<double>(latest_tick) - render_tick_clock;
        const double render_delay_ms = render_delay_ticks * 1000.0 / std::max<uint16_t>(tick_rate, 1);
        std::ostringstream delay_stream;
        delay_stream << std::fixed << std::setprecision(1)
                     << "RENDER LAG: " << render_delay_ticks << " ticks / "
                     << render_delay_ms << " ms\n";
        debug_string += delay_stream.str();
    }

    if (player_ui_initialized)
    {
        auto simulation_range = local_world.getSimulationRangeForEntity(local_player_entity_id.value());
        Climate climate = local_world.climateAt(static_cast<int>(local_world.getEntity(local_player_entity_id.value()).getComponent<TransformComponent>().position.x));

        const Date today = daysToDate(local_world.days);
        const uint16_t daylight_minutes = static_cast<uint16_t>(dayLightFraction(today) * 1440.0f);
        std::ostringstream daylight_stream;
        daylight_stream << std::setw(2) << std::setfill('0') << (daylight_minutes / 60) << ':'
                        << std::setw(2) << std::setfill('0') << (daylight_minutes % 60);

        debug_string +=
            "X: " + std::to_string(local_world.getEntity(local_player_entity_id.value()).getComponent<TransformComponent>().position.x) +
            " Y: " + std::to_string(local_world.getEntity(local_player_entity_id.value()).getComponent<TransformComponent>().position.y) + '\n' +
            "CHUNKS LOADED: " + std::to_string(local_world.getChunks().size()) + '\n' +
            "SIMULATION RANGE: " + std::to_string(simulation_range.first) + " - " + std::to_string(simulation_range.second) + '\n' +
            "INPUTS: " + std::to_string(inputs.size()) + '\n' +
            "TIME: " + dateAndHourString(today, daytimeToHour(local_world.dayTime)) + '\n' +
            "DAY LENGTH: " + daylight_stream.str() + '\n' +
            "CLIMATE:\n" +
            "\tTEMPERATURE: " + std::to_string(climate.temperature) + '\n' +
            "\tHUMIDITY: " + std::to_string(climate.humidity) + '\n' +
            "\tCONTINENTALNESS: " + std::to_string(climate.continentalness) + '\n' +
            "\tEROSION: " + std::to_string(climate.erosion) + '\n' +
            "\tWEIRDNESS: " + std::to_string(climate.weirdness) + '\n' + 
            "CURSOR POSITION: " + std::to_string(getMouseWorldPosition(camera, game->getWindow()).x) + " / " + std::to_string(getMouseWorldPosition(camera, game->getWindow()).y) + '\n' +
            "CURSOR BLOCK POSITION: " + std::to_string(getMouseBlockPosition(camera, game->getWindow()).x) + " / " + std::to_string(getMouseBlockPosition(camera, game->getWindow()).y) + '\n';
    }

    return debug_string;
}

void ClientGameState::saveScreenshot(bb::RenderWindow& window)
{
    std::filesystem::path directory = getHomePath() / "Blockbit" / "screenshots";

    try
    {
        std::filesystem::create_directories(directory);
    }
    catch (const std::exception& exception)
    {
        std::cerr << "[Client] Failed to create screenshot directory: " << exception.what() << '\n';
        return;
    }

    auto now = std::chrono::system_clock::now();
    std::time_t time_now = std::chrono::system_clock::to_time_t(now);
    std::tm time_local{};
    #ifdef _WIN32
        localtime_s(&time_local, &time_now);
    #else
        localtime_r(&time_now, &time_local);
    #endif

    std::ostringstream file_name;
    file_name << "screenshot_" << std::put_time(&time_local, "%Y-%m-%d_%H-%M-%S") << ".png";

    bb::Vector2u window_size = window.getSize();
    if (window_size.x == 0 || window_size.y == 0) return;

    bb::Texture texture(window_size);
    texture.update(window);

    std::filesystem::path file_path = directory / file_name.str();
    if (!texture.copyToImage().saveToFile(file_path.string()))
    {
        std::cerr << "[Client] Failed to save screenshot to " << file_path << '\n';
        return;
    }

    std::cerr << "[Client] Screenshot saved: " << file_path << '\n';
}

bool ClientGameState::alwaysUpdated() const
{
    return true;
}

void ClientGameState::observeDamageParticles()
{
    // A damage event is a drop in since_last_damaged that the client could not
    // have produced itself (the client only ticks the field upward). Watching
    // the delta lets us emit a burst without any dedicated packet.
    std::unordered_map<UUID, float> current;
    current.reserve(local_world.getEntities().size());

    for (auto& [id, entity] : local_world.getEntities())
    {
        if (!entity.hasComponent<HealthComponent>() || !entity.hasComponent<TransformComponent>()) continue;
        auto& health = entity.getComponent<HealthComponent>();
        current[id] = health.since_last_damaged;

        auto it = prev_damage_flash.find(id);
        if (it != prev_damage_flash.end())
        {
            if (health.since_last_damaged + 0.05f < it->second &&
                health.since_last_damaged < 0.1f)
            {
                auto& transform = entity.getComponent<TransformComponent>();
                ParticleSpawnParams params;
                params.effect   = ParticleEffect::Damage;
                params.position = transform.center();
                params.count    = 8;
                params.spread   = 3.0f;
                particles.spawn(params);
            }
        }
    }

    prev_damage_flash = std::move(current);
}

void ClientGameState::updateAmbientParticles(float dt)
{
    ambient_particle_timer += dt;
    if (ambient_particle_timer < AMBIENT_PARTICLE_INTERVAL) return;
    ambient_particle_timer = 0.0f;

    // Only scan the on-screen block rectangle — zero effect outside the view
    // is the whole point of this being client-local.
    auto win_size = game->getWindow().getSize();
    if (win_size.x == 0 || win_size.y == 0) return;

    double half_w_blocks = (static_cast<double>(win_size.x) / static_cast<double>(win_size.y)) *
                           static_cast<double>(WORLD_UNIT_SIZE_FACTOR) * 0.5 * static_cast<double>(view_scale);
    double half_h_blocks = static_cast<double>(WORLD_UNIT_SIZE_FACTOR) * 0.5 * static_cast<double>(view_scale);

    int min_x = static_cast<int>(std::floor(camera.x - half_w_blocks)) - 1;
    int max_x = static_cast<int>(std::ceil (camera.x + half_w_blocks)) + 1;
    int min_y = static_cast<int>(std::floor(camera.y - half_h_blocks)) - 1;
    int max_y = static_cast<int>(std::ceil (camera.y + half_h_blocks)) + 1;

    static thread_local std::mt19937 ambient_rng(std::random_device{}());
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

    for (int by = min_y; by <= max_y; ++by)
    {
        for (int bx = min_x; bx <= max_x; ++bx)
        {
            Block block = local_world.getBlock(bx, by);
            bb::Vector2<double> pos{static_cast<double>(bx) + 0.5, static_cast<double>(by) + 0.9};

            if (block.id == Blocks::Fire)
            {
                    if (unit(ambient_rng) < 0.5f)
                    {
                        ParticleSpawnParams p;
                        p.effect = ParticleEffect::Flame;
                        p.position = pos;
                        p.count = 1;
                        p.spread = 0.3f;
                        p.base_velocity = {0.0, 1.2};
                        particles.spawn(p);
                    }
                    if (unit(ambient_rng) < 0.25f)
                    {
                        ParticleSpawnParams p;
                        p.effect = ParticleEffect::Smoke;
                        p.position = {pos.x, pos.y + 0.1};
                        p.count = 1;
                        p.spread = 0.3f;
                        p.base_velocity = {0.0, 1.0};
                        particles.spawn(p);
                    }
            }
            else if (block.id == Blocks::Furnace)
            {
                    auto state = FurnaceState::unpack(block.metadata);
                    if (state.lit && unit(ambient_rng) < 0.35f)
                    {
                        ParticleSpawnParams p;
                        p.effect = ParticleEffect::Smoke;
                        p.position = {pos.x, static_cast<double>(by) + 1.1};
                        p.count = 1;
                        p.spread = 0.2f;
                        p.base_velocity = {0.0, 0.8};
                        particles.spawn(p);
                        if (unit(ambient_rng) < 0.3f)
                        {
                            ParticleSpawnParams ember;
                            ember.effect = ParticleEffect::Spark;
                            ember.position = {pos.x, static_cast<double>(by) + 0.5};
                            ember.count = 1;
                            ember.spread = 1.0f;
                            particles.spawn(ember);
                        }
                    }
            }
            else if (block.id == Blocks::Lava)
            {
                    if (unit(ambient_rng) < 0.04f)
                    {
                        ParticleSpawnParams p;
                        p.effect = ParticleEffect::Ember;
                        p.position = pos;
                        p.count = 1;
                        p.spread = 1.5f;
                        p.base_velocity = {0.0, 1.5};
                        particles.spawn(p);
                    }
            }
            else if (block.id == Blocks::Water)
            {
                    // Bubble only at surface air cells — cheap heuristic
                    if (unit(ambient_rng) < 0.02f)
                    {
                        Block above = local_world.getBlock(bx, by + 1);
                        if (above.id == Blocks::Air)
                        {
                            ParticleSpawnParams p;
                            p.effect = ParticleEffect::Bubble;
                            p.position = pos;
                            p.count = 1;
                            p.spread = 0.2f;
                            p.base_velocity = {0.0, 0.5};
                            particles.spawn(p);
                        }
                    }
            }
        }
    }
}

void ClientGameState::updateWeatherIntensity(float dt)
{
    const bool is_raining   = local_world.weather != WeatherState::Clear;
    const bool is_thundering = local_world.weather == WeatherState::Thunder;

    const float step = dt / WEATHER_FADE_SECONDS;

    const float rain_target    = is_raining    ? 1.0f : 0.0f;
    const float thunder_target = is_thundering ? 1.0f : 0.0f;

    if (rain_intensity < rain_target)
        rain_intensity = std::min(rain_intensity + step, rain_target);
    else if (rain_intensity > rain_target)
        rain_intensity = std::max(rain_intensity - step, rain_target);

    if (thunder_intensity < thunder_target)
        thunder_intensity = std::min(thunder_intensity + step, thunder_target);
    else if (thunder_intensity > thunder_target)
        thunder_intensity = std::max(thunder_intensity - step, thunder_target);

    if (lightning_flash > 0.0f) lightning_flash = std::max(0.0f, lightning_flash - dt);
}

void ClientGameState::updateFootstepParticles(float /*dt*/)
{
    if (!local_player_entity_id.has_value()) return;
    if (!local_world.doesEntityExist(local_player_entity_id.value())) return;

    auto& entity = local_world.getEntity(local_player_entity_id.value());
    if (!entity.hasComponent<TransformComponent>() || !entity.hasComponent<PhysicsComponent>()) return;

    const auto& transform = entity.getComponent<TransformComponent>();
    const auto& physics   = entity.getComponent<PhysicsComponent>();

    double current_x = transform.position.x;

    if (!footstep_last_x.has_value())
    {
        footstep_last_x = current_x;
        return;
    }

    double signed_delta = current_x - footstep_last_x.value();
    double delta = std::abs(signed_delta);
    footstep_last_x = current_x;

    // Only count travel while actually walking on solid ground. Airborne drift
    // (jumps, knockback) shouldn't kick up dust, and when stationary we also
    // drain the accumulator so the next burst requires a fresh stride.
    if (!physics.onGround || delta < 1e-6)
    {
        footstep_distance = 0.0;
        return;
    }

    footstep_distance += delta;
    if (footstep_distance < FOOTSTEP_STRIDE) return;
    footstep_distance = 0.0;

    // Sample the block directly under the player's bottom center. When
    // onGround is true, position.y rests on top of that block, so the block
    // index is one below.
    int feet_bx = static_cast<int>(std::floor(transform.position.x + transform.size.x * 0.5));
    int feet_by = static_cast<int>(std::floor(transform.position.y)) - 1;
    Block under = local_world.getBlock(feet_bx, feet_by);

    auto it = blockDatabase.find(under.id);
    if (it == blockDatabase.end()) return;
    const BlockData& data = it->second;
    if (!data.solid || !data.render.has_value()) return;

    ParticleSpawnParams params;
    params.effect   = ParticleEffect::BlockDust;
    params.position = {
        transform.position.x + transform.size.x * 0.5,
        transform.position.y + 0.05
    };
    params.count    = 3;
    params.spread   = 1.2f;
    // Push particles opposite the direction of motion so they trail behind
    // the walker, and give a slight upward kick so they settle visibly.
    double dir = (signed_delta >= 0.0) ? -1.0 : 1.0;
    params.base_velocity = {dir * 1.2, 1.5};
    params.block_id = under.id;
    particles.spawn(params);
}
