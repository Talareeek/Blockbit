#ifndef GAME_SERVER_HPP
#define GAME_SERVER_HPP

#include <filesystem>

#include "Settings.hpp"
#include "ServerWorld.hpp"
#include "ServerTransport.hpp"
#include "Input.hpp"
#include "View.hpp"
#include "PlayerIdentity.hpp"
#include "Notification.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <deque>
#include <queue>
#include <vector>
#include <functional>
#include <cstdint>

enum class ServerMode
{
    Listen,
    Dedicated
};

struct ClientData
{
    std::unordered_set<int> known_chunks;

    // Entity baseline confirmed by the client's SnapshotAck covering
    // last_acked_tick. Snapshot content is built relative to this baseline,
    // never mutated while building/sending a packet: realtime snapshots may
    // be dropped, and unacked additions/removals are repeated until a later
    // ACK confirms them.
    std::unordered_set<UUID> known_entities;
    std::unordered_map<UUID, uint64_t> pending_additions; // id -> first sent tick
    std::unordered_map<UUID, uint64_t> pending_removals;  // id -> first sent tick (0 = queued)
    std::deque<uint64_t> sent_snapshot_ticks;

    uint64_t last_acked_tick = 0;
    uint64_t last_ack_progress_tick = 0;
    uint64_t last_sent_snapshot_tick = 0;

    // Full-reset snapshots are retried every tick until the client ACKs the
    // latest full-reset tick. Any stale ACK keeps the reset pending.
    bool full_reset_pending = false;
    uint64_t full_reset_sent_tick = 0;

    // Token bucket pacing bulk chunk streaming so a joining/moving client is
    // not flooded with all 19 nearby chunks in a single server tick.
    double chunk_stream_tokens = 32.0 * 1024.0;

    PlayerIdentity identity;

    std::unique_ptr<ServerView> content_view;

    // Highest InputPacket.seq already applied for this client. Echoed back
    // in every SnapshotPacket so the client can drop acknowledged pending
    // inputs and replay the rest on top of the authoritative snapshot
    // (reconciliation path in ClientGameState::applySnapshot).
    uint64_t last_input_seq_applied = 0;
};

struct BanEntry
{
    uint64_t    identity_id = 0;
    std::string nickname;   // Display-name hint recorded at ban time.
    std::string reason;
    std::string banned_at; // ISO-8601 UTC string, e.g. "2026-10-24T18:32:07Z"
};

class GameServer
{
private:

    ServerMode mode;

    // Where ops.json and banned.json live. For Listen mode this is the world
    // directory (same as today). For Dedicated/headless this is the server
    // directory (worlds/ is a subdirectory of this).
    std::filesystem::path server_path;

    ServerWorld world;

    std::unique_ptr<ServerTransport> transport;
    bool save_on_destruct = true;
    ServerNotificationService notifications;
    bool notify_player_join = true;

    std::unordered_map<uint32_t, ClientData> clients;
    std::unordered_map<uint64_t, UUID> identity_to_entity;

    std::unordered_set<uint32_t> known_clients;

    struct QueuedInputBatch
    {
        uint64_t seq = 0;
        std::vector<Input> inputs;
    };
    std::unordered_map<uint32_t, std::deque<QueuedInputBatch>> remote_input_queues;

    uint16_t tick_rate = Settings::debug.default_server_tick_rate;
    uint32_t max_ticks_per_frame = 10;
    uint64_t tick = 0;
    uint32_t sprint_ticks_remaining = 0;
    bb::Clock update_clock;

    // Block updates run at a fixed 20 Hz regardless of server tick_rate. The
    // pipeline carries its own tick counter so scheduleTick(delay=N) is in
    // 20 Hz units (one block-tick = 50 ms), decoupled from server tick scale.
    static constexpr float BLOCK_UPDATE_STEP = 1.0f / 20.0f;
    float block_update_accumulator = 0.0f;
    uint64_t block_update_tick = 0;

    // Periodic sweep over the global itemInstances map so UUIDs attached to
    // destroyed stacks (eaten food, burned tools, overfull drops that got
    // yeeted) stop bloating memory. Cursor stacks of open views are kept
    // alive by polling each ServerView::collectLiveInstanceIDs. Interval is
    // intentionally long — 30 s — so the cost is negligible per-tick.
    static constexpr float ITEM_INSTANCE_GC_INTERVAL = 30.0f;
    float item_instance_gc_accumulator = 0.0f;
    void runItemInstanceGC();

    uint32_t consecutive_tick_exceptions = 0;
    bool unrecoverable = false;

    // Externalized bits of StatusResponse. Headless loads these from
    // config.json; Listen keeps the defaults.
    std::string server_name        = "Blockbit Server";
    std::string server_description = "A server for Blockbit game";
    std::unordered_set<std::string> server_tags{"pvp", "smp", "blockbit", "official"};
    uint32_t    max_players        = 20;

    void spawnPlayerFor(const PlayerIdentity& identity);
    void respawnPlayerFor(const PlayerIdentity& identity);
    void deactivatePlayerFor(const PlayerIdentity& identity);

    void sendChunkTo(uint32_t client_id, int around_chunk_position);
    void streamChunksToClients(float dt);

