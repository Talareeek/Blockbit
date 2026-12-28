#include "../include/EffectRegistry.hpp"
#include "../include/Entity.hpp"
#include "../include/HealthComponent.hpp"

std::unordered_map<EffectID, EffectDefinition> EffectRegistry::definitions;

static void damageEntity(Entity& entity, uint32_t amount, uint64_t tick)
{
    if (!entity.hasComponent<HealthComponent>()) return;

    auto& health = entity.getComponent<HealthComponent>();
    if (!health.damageable) return;

    health.health = (amount >= health.health) ? 0 : health.health - amount;
    health.since_last_damaged = 0.0f;
    health.markModified(tick);
}

static void healEntity(Entity& entity, uint32_t amount, uint64_t tick)
{
    if (!entity.hasComponent<HealthComponent>()) return;

    auto& health = entity.getComponent<HealthComponent>();
    health.health = std::min(health.health + amount, health.max_health);
    health.markModified(tick);
}

void EffectRegistry::init()
{
    definitions[EffectID::Regeneration] = EffectDefinition
    {
        .display_name = "Regeneration",
        .liquid_color = bb::Color(255, 120, 200),
        .tick = [](World&, Entity& entity, EffectInstance& instance, float, uint64_t tick)
        {
            healEntity(entity, instance.magnitude, tick);
        }
    };

    definitions[EffectID::Poison] = EffectDefinition
    {
        .display_name = "Poison",
        .liquid_color = bb::Color(110, 220, 70),
        .tick = [](World&, Entity& entity, EffectInstance& instance, float, uint64_t tick)
        {
            damageEntity(entity, instance.magnitude, tick);
        }
    };

    definitions[EffectID::Burning] = EffectDefinition
    {
        .display_name = "Burning",
        .liquid_color = bb::Color(255, 120, 40),
        .tick = [](World&, Entity& entity, EffectInstance& instance, float, uint64_t tick)
        {
            damageEntity(entity, instance.magnitude, tick);
        }
    };

    definitions[EffectID::Starving] = EffectDefinition
    {
        .display_name = "Starving",
        .liquid_color = bb::Color(170, 120, 60),
        .tick = [](World&, Entity& entity, EffectInstance& instance, float, uint64_t tick)
        {
            damageEntity(entity, instance.magnitude, tick);
        }
    };

    definitions[EffectID::BoundaryDistortion] = EffectDefinition
    {
        .display_name = "Boundary Distortion",
        .liquid_color = bb::Color(200, 80, 220),
        .tick = [](World&, Entity& entity, EffectInstance& instance, float, uint64_t tick)
        {
            if (!entity.hasComponent<HealthComponent>()) return;
            auto& health = entity.getComponent<HealthComponent>();

            const uint32_t floor = 1;
            const uint32_t drop  = instance.magnitude;
            health.max_health = (drop >= health.max_health || health.max_health - drop < floor)
                ? floor
                : health.max_health - drop;
            if (health.health > health.max_health) health.health = health.max_health;
            health.markModified(tick);
        }
    };

    // Speed and JumpBoost don't tick — their effect is applied as a
    // per-frame multiplier in Input.cpp by looking up the EffectsComponent.
    // A definition is still registered so EffectRegistry::contains() returns
    // true and the duration-sweep logic in EffectsSystem runs.
    definitions[EffectID::Speed] = EffectDefinition
    {
        .display_name = "Speed",
        .liquid_color = bb::Color(80, 220, 255),
        .tick = [](World&, Entity&, EffectInstance&, float, uint64_t){}
    };
    definitions[EffectID::JumpBoost] = EffectDefinition
    {
        .display_name = "Jump Boost",
        .liquid_color = bb::Color(255, 180, 80),
        .tick = [](World&, Entity&, EffectInstance&, float, uint64_t){}
    };
}

bool EffectRegistry::contains(EffectID id)
{
    return definitions.count(id) != 0;
}

const EffectDefinition& EffectRegistry::get(EffectID id)
{
    return definitions.at(id);
}

void EffectRegistry::tick(EffectID id, World& world, Entity& entity, EffectInstance& instance, float dt, uint64_t tick)
{
    auto it = definitions.find(id);
    if (it == definitions.end() || !it->second.tick) return;

    it->second.tick(world, entity, instance, dt, tick);
}
