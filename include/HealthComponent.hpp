#ifndef HEALTH_COMPONENT_HPP
#define HEALTH_COMPONENT_HPP

#include "Component.hpp"

#include <cstdint>
#include <string>
#include <sstream>

struct HealthComponent : public Component
{
    static constexpr float DAMAGE_FLASH_DURATION = 0.5f;
    static constexpr float DEATH_TIMEOUT = 1.0f;

    uint32_t health = 0;
    uint32_t max_health = 0;
    uint32_t base_max_health = 0;
    bool damageable = false;
    bool dead = false;
    float death_timeout = 0.0f;

    float since_last_damaged = DAMAGE_FLASH_DURATION;
    float since_last_restore = 0.0f;

    HealthComponent()
    {

    }

    HealthComponent(uint32_t health, uint32_t max_health, bool damageable = false) : health(health), max_health(max_health), base_max_health(max_health), damageable(damageable)
    {

    }

    std::string name() const override
    {
        return "HealthComponent";
    }

    Tag serializeForStorage() const override
    {
        TagCompound compound;

        compound["health"] = Tag(health);
        compound["max_health"] = Tag(max_health);
        compound["base_max_health"] = Tag(base_max_health);
        compound["damageable"] = Tag(damageable);
        compound["since_last_damaged"] = Tag(since_last_damaged);
        compound["dead"] = Tag(dead);
        compound["death_timeout"] = Tag(death_timeout);

        return Tag(compound);
    }

    void deserializeFromStorage(const Tag& tag) override
    {
        health = tag["health"].get<uint32_t>();
        max_health = tag["max_health"].get<uint32_t>();

        const auto& compound = tag.get<TagCompound>();

        base_max_health = compound.count("base_max_health") ? tag["base_max_health"].get<uint32_t>() : max_health;

        if(compound.count("damageable")) damageable = tag["damageable"].get<bool>();
        if(compound.count("since_last_damaged")) since_last_damaged = tag["since_last_damaged"].get<float>();

        dead = tag["dead"].get<bool>();
        death_timeout = tag["death_timeout"].get<float>();
    }

    std::unique_ptr<Component> clone() const override
    {
        return std::make_unique<HealthComponent>(*this);
    }

    bool alive()
    {
        return health > 0 && !dead;
    }
    
};

#endif // HEALTH_COMPONENT_HPP
