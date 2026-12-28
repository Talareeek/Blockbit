#include "../include/HungerSystem.hpp"
#include "../include/HungerComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/PlayerControlledComponent.hpp"
#include "../include/StaminaComponent.hpp"
#include "../include/TransformComponent.hpp"

#include <algorithm>
#include <cmath>

namespace
{
constexpr float EXHAUSTION_THRESHOLD = 4.0f;
constexpr float REGENERATION_INTERVAL = 0.5f;

void applyExhaustion(HungerComponent& hunger)
{
    while(hunger.exhaustion >= EXHAUSTION_THRESHOLD)
    {
        hunger.exhaustion -= EXHAUSTION_THRESHOLD;
        if(hunger.saturation > 0.0f)
            hunger.saturation = std::max(0.0f, hunger.saturation - 1.0f);
        else
            hunger.hunger = std::max(0.0f, hunger.hunger - 1.0f);
    }
}
}

void HungerSystem(ServerWorld& world, float dt, uint64_t tick)
{
    for(auto& [id, entity] : world.getEntities())
    {
        if(!entity.hasComponent<HungerComponent>()) continue;
        if(entity.hasComponent<TransformComponent>() &&
           !world.isChunkLoaded(entity.getComponent<TransformComponent>().chunkPosition())) continue;

        auto& hunger = entity.getComponent<HungerComponent>();
        const float previous_hunger = hunger.hunger;
        const float previous_saturation = hunger.saturation;
        const float previous_exhaustion = hunger.exhaustion;

        PlayerControlledComponent* player = nullptr;
        if(entity.hasComponent<PlayerControlledComponent>())
        {
            player = &entity.getComponent<PlayerControlledComponent>();
            if(player->pending_exhaustion > 0.0f)
            {
                hunger.exhaustion += player->pending_exhaustion;
                player->pending_exhaustion = 0.0f;
            }

            bool sprinting = false;
            if(hunger.hunger > 30.0f && player->move_sprint &&
               std::abs(player->move_intent.x) > 0.01f &&
               entity.hasComponent<StaminaComponent>())
            {
                const auto& stamina = entity.getComponent<StaminaComponent>();
                const float gate = stamina.since_last_drain <= 0.0f
                    ? 0.0f
                    : StaminaComponent::MIN_TO_START_SPRINT;
                sprinting = stamina.stamina > gate;
            }
            if(sprinting)
                hunger.exhaustion += HungerComponent::SPRINT_EXHAUSTION_PER_SECOND * dt;
        }

        applyExhaustion(hunger);

        if(entity.hasComponent<HealthComponent>())
        {
            auto& health = entity.getComponent<HealthComponent>();
            if(player && hunger.hunger >= 90.0f && hunger.saturation > 0.0f &&
               health.damageable && health.health < health.max_health)
            {
                hunger.regeneration_accumulator += dt;
                while(hunger.regeneration_accumulator >= REGENERATION_INTERVAL &&
                      hunger.hunger >= 90.0f && hunger.saturation > 0.0f &&
                      health.health < health.max_health)
                {
                    ++health.health;
                    health.markModified(tick);
                    hunger.exhaustion += HungerComponent::REGENERATION_EXHAUSTION;
                    hunger.regeneration_accumulator -= REGENERATION_INTERVAL;
                    applyExhaustion(hunger);
                }
            }
            else
            {
                hunger.regeneration_accumulator = 0.0f;
            }

            if(hunger.hunger > 0.0f || !health.damageable || health.health == 0)
            {
                hunger.damage_accumulator = 0.0f;
            }
            else
            {
                hunger.damage_accumulator += dt;
                const uint32_t damage = static_cast<uint32_t>(hunger.damage_accumulator);
                if(damage > 0)
                {
                    hunger.damage_accumulator -= static_cast<float>(damage);
                    health.health = health.health > damage ? health.health - damage : 0;
                    health.since_last_damaged = 0.0f;
                    health.markModified(tick);
                }
            }
        }

        if(previous_hunger != hunger.hunger ||
           previous_saturation != hunger.saturation ||
           previous_exhaustion != hunger.exhaustion)
            hunger.markModified(tick);
    }
}
