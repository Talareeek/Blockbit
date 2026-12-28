#ifndef COMPONENT_HPP
#define COMPONENT_HPP

#include "BBT.hpp"

#include <cstdint>

enum class ComponentSide : uint8_t
{
    Server,
    Client,
    Both
};

struct Component
{
    uint64_t last_modified_tick = 0;

    void markModified(uint64_t tick)
    {
        last_modified_tick = tick;
    }

    virtual std::string name() const = 0;

    virtual ComponentSide side() const { return ComponentSide::Both; }

    virtual Tag serializeForStorage() const = 0;
    virtual void deserializeFromStorage(const Tag& tag) = 0;

    virtual Tag serializeForTransport() const { return serializeForStorage(); }
    virtual void deserializeFromTransport(const Tag& tag) { deserializeFromStorage(tag); }

    virtual std::unique_ptr<Component> clone() const = 0;

    virtual ~Component() = default;
};

#endif // COMPONENT_HPP