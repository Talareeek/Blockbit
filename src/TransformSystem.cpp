#include "../include/TransformSystem.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/GameCommon.hpp"
#include "../include/Entity.hpp"
#include "../include/ServerWorld.hpp"

void TransformSystem(ServerWorld& world, uint64_t tick)
{
    for(auto& [id, entity] : world.getEntities())
    {
        if(!entity.hasComponent<TransformComponent>()) continue;

        auto& transform = entity.getComponent<TransformComponent>();

        if(!world.isChunkLoaded(transform.chunkPosition())) continue;

        if(transform.moved())
        {
            if(transform.movedBetweenChunks())
            {
                int previous_chunk = transform.previousChunkPosition();
                int current_chunk = transform.chunkPosition();

                // ChunkUnloadSystem runs before TransformSystem. When a
                // teleport moves the player outside the old chunk's lazy
                // range, that chunk may already have been saved and erased.
                // getChunk() would recreate it as an empty, ungenerated
                // placeholder; the next unload pass could then save that
                // placeholder over the real chunk sidecars (including chest
                // contents).
                auto& chunks = world.getChunks();
                if (auto previous_it = chunks.find(previous_chunk); previous_it != chunks.end())
                {
                    previous_it->second.entity_ids.erase(id);
                    previous_it->second.dirty = true;
                }

                auto current_it = chunks.find(current_chunk);
                if (current_it != chunks.end())
                {
                    current_it->second.entity_ids.insert(id);
                    current_it->second.dirty = true;
                }
            }

            transform.previous_position = transform.position;
        }

        if(transform.position.y < -50 && entity.hasComponent<HealthComponent>())
        {
            auto& health = entity.getComponent<HealthComponent>();

            health.health -= 1;
            health.since_last_damaged = 0.0f;
            health.markModified(tick);
        }
    }
}
