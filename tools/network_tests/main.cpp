// Standalone regression tests for the snapshot reliability layer.
//
// Exercises the real GameServer + LoopbackServerTransport client loop, with
// deterministic realtime-lane fault injection (drop / duplicate / reorder) and
// a small reference client that decodes and applies snapshots exactly like
// ClientGameState's entity logic. No SDL/GL context is required.

#include "../../include/GameServer.hpp"
#include "../../include/GameRegistries.hpp"
#include "../../include/LoopbackServerTransport.hpp"
#include "../../include/NetworkConfig.hpp"
#include "../../include/Entity.hpp"
#include "../../include/TransformComponent.hpp"
#include "../../include/HealthComponent.hpp"
#include "../../include/NetworkInterpolationComponent.hpp"
#include "../../include/Packet.hpp"
#include "../../include/Settings.hpp"
#include "../../include/World.hpp"
#include "../../include/ServerWorld.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <unistd.h>

namespace
{
    int g_failures = 0;

#define CHECK(cond)                                                               \
    do                                                                            \
    {                                                                             \
        if (!(cond))                                                              \
        {                                                                         \
            std::cerr << "FAIL " << __FILE__ << ':' << __LINE__ << ": " #cond     \
                      << '\n';                                                    \
            ++g_failures;                                                         \
        }                                                                         \
    } while (0)

#define CHECK_EQ(a, b)                                                            \
    do                                                                            \
    {                                                                             \
        auto _a = (a);                                                            \
        auto _b = (b);                                                            \
        if (!(_a == _b))                                                          \
        {                                                                         \
            std::cerr << "FAIL " << __FILE__ << ':' << __LINE__ << ": " #a " == "  \
                      << #b << " (" << _a << " != " << _b << ")\n";              \
            ++g_failures;                                                         \
        }                                                                         \
    } while (0)

    struct SnapshotWithTick
    {
        SnapshotPacket packet;
    };

    SnapshotPacket decodeSnapshot(const ReceivedPacket& packet)
    {
        PacketReader reader(packet.payload.data(), packet.payload.size());
        return deserializeSnapshot(reader);
    }

    // Minimal ID client model: only entity init / delta / removal / full-reset
    // handling, mirroring ClientGameState::applySnapshot.
    struct ReferenceClient
    {
        std::unordered_map<UUID, Entity> entities;
        uint64_t latest_tick = 0;
        bool need_full_state = false;
        int accepted_snapshots = 0;
        int stale_snapshots = 0;
        std::unordered_set<UUID> unknown_updates;

        bool apply(const SnapshotPacket& snapshot)
        {
            if (snapshot.tick <= latest_tick)
            {
                ++stale_snapshots;
                return false;
            }

            latest_tick = snapshot.tick;
            ++accepted_snapshots;
            need_full_state = false;

            if (snapshot.full_reset)
            {
                entities.clear();
            }

            for (const auto& [id, tag] : snapshot.new_entities)
            {
                auto it = entities.find(id);
                if (it != entities.end())
                {
                    Tag payload = tag;
                    it->second.applyClientInit(payload);
                }
                else
                {
                    Entity entity(id);
                    Tag payload = tag;
                    entity.deserializeFromClientInit(payload);
                    entities.emplace(id, std::move(entity));
                }
            }

            for (const auto& [id, tag] : snapshot.updated_entities)
            {
                auto it = entities.find(id);
                if (it == entities.end())
                {
                    unknown_updates.insert(id);
                    need_full_state = true;
                    continue;
                }
                it->second.applyUpdate(tag);
            }

            for (UUID id : snapshot.removed_entities)
            {
                entities.erase(id);
            }

            return true;
        }

        bool has(UUID id) const { return entities.contains(id); }
        Entity* find(UUID id)
        {
            auto it = entities.find(id);
            return it == entities.end() ? nullptr : &it->second;
        }
    };

    struct ServerHarness
    {
        std::filesystem::path home;
        std::filesystem::path world_dir;
        LoopbackPair loopback;
        std::unique_ptr<GameServer> server;
        PlayerIdentity identity;
        UUID track_id{};
        ReferenceClient client;

        ServerHarness(const std::string& tag)
            : loopback(makeLoopbackPair())
        {
        }

        ~ServerHarness()
        {
            if (server) server.reset();
            std::error_code ec;
            std::filesystem::remove_all(world_dir, ec);
        }

