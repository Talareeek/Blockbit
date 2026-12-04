#include "../include/ChunkUnloadSystem.hpp"
#include "../include/PlayerControlledComponent.hpp"

#include <algorithm>
#include <vector>

void ChunkUnloadSystem(ServerWorld& world)
{
    std::vector<int> to_evict;
    to_evict.reserve(world.getChunks().size());

    for (const auto& [chunk_position, chunk] : world.getChunks())
    {
        if (world.chunkState(chunk_position) == ChunkState::Unloaded)
        {
            to_evict.push_back(chunk_position);
        }
    }

    for (int chunk_position : to_evict)
    {
        world.saveChunk(chunk_position);

        // Keep the chunk resident if its block entity sidecar could not be
        // written. Evicting it would discard the only copy of chest contents.
        const Chunk& saved_chunk = world.getChunks().at(chunk_position);
        const bool block_entities_saved = std::none_of(
            saved_chunk.block_entities.begin(), saved_chunk.block_entities.end(),
            [](const auto& entry) { return entry.second && entry.second->dirty; });
        if (!block_entities_saved) continue;

        // Collect entities to remove from ECS before erasing the chunk — they'll
        // come back next time the chunk is loaded (loadChunkEntities re-adds).
        // Players are never evicted this way: their presence IS what keeps a
        // chunk loaded, so a player's chunk cannot be in Unloaded state.
        std::vector<UUID> entity_ids(
            world.getChunks().at(chunk_position).entity_ids.begin(),
            world.getChunks().at(chunk_position).entity_ids.end());

        for (UUID id : entity_ids)
        {
            if (!world.doesEntityExist(id)) continue;
            if (world.getEntity(id).hasComponent<PlayerControlledComponent>()) continue;
            world.removeEntity(id);
        }

        world.getChunks().erase(chunk_position);
        world.getBlockUpdatePipeline().dropChunk(chunk_position);
    }
}
