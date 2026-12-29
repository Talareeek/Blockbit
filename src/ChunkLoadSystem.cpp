#include "../include/ChunkLoadSystem.hpp"
#include "../include/PlayerControlledComponent.hpp"
#include "../include/TransformComponent.hpp"

#include <algorithm>
#include <cstdlib>
#include <unordered_set>
#include <vector>

void ChunkLoadSystem(ServerWorld& world, float /*dt*/)
{
    // Load the player's current chunk and its direct neighbours immediately
    // (physics/placement expects them), then trickle the rest of the lazy
    // range a single chunk per tick. Generating all 19 columns in one tick
    // caused a multi-frame stall for everyone when a player joined or crossed
    // into fresh terrain; streaming is paced separately on the network side.
    constexpr int IMMEDIATE_LOAD_DISTANCE = 1;
    constexpr int MAX_DEFERRED_LOADS_PER_TICK = 1;

    struct Candidate
    {
        int chunk_position;
        int distance;
    };

    std::vector<Candidate> candidates;

    for (auto& [id, entity] : world.getEntities())
    {
        if (!entity.hasComponent<PlayerControlledComponent>()) continue;
        if (!entity.hasComponent<TransformComponent>()) continue;

        int player_chunk = entity.getComponent<TransformComponent>().chunkPosition();

        for (int offset = -ServerWorld::LAZY_DISTANCE; offset <= ServerWorld::LAZY_DISTANCE; ++offset)
        {
            int chunk_position = player_chunk + offset;
            auto it = world.getChunks().find(chunk_position);
            if (it != world.getChunks().end() && it->second.generated) continue;
            candidates.push_back({chunk_position, std::abs(offset)});
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b)
              {
                  if (a.distance != b.distance) return a.distance < b.distance;
                  return a.chunk_position < b.chunk_position;
              });

    std::unordered_set<int> handled;
    int deferred = 0;
    for (const Candidate& candidate : candidates)
    {
        if (!handled.insert(candidate.chunk_position).second) continue;
        if (candidate.distance > IMMEDIATE_LOAD_DISTANCE &&
            deferred >= MAX_DEFERRED_LOADS_PER_TICK)
            continue;

        world.loadOrCreateChunk(candidate.chunk_position);
        if (candidate.distance > IMMEDIATE_LOAD_DISTANCE) ++deferred;
    }

    world.refreshChunkStates();
}