    void syncConnections();
    void processIncoming();
    void broadcastBlockUpdates();
    void broadcastSnapshot();
    void broadcastParticleBursts();

    void updatePlayerEntityConnections();

    void dispatchPendingViewOpens();
    void updateContentViews();

    void handleAdminRequest(uint32_t client_id, const std::string& nickname, const struct AdminRequestPacket& request);

    // Operator roster keyed by stable identity id. The string payload is the
    // display-name hint recorded at the time the operator was granted.
    std::unordered_map<uint64_t, std::string> operators;
    std::filesystem::path operatorsFilePath() const;
    std::filesystem::path legacyOperatorsFilePath() const; // ops.txt (pre-migration)
    void loadOperators();
    void saveOperators() const;

    std::unordered_map<uint64_t, BanEntry> bans;
    std::filesystem::path bansFilePath() const;
    void loadBans();
    void saveBans() const;

public:

    // Listen-mode constructors: server_path doubles as world_path.
    GameServer(std::filesystem::path world_path, std::unique_ptr<ServerTransport> transport);
    GameServer(std::string name, unsigned int seed, GenerationProperties generation_properties, std::unique_ptr<ServerTransport> transport);

    // Dedicated server constructor (legacy): world_path doubles as server_path.
    GameServer(std::filesystem::path world_path, std::unique_ptr<ServerTransport> transport, ServerMode mode);

    // Dedicated server with an explicit server directory (headless with config.json).
    // server_root is where ops.json / banned.json / config.json live;
    // world_path is <server_root>/worlds/<name>/.
    GameServer(std::filesystem::path server_root, std::filesystem::path world_path, std::unique_ptr<ServerTransport> transport);
    GameServer(std::filesystem::path server_root, std::string name, unsigned int seed, GenerationProperties generation_properties, std::unique_ptr<ServerTransport> transport);

    void update(float dt);
    void requestTickSprint(uint32_t count) { sprint_ticks_remaining += count; }
    bool consumeTickSprint() { if (sprint_ticks_remaining == 0) return false; --sprint_ticks_remaining; return true; }

    World& getWorld() { return world; }

    void saveWorld() { world.save(); }

    void sendChat(const std::wstring& nickname, const std::wstring& message);

    // Replies to a specific client as a system chat line. Used to deliver
    // command output/errors back to the issuing player.
    void sendSystemMessageTo(uint32_t clientId, const std::wstring& message);

    void sendSystemMessageToAll(const std::wstring& message);
    uint8_t sendNotificationToAll(Notification notification);
    void overrideNotification(const NotificationOverride& notification);

    std::function<void(std::wstring)> onChatBroadcast;

    bool isOperator(const std::string& nickname) const;
    void addOperator(const std::string& nickname);
    void removeOperator(const std::string& nickname);

    bool isBanned(const std::string& nickname) const;
    const BanEntry* findBan(const std::string& nickname) const;
    void addBan(const std::string& nickname, const std::string& reason);
    bool removeBan(const std::string& nickname);

    // Snapshots for admin tooling (panel / network admin ops). Sorted by name.
    std::vector<BanEntry>    listBans() const;
    std::vector<std::string> listOperatorNicknames() const;

    // Look up an active client's connection id by their login nickname. Returns
    // std::nullopt if nobody with that nickname is currently connected.
    std::optional<uint32_t> findClientIdByNickname(const std::string& nickname) const;
    std::vector<std::string> connectedPlayerNicknames() const;

    // Returns the player entity UUID for a currently connected nickname,
    // std::nullopt if the nickname isn't logged in or the entity is gone.
    std::optional<UUID> findEntityByNickname(const std::string& nickname) const;

    // Sends a system message with the reason, then disconnects. Returns true if
    // the client was found and kicked, false otherwise.
    bool kickClient(const std::string& nickname, const std::wstring& reason);

    void applyServerName(std::string name)        { server_name = std::move(name); }
    void applyServerDescription(std::string desc) { server_description = std::move(desc); }
    void applyServerTags(const std::vector<std::string>& tags) { server_tags = {tags.begin(), tags.end()}; }
    void applyMaxPlayers(uint32_t n)              { max_players = n; }
    void applyTickRate(uint16_t rate)             { tick_rate = rate; }
    void applyMaxTicksPerFrame(uint32_t n)        { max_ticks_per_frame = n == 0 ? 1 : n; }
    void applyJoinNotification(bool enabled)      { notify_player_join = enabled; }

    const std::string& getServerName() const        { return server_name; }
    const std::string& getServerDescription() const { return server_description; }
    uint32_t           getMaxPlayers() const        { return max_players; }
    uint32_t           getMaxTicksPerFrame() const  { return max_ticks_per_frame; }

    ServerMode getMode() const { return mode; }

    static constexpr uint16_t DEFAULT_PORT = 34500;
    static constexpr uint32_t MAX_CONSECUTIVE_TICK_EXCEPTIONS = 100;

    ~GameServer();


    uint16_t getTickRate() const;
    uint64_t getTick() const { return tick; }

    float getTickStep() const;

    bool isUnrecoverable() const { return unrecoverable; }
};

extern bool isNicknameAllowed(std::string nickname);

#endif // GAME_SERVER_HPP
