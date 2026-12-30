#ifndef CLIENT_GAME_STATE_HPP
#define CLIENT_GAME_STATE_HPP

#include "GameState.hpp"
#include "World.hpp"
#include "ClientTransport.hpp"
#include "GameServer.hpp"
#include "Packet.hpp"
#include "PlayerIdentity.hpp"
#include "HealthBar.hpp"
#include "Hotbar.hpp"
#include "Input.hpp"
#include "Chat.hpp"
#include "ChatUI.hpp"
#include "RCon.hpp"
#include "ServerAdminPanel.hpp"
#include "TouchInputOverlay.hpp"
#include "GamepadInput.hpp"
#include "View.hpp"
#include "ParticleManager.hpp"
#include "Notification.hpp"

#include <memory>
#include "ClientWorld.hpp"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>
#include <deque>
#include <array>
#include <cstdint>
#include <chrono>
#include <atomic>
#include <mutex>
#include <thread>

class ClientGameState : public GameState
{
private:

    ClientWorld local_world;

    std::unique_ptr<ClientTransport> transport;

    std::optional<GameServer> local_server;
    std::thread local_server_thread;
    std::atomic<bool> stop_local_server_thread{false};
    std::atomic<bool> local_server_unrecoverable{false};
    std::mutex local_server_mutex;
    float persistent_save_sync_elapsed = 0.0f;
    void startLocalServerThread();
    void stopLocalServerThread();

    RCon rcon;

    // Only constructed when local_server is present (listen/singleplayer).
    // Guarantees the admin panel never runs against a server living in a
    // different PID — same-PID is the current access policy.
    std::unique_ptr<ServerAdminPanel> admin_panel;

    uint16_t tick_rate = 60;

    uint64_t latest_tick = 0;
    uint64_t last_acked_tick = 0;
    uint64_t snapshots_received = 0;
    uint64_t pending_ack_tick = 0;
    bool pending_ack_request_full_state = false;
    bool awaiting_full_reset = false;
    std::chrono::steady_clock::time_point last_snapshot_received_at{};
    bool has_received_snapshot = false;
    // Monotonic wall-clock render clock, in server-tick units. Advances by
    // dt/tick_step each frame so interpolation reads fractional sample
    // positions (alpha != 0) instead of snapping to integer ticks every
    // snapshot. Re-anchored lazily on the first snapshot and clamped each
    // frame so it stays INTERPOLATION_DELAY_TICKS behind latest_tick.
    double render_tick_clock = 0.0;
    bool   render_tick_anchored = false;
    // Wall-clock time remote entities are rendered behind latest_tick. Using
    // seconds instead of a fixed tick count keeps the interpolation window
    // stable when the server tick rate changes (8 ticks was 67 ms at 120 Hz
    // but 133 ms at the current 60 Hz default).
    static constexpr double INTERPOLATION_DELAY_SECONDS = 0.08;
    static constexpr double MIN_INTERPOLATION_DELAY_TICKS = 3.0;
    static constexpr double MAX_INTERPOLATION_DELAY_TICKS = 12.0;
    double interpolationDelayTicks() const
    {
        return std::clamp(static_cast<double>(tick_rate) * INTERPOLATION_DELAY_SECONDS,
                          MIN_INTERPOLATION_DELAY_TICKS,
                          MAX_INTERPOLATION_DELAY_TICKS);
    }
    // Soft cap on how far behind latest_tick the render clock is allowed
    // to drift before being nudged forward (e.g. after a long network stall).
    // Expressed in ticks — at 120 Hz, 24 ticks is 200 ms.
    static constexpr double RENDER_CLOCK_MAX_LAG = 24.0;
    // Maximum wall-clock dt (seconds) that may advance the render clock in
    // one frame. Caps spikes from alt-tab/stall/GC so render_tick_clock
    // doesn't lurch forward and force a teleport correction.
    static constexpr float MAX_FRAME_DT = 1.0f / 15.0f;

    std::optional<UUID> local_player_entity_id;
    UUID my_entity_id;

