#ifndef HUNGER_COMPONENT_HPP
#define HUNGER_COMPONENT_HPP

#include "Component.hpp"

struct HungerComponent : public Component
{
    static constexpr float DEFAULT_MAX = 100.0f;
    static constexpr float SPRINT_EXHAUSTION_PER_SECOND = 0.4f;
    static constexpr float JUMP_EXHAUSTION = 0.2f;
    static constexpr float MINING_EXHAUSTION = 0.025f;
    static constexpr float ATTACK_EXHAUSTION = 0.1f;
    static constexpr float REGENERATION_EXHAUSTION = 6.0f;

    float hunger = DEFAULT_MAX;
    float max_hunger = DEFAULT_MAX;
    float saturation = 0.0f;
    float exhaustion = 0.0f;
    float damage_accumulator = 0.0f;
    float regeneration_accumulator = 0.0f;

    HungerComponent() = default;
    HungerComponent(float hunger, float max_hunger) : hunger(hunger), max_hunger(max_hunger) {}

    std::string name() const override { return "HungerComponent"; }

    Tag serializeForStorage() const override
    {
        TagCompound compound;
        compound["hunger"] = Tag(hunger);
        compound["max_hunger"] = Tag(max_hunger);
        compound["saturation"] = Tag(saturation);
        compound["exhaustion"] = Tag(exhaustion);
        compound["damage_accumulator"] = Tag(damage_accumulator);
        compound["regeneration_accumulator"] = Tag(regeneration_accumulator);
        return Tag(compound);
    }

    void deserializeFromStorage(const Tag& tag) override
    {
        hunger = tag["hunger"].get<float>();
        max_hunger = tag["max_hunger"].get<float>();
        const auto& compound = tag.get<TagCompound>();
        if(compound.count("saturation")) saturation = tag["saturation"].get<float>();
        if(compound.count("exhaustion")) exhaustion = tag["exhaustion"].get<float>();
        if(compound.count("damage_accumulator")) damage_accumulator = tag["damage_accumulator"].get<float>();
        if(compound.count("regeneration_accumulator"))
            regeneration_accumulator = tag["regeneration_accumulator"].get<float>();
    }

    std::unique_ptr<Component> clone() const override { return std::make_unique<HungerComponent>(*this); }
};

#endif // HUNGER_COMPONENT_HPP