        void start(const std::string& tag, uint16_t tick_rate = 4)
        {
            Settings::debug.default_server_tick_rate = tick_rate;

            home = std::filesystem::temp_directory_path() /
                   ("blockbit_network_tests_" + tag + "_" + std::to_string(::getpid()));
            std::filesystem::remove_all(home);
            std::filesystem::create_directories(home);
            ::setenv("HOME", home.c_str(), 1);

            world_dir = home / "Blockbit" / "saves" / "testworld";
            std::filesystem::create_directories(world_dir);

            GenerationProperties gp;
            gp.type = GenerationType::Flat;
            gp.base_height = 55.0f;
            gp.height_scale = 35.0f;
            gp.frequency = 0.035f;
            gp.amplitude = 1.0f;
            gp.persistence = 0.55f;
            {
                ServerWorld seed_world("testworld", world_dir, 12345, gp);
                seed_world.save();
            }

            server = std::make_unique<GameServer>(world_dir,
                                                  std::move(loopback.serverSide));

            CHECK(loopback.clientSide->connect("loopback", 0));
            identity = makeIdentityFromNickname("tester_" + tag);
            CHECK(loopback.clientSide->send(serializePacket(LoginPacket{identity}),
                                            TransportLane::Control));
        }

        std::vector<SnapshotPacket> updateAndCollectSnapshots(float dt = 0.25f)
        {
            server->update(dt);

            std::vector<SnapshotPacket> snapshots;
            for (const auto& packet : loopback.clientSide->poll())
            {
                if (packet.type == PacketType::Track)
                {
                    PacketReader reader(packet.payload.data(), packet.payload.size());
                    track_id = deserializeTrack(reader).id;
                }
                else if (packet.type == PacketType::Snapshot)
                {
                    snapshots.push_back(decodeSnapshot(packet));
                }
            }
            return snapshots;
        }

        void sendAck(uint64_t tick, bool request_full_state = false)
        {
            SnapshotAckPacket ack;
            ack.tick = tick;
            ack.request_full_state = request_full_state;
            CHECK(loopback.clientSide->send(serializePacket(ack), TransportLane::Control));
        }

        void setScripted(uint32_t drop = 0, uint32_t duplicate = 0,
                         uint32_t delay = 0, uint32_t max_delay = 1)
        {
            std::lock_guard<std::mutex> lock(loopback.channel->mutex);
            auto& sim = loopback.channel->simulation;
            sim.enabled = true;
            sim.realtime_drop_probability = 0.0;
            sim.realtime_duplicate_probability = 0.0;
            sim.realtime_delay_probability = 0.0;
            sim.max_delay_packets = max_delay;
            sim.drop_next_realtime_packets = drop;
            sim.duplicate_next_realtime_packets = duplicate;
            sim.delay_next_realtime_packets = delay;
        }

        bool receiveIntoModel(const SnapshotPacket& snapshot)
        {
            return client.apply(snapshot);
        }
    };

    Entity makeTestEntity(UUID id, double x = 5.0)
    {
        Entity entity(id);
        TransformComponent transform({x, 5.0}, {1.0, 1.0}, bb::degrees(0.0f));
        transform.previous_position = transform.position;
        transform.render_position = transform.position;
        entity.addComponent<TransformComponent>(std::move(transform));
        entity.addComponent<HealthComponent>(HealthComponent(100, 100, true));
        return entity;
    }

    void testInitialSnapshotAndAckValidation(ServerHarness& h)
    {
        auto snapshots = h.updateAndCollectSnapshots();
        CHECK(!snapshots.empty());
        if (snapshots.empty()) return;

        const SnapshotPacket& first = snapshots.back();
        CHECK_EQ(first.tick, static_cast<uint64_t>(1));
        CHECK(h.track_id != UUID{});
        CHECK(first.new_entities.contains(h.track_id));
        CHECK(!first.full_reset);

        // Future / arbitrary ACK must not advance the confirmed baseline.
        h.sendAck(first.tick + 1000);
        auto snapshots2 = h.updateAndCollectSnapshots();
        CHECK(!snapshots2.empty());
        if (!snapshots2.empty())
        {
            CHECK(snapshots2.back().new_entities.contains(h.track_id));
        }

        // Valid ACK confirms the player init.
        const uint64_t latest = snapshots2.empty() ? first.tick : snapshots2.back().tick;
        h.sendAck(latest);
        auto snapshots3 = h.updateAndCollectSnapshots();
        CHECK(!snapshots3.empty());
        if (!snapshots3.empty())
        {
            CHECK(!snapshots3.back().new_entities.contains(h.track_id));
        }
        h.client.apply(snapshots3.empty() ? first : snapshots3.back());
        if (!snapshots3.empty()) h.sendAck(snapshots3.back().tick);
    }