    // Local-player render interpolation. The local entity deliberately has no
    // NetworkInterpolationComponent (that would add snapshot/interpolation
    // latency to player input), but without sub-tick smoothing its predicted
    // position and the camera following it only move once per simulation tick
    // — visibly steppy at high render FPS, especially with a lower tick rate.
    // We keep the last two predicted tick positions and lerp between them by
    // the fraction of the next tick already elapsed.
    bool local_render_initialized = false;
    UUID local_render_entity_id{};
    bb::Vector2<double> local_render_from{};
    bb::Vector2<double> local_render_to{};
    void captureLocalPlayerTickPosition();
    void syncLocalPlayerRenderTarget();
    void updateLocalPlayerRenderPosition();

    bool initialized = false;
    bool connection_failed = false;
    bool was_connected = false;
    bool connect_attempted = false;
    bool server_unrecoverable = false;

    int reconnect_attempts = 0;
    bool reconnect_pending = false;
    float reconnect_timer = 0.0f;
    float session_connect_elapsed = 0.0f;
    static constexpr int MAX_RECONNECT_ATTEMPTS = 3;
    static constexpr float RECONNECT_DELAY_SECONDS = 0.75f;
    static constexpr float HANDSHAKE_TIMEOUT_SECONDS = 12.0f;

    std::string error_message;
    std::string remote_address;
    std::string pending_host;
    uint16_t pending_port = 0;
    PlayerIdentity identity;
    bool login_sent = false;
    
    std::unique_ptr<ClientView> content_view;

    bool player_ui_initialized = false;

    bool debug = false;
    bool hide_ui = false;

    bool free_camera = false;
    bb::Vector2<double> free_camera_position{};
    static constexpr double FREE_CAMERA_SPEED = 20.0;

    int fps = 0;
    float last_fps_update = 1.0f;
    int fps_sum = 0;
    int fps_registered = 0;
    static constexpr std::size_t PERFORMANCE_HISTORY_SIZE = 120;
    std::array<float, PERFORMANCE_HISTORY_SIZE> fps_history{};
    std::array<float, PERFORMANCE_HISTORY_SIZE> slt_history{};
    std::size_t performance_history_count = 0;
    std::size_t performance_history_next = 0;
    float performance_sample_elapsed = 0.0f;
    std::size_t performance_sample_frames = 0;



    float since_last_tick = 0.0f;

    std::vector<Input> inputs;

    // Monotonic sequence number for outgoing InputPackets. 0 is reserved as
    // "no input yet", so counting starts at 1. Paired with
    // pending_inputs/last_input_seq_applied so applySnapshot can drop
    // acknowledged batches and replay the rest on top of the authoritative
    // snapshot — this is the whole point of input reconciliation.
    uint64_t next_input_seq = 1;

    struct PendingInputBatch
    {
        uint64_t seq;
        std::vector<Input> inputs;
    };
    // Unacknowledged input batches, oldest-first. Each entry is a copy of
    // what we sent in that tick's InputPacket. applySnapshot drops entries
    // with seq <= snapshot.last_input_seq and replays what's left.
    std::deque<PendingInputBatch> pending_inputs;

    // Highest seq the server has told us it applied. Mirrors
    // ClientData::last_input_seq_applied on the server. Non-decreasing.
    uint64_t last_input_seq_applied = 0;

    // Throttle idle empty InputPackets and unchanged ClientSnapshotPackets
    // while keeping a short trailing burst after movement/actions stop so the
    // reliable control channel doesn't leave the server with stale state.
    uint8_t idle_empty_input_batches_remaining = 0;
    std::optional<bb::Vector2<double>> last_sent_cursor;
    std::chrono::steady_clock::time_point last_cursor_sent_at{};

    // Replays `pending_inputs` on top of the current (freshly applied) state
    // of the local player entity. Called at the end of applySnapshot once
    // the authoritative TransformComponent/PhysicsComponent have been
    // deserialized onto the local player.
    void reconcileLocalPlayer();

    bool pending_screenshot = false;

    Chat chat;
    ChatUI chat_ui;
    ClientNotificationsService notifications;

