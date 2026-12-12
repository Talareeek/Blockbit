#ifndef HUNGER_COMPONENT_HPP
#define HUNGER_COMPONENT_HPP

#include "Component.hpp"

struct HungerComponent : public Component
{
    static constexpr float DEFAULT_MAX = 100.0f;
    static constexpr float DRAIN_RATE = 0.1f;

    float hunger = DEFAULT_MAX;
    float max_hunger = DEFAULT_MAX;
    float damage_accumulator = 0.0f;

    HungerComponent() = default;
    HungerComponent(float hunger, float max_hunger) : hunger(hunger), max_hunger(max_hunger) {}

    std::string name() const override { return "HungerComponent"; }

    Tag serializeForStorage() const override
    {
        TagCompound compound;
        compound["hunger"] = Tag(hunger);
        compound["max_hunger"] = Tag(max_hunger);
        compound["damage_accumulator"] = Tag(damage_accumulator);
        return Tag(compound);
    }

    void deserializeFromStorage(const Tag& tag) override
    {
        hunger = tag["hunger"].get<float>();
        max_hunger = tag["max_hunger"].get<float>();
        const auto& compound = tag.get<TagCompound>();
        if(compound.count("damage_accumulator")) damage_accumulator = tag["damage_accumulator"].get<float>();
    }

    std::unique_ptr<Component> clone() const override { return std::make_unique<HungerComponent>(*this); }
};

#endif // HUNGER_COMPONENT_HPP
