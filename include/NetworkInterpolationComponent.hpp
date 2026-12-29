#ifndef NETWORK_INTERPOLATION_COMPONENT_HPP
#define NETWORK_INTERPOLATION_COMPONENT_HPP

#include "Component.hpp"

#include <deque>

struct NetworkInterpolationComponent : public Component
{
    struct Sample
    {
        uint64_t tick;
        bb::Vector2<double> position;
        bb::Angle rotation;
    };

    std::deque<Sample> history;
    static constexpr std::size_t MAX_SAMPLES = 20;

    void pushSample(uint64_t tick, bb::Vector2<double> position, bb::Angle rotation)
    {
        // Keep the history strictly ordered by tick. A duplicate or stale
        // update must not create a zero/negative span for the interpolator.
        if (!history.empty() && tick <= history.back().tick) return;
        history.push_back({tick, position, rotation});
        while (history.size() > MAX_SAMPLES) history.pop_front();
    }

    std::string name() const override { return "NetworkInterpolationComponent"; }

    ComponentSide side() const override
    {
        return ComponentSide::Client;
    }

    Tag serializeForStorage() const override { return Tag(TagCompound{}); }
    void deserializeFromStorage(const Tag&) override {}

    std::unique_ptr<Component> clone() const override
    {
        return std::make_unique<NetworkInterpolationComponent>(*this);
    }
};

#endif // NETWORK_INTERPOLATION_COMPONENT