    float chat_close_cooldown = 0.0f;
    float view_close_cooldown = 0.0f;

    float furnace_animation_timer = 0.0f;

    bb::Vector2<double> camera;
    float view_scale = 1.0f;

    // Pure visual effects layer. Not an entity, not snapshotted — driven by
    // server bursts (explosions, damage) and client-only events (block break,
    // ambient torch/furnace/lava).
    ParticleManager particles;

    // Rolling sample of HealthComponent.since_last_damaged per entity so the
    // client can spot a fresh damage event when the server resets the field.
    std::unordered_map<UUID, float> prev_damage_flash;

    // Ambient-particle scan runs on a slow cadence; hitting every frame would
    // be wasteful and would pile up flames/smoke faster than they fade.
    float ambient_particle_timer = 0.0f;
    static constexpr float AMBIENT_PARTICLE_INTERVAL = 0.1f;

    // Smoothed precipitation intensities, driven toward 0/1 based on the
    // authoritative WeatherState in local_world.weather. The fade is purely a
    // client-side feel thing — the server flips the enum instantly, the
    // renderer eases it over WEATHER_FADE_SECONDS so rain doesn't pop in.
    float rain_intensity = 0.0f;
    float thunder_intensity = 0.0f;
    static constexpr float WEATHER_FADE_SECONDS = 4.0f;

    // Decays over LIGHTNING_FLASH_DURATION whenever a new LightningBolt entity
    // is seen in an incoming snapshot. Drives renderLightningFlash. Not
    // snapshotted — purely a client-side reaction to the first time we see
    // each strike.
    float lightning_flash = 0.0f;
    static constexpr float LIGHTNING_FLASH_DURATION = 0.4f;

    void updateWeatherIntensity(float dt);

    // Horizontal distance (in blocks) walked by the local player since the
    // last footstep puff. We emit a burst every FOOTSTEP_STRIDE blocks so
    // the cadence scales with speed, not frame time.
    double footstep_distance = 0.0;
    std::optional<double> footstep_last_x;
    static constexpr double FOOTSTEP_STRIDE = 0.8;

    // Virtual on-screen controls. Alive on every platform but only receives
    // bb::Event::TouchXxx events on Android; renders nothing on desktop.
    TouchInputOverlay touch_overlay;

    // Gamepad polling + cursor renderer. Appends to the same inputs vector
    // the keyboard path feeds; its cursor overrides the mouse cursor in the
    // outgoing ClientSnapshotPacket while the right stick is in use.
    GamepadInput gamepad;

    void updateViewTransform();

    void tryInitializePlayerUI();
    bool hasPlayerEntity() const;

    void processIncoming();
    void sendTickInputs(bool poll_inputs = true);
    void applySnapshot(const SnapshotPacket& snapshot);
    void sendSnapshotAck(uint64_t tick, bool request_full_state);
    void flushPendingSnapshotAck();
    void resetSessionState();
    void saveScreenshot(bb::RenderWindow& window);

    void updateAmbientParticles(float dt);
    void updateFootstepParticles(float dt);
    void observeDamageParticles();
    void renderNotifications(bb::RenderWindow& window) const;

    void onTick(float tick_step);

    bool acceptsPlayerInput() const { return !chat_ui.isActive() && chat_close_cooldown <= 0.0f; }

    std::string debugString();

public:

    bool isLocalSession() const { return local_server.has_value(); }

    void saveLocalWorld();

    ClientGameState(Game* game, std::filesystem::path world_path, uint16_t network_port, std::string nickname);

    ClientGameState(Game* game, std::string name, unsigned int seed, GenerationProperties generation_properties, uint16_t network_port, std::string nickname);

    ClientGameState(Game* game, const std::string& host, uint16_t port, std::string nickname);

    ~ClientGameState() override;

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
    void onAppSuspended() override;
    void onAppResumed() override;

    bool alwaysUpdated() const override;

    static constexpr uint16_t DEFAULT_PORT = GameServer::DEFAULT_PORT;
};

#endif // CLIENT_GAME_STATE_HPP
