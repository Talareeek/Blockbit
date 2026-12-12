#include "../include/HungerSystem.hpp"
#include "../include/HungerComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/TransformComponent.hpp"

#include <algorithm>

void HungerSystem(ServerWorld& world, float dt)
{
    for(auto& [id, entity] : world.getEntities())
    {
        if(!entity.hasComponent<HungerComponent>()) continue;
        if(entity.hasComponent<TransformComponent>() &&
           !world.isChunkLoaded(entity.getComponent<TransformComponent>().chunkPosition())) continue;

        auto& hunger = entity.getComponent<HungerComponent>();
        const float previous = hunger.hunger;
        hunger.hunger = std::max(0.0f, hunger.hunger - HungerComponent::DRAIN_RATE * dt);
        if(previous != hunger.hunger) hunger.dirty = true;

        if(!entity.hasComponent<HealthComponent>()) continue;
        auto& health = entity.getComponent<HealthComponent>();
        if(hunger.hunger > 0.0f || !health.damageable || health.health == 0)
        {
            hunger.damage_accumulator = 0.0f;
            continue;
        }

        hunger.damage_accumulator += dt;
        const uint32_t damage = static_cast<uint32_t>(hunger.damage_accumulator);
        if(damage == 0) continue;
        hunger.damage_accumulator -= static_cast<float>(damage);
        health.health = health.health > damage ? health.health - damage : 0;
        health.since_last_damaged = 0.0f;
        health.dirty = true;
    }
}
