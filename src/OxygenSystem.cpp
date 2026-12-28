#include <iostream>

#include "../include/OxygenSystem.hpp"
#include "../include/OxygenComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/PhysicsSystem.hpp"

void OxygenSystem(ServerWorld& world, float dt, uint64_t tick)
{
    for(auto& [id, entity] : world.getEntities())
    {
        if(!entity.hasComponent<TransformComponent>() || !entity.hasComponent<OxygenComponent>()) continue;

        auto& transform = entity.getComponent<TransformComponent>();
        auto& oxygen = entity.getComponent<OxygenComponent>();

        float previous_oxygen = oxygen.oxygen;

        if(isSubmerged(world, transform)) oxygen.oxygen = std::max(0.0f, oxygen.oxygen - OxygenComponent::DRAIN_RATE * dt);
        else oxygen.oxygen = std::min(OxygenComponent::DEFAULT_MAX, oxygen.oxygen + OxygenComponent::REGEN_RATE * dt);

        if(previous_oxygen != oxygen.oxygen) oxygen.markModified(tick);

        if(!entity.hasComponent<HealthComponent>()) continue;
        
        auto& health = entity.getComponent<HealthComponent>();

        if(oxygen.oxygen != 0.0f || !health.damageable || health.health == 0) {
            oxygen.damage_accumulator = 0.0f;
            continue;
        }

        oxygen.damage_accumulator += OxygenComponent::DRAIN_RATE * dt;
        const uint32_t damage = static_cast<uint32_t>(oxygen.damage_accumulator);
        if(damage == 0) continue;

        oxygen.damage_accumulator -= static_cast<float>(damage);
        health.health = (health.health > damage) ? health.health - damage : 0;
        health.since_last_damaged = 0.0f;
    }
}