    void testDroppedNewEntityAndCumulativeUpdate(ServerHarness& h)
    {
        auto initial = h.updateAndCollectSnapshots();
        CHECK(!initial.empty());
        uint64_t last_tick = initial.empty() ? 0 : initial.back().tick;
        if (!initial.empty()) h.sendAck(last_tick);

        // Add entity X and drop the first snapshot that carries its init.
        UUID x = generateUUID();
        h.server->getWorld().addEntity(makeTestEntity(x, 8.0));
        h.setScripted(/*drop=*/1);
        auto dropped = h.updateAndCollectSnapshots();
        CHECK(dropped.empty());
        // No ACK was received for the dropped packet.

        auto retry = h.updateAndCollectSnapshots();
        CHECK(!retry.empty());
        if (!retry.empty())
        {
            CHECK(retry.back().new_entities.contains(x));
            h.sendAck(retry.back().tick);
            CHECK(h.client.apply(retry.back()));
        }

        // Confirm X known, then modify it and drop that snapshot too.
        auto confirm = h.updateAndCollectSnapshots();
        CHECK(!confirm.empty());
        if (!confirm.empty())
        {
            CHECK(!confirm.back().new_entities.contains(x));
            h.sendAck(confirm.back().tick);
            CHECK(h.client.apply(confirm.back()));
        }

        Entity& x_entity = h.server->getWorld().getEntity(x);
        x_entity.getComponent<TransformComponent>().position.x = 12.5;
        x_entity.getComponent<TransformComponent>().markModified(h.server->getTick() + 1);

        h.setScripted(/*drop=*/1);
        auto dropped_update = h.updateAndCollectSnapshots();
        CHECK(dropped_update.empty());

        auto recovered_update = h.updateAndCollectSnapshots();
        CHECK(!recovered_update.empty());
        if (!recovered_update.empty())
        {
            const auto& snap = recovered_update.back();
            auto it = snap.updated_entities.find(x);
            CHECK(it != snap.updated_entities.end());
            CHECK(snap.new_entities.contains(x) == false);
            h.client.apply(snap);
            Entity* client_x = h.client.find(x);
            CHECK(client_x != nullptr);
            if (client_x && client_x->hasComponent<TransformComponent>())
            {
                CHECK(client_x->getComponent<TransformComponent>().position.x == 12.5);
            }
            h.sendAck(snap.tick);
        }

        // Removal dropped once must be repeated; after ACK it disappears.
        h.server->getWorld().removeEntity(x);
        h.setScripted(/*drop=*/1);
        auto dropped_removal = h.updateAndCollectSnapshots();
        CHECK(dropped_removal.empty());

        auto retry_removal = h.updateAndCollectSnapshots();
        CHECK(!retry_removal.empty());
        if (!retry_removal.empty())
        {
            CHECK(retry_removal.back().removed_entities.contains(x));
            CHECK(h.client.apply(retry_removal.back()));
            h.sendAck(retry_removal.back().tick);
        }

        auto after_removal = h.updateAndCollectSnapshots();
        if (!after_removal.empty())
        {
            CHECK(!after_removal.back().removed_entities.contains(x));
            h.sendAck(after_removal.back().tick);
        }
    }

