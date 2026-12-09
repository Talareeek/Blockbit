#ifndef OXYGEN_COMPONENT_HPP
#define OXYGEN_COMPONENT_HPP

#include "BBT.hpp"
#include "Component.hpp"
#include <memory>

struct OxygenComponent : public Component
{
    static constexpr float DEFAULT_MAX = 100.0f;
    static constexpr float DRAIN_RATE = 7.5f;
    static constexpr float REGEN_RATE = 10.0f;

    float oxygen = DEFAULT_MAX;
    float max_oxygen = DEFAULT_MAX;
    float damage_accumulator = 0.0f;

    OxygenComponent(float oxygen, float max_oxygen) : oxygen{oxygen}, max_oxygen{max_oxygen}
    {
        
    }

    OxygenComponent() = default;

    std::string name() const override
    {
        return "OxygenComponent";
    }

    Tag serializeForStorage() const override
    {
        TagCompound compound;
        compound["oxygen"] = Tag(oxygen);
        compound["max_oxygen"] = Tag(max_oxygen);
        compound["damage_accumulator"] = Tag(damage_accumulator);

        return Tag(compound);
    }

    void deserializeFromStorage(const Tag& tag) override
    {
        oxygen = tag["oxygen"].get<float>();
        max_oxygen = tag["max_oxygen"].get<float>();
        const auto& compound = tag.get<TagCompound>();
        if(compound.count("damage_accumulator")) damage_accumulator = tag["damage_accumulator"].get<float>();
    }

    std::unique_ptr<Component> clone() const override
    {
        return std::make_unique<OxygenComponent>(*this);
    }
};

#endif // OXYGEN_COMPONENT_HPP
