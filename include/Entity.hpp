#ifndef ENTITY_HPP
#define ENTITY_HPP

#include "UUID.hpp"
#include "BBT.hpp"
#include "Component.hpp"

#include <unordered_map>
#include <typeindex>
#include <cstdint>
#include <memory>
#include <exception>

class Entity
{
private:

    UUID id;

    std::unordered_map<std::type_index, std::unique_ptr<Component>> components;

public:

    Entity(const Entity&) = delete;
    Entity& operator=(const Entity&) = delete;
    Entity(Entity&&) = default;
    Entity& operator=(Entity&&) = default;

    Entity(UUID id);

    UUID getID() const;

    std::unordered_map<std::type_index, std::unique_ptr<Component>>& getComponents();

    const std::unordered_map<std::type_index, std::unique_ptr<Component>>& getComponents() const;

    template<typename T>
    void addComponent(T component)
    {
        static_assert(std::is_base_of<Component, T>::value, "[EXCEPTION] T must derive from Component");
        auto ptr = std::make_unique<T>(std::move(component));
        if (g_network_entity_tick != 0) ptr->markModified(g_network_entity_tick);
        components[typeid(T)] = std::move(ptr);
    }

    template<typename T>
    void addComponent(T component, uint64_t tick)
    {
        static_assert(std::is_base_of<Component, T>::value, "[EXCEPTION] T must derive from Component");
        auto ptr = std::make_unique<T>(std::move(component));
        ptr->markModified(tick);
        components[typeid(T)] = std::move(ptr);
    }

    template<typename T>
    bool hasComponent() const
    {
        return components.contains(typeid(T));
    }

    template<typename T>
    T& getComponent()
    {
        return static_cast<T&>(*components.at(typeid(T)));
    }

    template<typename T>
    const T& getComponent() const
    {
        return static_cast<const T&>(*components.at(typeid(T)));
    }

    Tag serializeForStorage() const;
    void deserializeFromStorage(Tag& tag);

    Tag serializeForClientInit() const;
    Tag serializeForClientUpdate(uint64_t since_tick) const;

    void deserializeFromClientInit(Tag& tag);

    // Idempotent counterpart used when an entity init arrives again (for
    // example a retried new_entities entry after a lost snapshot ACK).
    // Updates components already present instead of destroying the entity and
    // all client-only state attached to it.
    void applyClientInit(Tag& tag);

    void applyUpdate(const Tag& tag);

    Entity cloneAs(UUID newId) const
    {
        Entity e(newId);
        for (auto& [type, comp] : components) e.components[type] = comp->clone();
        return e;
    }
};

#endif // ENTITY_HPP