    void testDuplicateAndIdempotentInit(ServerHarness& h)
    {
        auto base = h.updateAndCollectSnapshots();
        if (!base.empty()) h.sendAck(base.back().tick);

        UUID y = generateUUID();
        h.server->getWorld().addEntity(makeTestEntity(y, 20.0));
        h.setScripted(/*drop=*/0, /*duplicate=*/1);

        auto duplicated = h.updateAndCollectSnapshots();
        CHECK(duplicated.size() >= 2);
        if (!duplicated.empty())
        {
            CHECK(h.client.apply(duplicated.front()));
            Entity* client_y = h.client.find(y);
            CHECK(client_y != nullptr);
            if (client_y)
            {
                client_y->addComponent<NetworkInterpolationComponent>(
                    NetworkInterpolationComponent{});
                CHECK(client_y->hasComponent<NetworkInterpolationComponent>());
            }

            // Second copy has the same tick and is rejected as stale by the
            // snapshot ordering guard; state remains intact.
            CHECK(!h.client.apply(duplicated.back()));
            CHECK(h.client.find(y) != nullptr);
            CHECK(h.client.find(y)->hasComponent<NetworkInterpolationComponent>());
        }

        // ACK lost: next snapshot repeats Y in new_entities. Applying it over
        // the existing client entity must be idempotent (no recreate, marker
        // component survives, transform updated).
        h.server->getWorld().getEntity(y).getComponent<TransformComponent>().position.x = 21.0;
        h.server->getWorld().getEntity(y).getComponent<TransformComponent>().markModified(h.server->getTick() + 1);
        auto repeated = h.updateAndCollectSnapshots();
        CHECK(!repeated.empty());
        if (!repeated.empty())
        {
            CHECK(repeated.back().new_entities.contains(y));
            CHECK(h.client.apply(repeated.back()));
            Entity* client_y = h.client.find(y);
            CHECK(client_y != nullptr);
            if (client_y)
            {
                CHECK(client_y->hasComponent<NetworkInterpolationComponent>());
                CHECK(client_y->getComponent<TransformComponent>().position.x == 21.0);
            }
            h.sendAck(repeated.back().tick);
        }
    }

    void testReorderAndDelay(ServerHarness& h)
    {
        auto base = h.updateAndCollectSnapshots();
        if (!base.empty()) h.sendAck(base.back().tick);

        UUID z = generateUUID();
        h.server->getWorld().addEntity(makeTestEntity(z, 30.0));
        h.setScripted(/*drop=*/0, /*duplicate=*/0, /*delay=*/1, /*max_delay=*/1);

        auto delayed_round = h.updateAndCollectSnapshots();
        // Snapshot from the delayed send was held back, not delivered yet.
        bool has_z_early = false;
        for (const auto& s : delayed_round)
        {
            if (s.new_entities.contains(z)) has_z_early = true;
        }
        CHECK(!has_z_early);

        auto next_round = h.updateAndCollectSnapshots();
        // Both the newer snapshot and the released older one should arrive;
        // the newer is delivered first.
        CHECK(next_round.size() >= 1);
        bool saw_newer = next_round.size() >= 2;
        if (saw_newer)
        {
            CHECK(next_round[0].tick > next_round[1].tick);
        }
        for (const auto& snap : next_round)
        {
            if (snap.tick > h.client.latest_tick)
            {
                CHECK(h.client.apply(snap));
            }
            else
            {
                CHECK(!h.client.apply(snap));
            }
        }
        CHECK(h.client.latest_tick > 0);
        const uint64_t newest = h.client.latest_tick;
        h.sendAck(newest);
        auto after = h.updateAndCollectSnapshots();
        if (!after.empty())
        {
            CHECK(!after.back().new_entities.contains(z));
            h.sendAck(after.back().tick);
        }
    }

    void testUnknownUpdateRequestsFullResetAndTimeout(ServerHarness& h)
    {
        auto base = h.updateAndCollectSnapshots();
        if (!base.empty()) h.sendAck(base.back().tick);

        UUID w = generateUUID();
        h.server->getWorld().addEntity(makeTestEntity(w, 40.0));
        auto with_w = h.updateAndCollectSnapshots();
        CHECK(!with_w.empty());
        uint64_t ack_tick = with_w.empty() ? 0 : with_w.back().tick;
        // Confirm server-side that the client knows W, but intentionally do
        // NOT feed W to the reference client.
        h.sendAck(ack_tick);

        h.server->getWorld().getEntity(w).getComponent<TransformComponent>().position.x = 41.0;
        h.server->getWorld().getEntity(w).getComponent<TransformComponent>().markModified(h.server->getTick() + 1);
        auto update_w = h.updateAndCollectSnapshots();
        CHECK(!update_w.empty());
        if (!update_w.empty())
        {
            const auto& snap = update_w.back();
            CHECK(snap.updated_entities.contains(w));
            // Reference client does not know W -> flags unknown update.
            h.client.apply(snap);
            CHECK(h.client.need_full_state);
            CHECK(!h.client.has(w));
            // Immediate ACK requesting full state.
            h.sendAck(snap.tick, true);
        }

        auto reset_snapshot = h.updateAndCollectSnapshots();
        CHECK(!reset_snapshot.empty());
        if (!reset_snapshot.empty())
        {
            const auto& snap = reset_snapshot.back();
            CHECK(snap.full_reset);
            CHECK(snap.new_entities.contains(w));
            CHECK(h.client.apply(snap));
            CHECK(h.client.has(w));
            h.sendAck(snap.tick);
        }

        auto after_reset = h.updateAndCollectSnapshots();
        CHECK(!after_reset.empty());
        if (!after_reset.empty())
        {
            CHECK(!after_reset.back().full_reset);
            h.sendAck(after_reset.back().tick);
            h.client.apply(after_reset.back());
        }

        // Now stop ACKing entirely. tick_rate == 4 -> timeout after 8 ticks.
        uint64_t progress_tick = h.server->getTick();
        bool saw_timeout_reset = false;
        SnapshotPacket timeout_snapshot;
        for (int i = 0; i < 12; ++i)
        {
            auto snaps = h.updateAndCollectSnapshots();
            for (const auto& snap : snaps)
            {
                if (snap.full_reset)
                {
                    saw_timeout_reset = true;
                    timeout_snapshot = snap;
                    break;
                }
            }
            if (saw_timeout_reset) break;
        }
        CHECK(h.server->getTick() > progress_tick + 8);
        CHECK(saw_timeout_reset);
        if (saw_timeout_reset)
        {
            CHECK(timeout_snapshot.new_entities.contains(w));
            CHECK(h.client.apply(timeout_snapshot));
            h.sendAck(timeout_snapshot.tick);
            auto resumed = h.updateAndCollectSnapshots();
            CHECK(!resumed.empty());
            if (!resumed.empty())
            {
                CHECK(!resumed.back().full_reset);
                h.sendAck(resumed.back().tick);
            }
        }
    }

    void testRequestFullStateExplicit(ServerHarness& h)
    {
        auto base = h.updateAndCollectSnapshots();
        if (!base.empty()) h.sendAck(base.back().tick);

        // Explicit client request on an ACK (as sent after app resume).
        h.sendAck(base.empty() ? 0 : base.back().tick, true);
        auto snapshots = h.updateAndCollectSnapshots();
        CHECK(!snapshots.empty());
        if (!snapshots.empty())
        {
            CHECK(snapshots.back().full_reset);
            CHECK(snapshots.back().new_entities.contains(h.track_id));
            h.sendAck(snapshots.back().tick);
        }
    }
}

void testNetworkConfigHelpers()
{
    Settings::network = Settings::Network{};
    auto config = makeRtcConfigurationFromSettings();
    CHECK_EQ(config.iceServers.size(), static_cast<std::size_t>(1));

    Settings::network.ice_servers.push_back(
        Settings::IceServerConfig{"turn:turn.example.com:3478", "user", "pass"});
    config = makeRtcConfigurationFromSettings();
    CHECK_EQ(config.iceServers.size(), static_cast<std::size_t>(2));
    Settings::network = Settings::Network{};

    CHECK_EQ(buildSignalingUrl("example.com", 34501, false),
             std::string("ws://example.com:34501/client"));
    CHECK_EQ(buildSignalingUrl("example.com", 34501, true),
             std::string("wss://example.com:34501/client"));
    CHECK_EQ(buildSignalingUrl("wss://example.com", 34501, false),
             std::string("wss://example.com:34501/client"));
    CHECK_EQ(buildSignalingUrl("ws://example.com", 34501, true),
             std::string("wss://example.com:34501/client"));
    CHECK_EQ(buildSignalingUrl("https://example.com/", 34501, false),
             std::string("wss://example.com:34501/client"));
}

int main()
{
    registerVanillaContent();
    testNetworkConfigHelpers();

    {
        ServerHarness h("main");
        h.start("main", 4);
        testInitialSnapshotAndAckValidation(h);
        testDroppedNewEntityAndCumulativeUpdate(h);
        testDuplicateAndIdempotentInit(h);
        testReorderAndDelay(h);
        testRequestFullStateExplicit(h);
    }
    {
        ServerHarness h("reset");
        h.start("reset", 4);
        testUnknownUpdateRequestsFullResetAndTimeout(h);
    }

    if (g_failures != 0)
    {
        std::cerr << g_failures << " network test assertion(s) failed\n";
        return 1;
    }
    std::cout << "All network tests passed\n";
    return 0;
}
