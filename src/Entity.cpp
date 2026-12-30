#include "../include/Entity.hpp"
#include "../include/Component.hpp"
#include "../include/PreserveComponent.hpp"
#include "../include/AnimationComponent.hpp"
#include "../include/ExplosiveComponent.hpp"
#include "../include/ItemComponent.hpp"
#include "../include/AIComponent.hpp"
#include "../include/PlayerControlledComponent.hpp"
#include "../include/InventoryComponent.hpp"
#include "../include/PhysicsComponent.hpp"
#include "../include/RenderComponent.hpp"
#include "../include/OxygenComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/StaminaComponent.hpp"
#include "../include/HungerComponent.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/FallingBlockComponent.hpp"
#include "../include/LightningBoltComponent.hpp"
#include "../include/EffectsComponent.hpp"

Entity::Entity(UUID id) : id{id}
{

}

UUID Entity::getID() const
{
    return id;
}

std::unordered_map<std::type_index, std::unique_ptr<Component>>& Entity::getComponents()
{
    return components;
}

const std::unordered_map<std::type_index, std::unique_ptr<Component>>& Entity::getComponents() const
{
    return components;
}

Tag Entity::serializeForStorage() const
{
    TagCompound compound;

    for (const auto& [type_index, component] : components)
    {
        compound[component->name()] = component->serializeForStorage();
    }

    return Tag(compound);
}

Tag Entity::serializeForClientInit() const
{
    TagCompound compound;

    for (const auto& [type_index, component] : components)
    {
        if (component->side() == ComponentSide::Server) continue;
        compound[component->name()] = component->serializeForTransport();
    }

    return Tag(compound);
}

namespace
{
    std::unique_ptr<Component> makeClientComponentFromTransport(const std::string& name, const Tag& payload);
}

void Entity::applyUpdate(const Tag& tag)
{
    const TagCompound& compound = tag.get<TagCompound>();

    for (auto& [type_index, component] : components)
    {
        auto it = compound.find(component->name());
        if (it == compound.end()) continue;

        component->deserializeFromTransport(it->second);
    }

    // Component additions on an already-known entity are delivered as delta
    // updates too. Add anything the client does not have yet instead of
    // silently ignoring it (which used to require a full entity re-init).
    for (const auto& [name, payload] : compound)
    {
        bool present = false;
        for (const auto& [type_index, component] : components)
        {
            if (component && component->name() == name)
            {
                present = true;
                break;
            }
        }
        if (present) continue;

        auto component = makeClientComponentFromTransport(name, payload);
        if (!component) continue;
        Component* raw = component.get();
        std::type_index type(typeid(*raw));
        components[type] = std::move(component);
    }
}

void Entity::deserializeFromStorage(Tag& tag)
{
    for(auto& [name, payload] : tag.get<TagCompound>())
    {
        if (name == "PhysicsComponent")
        {
            PhysicsComponent c;
            c.deserializeFromStorage(payload);
            addComponent<PhysicsComponent>(c);
        }
        else if (name == "RenderComponent")
        {
            RenderComponent c;
            c.deserializeFromStorage(payload);
            addComponent<RenderComponent>(c);
        }
        else if (name == "AnimationComponent")
        {
            AnimationComponent c;
            c.deserializeFromStorage(payload);
            addComponent<AnimationComponent>(c);
        }
        else if (name == "InventoryComponent")
        {
            InventoryComponent c(1);
            c.deserializeFromStorage(payload);
            addComponent<InventoryComponent>(c);
        }
        else if (name == "HealthComponent")
        {
            HealthComponent c;
            c.deserializeFromStorage(payload);
            addComponent<HealthComponent>(c);
        }
        else if (name == "StaminaComponent")
        {
            StaminaComponent c;
            c.deserializeFromStorage(payload);
            addComponent<StaminaComponent>(c);
        }
        else if (name == "HungerComponent")
        {
            HungerComponent c;
            c.deserializeFromStorage(payload);
            addComponent<HungerComponent>(c);
        }
        else if (name == "OxygenComponent")
        {
            OxygenComponent c;
            c.deserializeFromStorage(payload);
            addComponent<OxygenComponent>(c);
        }
        else if (name == "ItemComponent")
        {
            ItemComponent c;
            c.deserializeFromStorage(payload);
            addComponent<ItemComponent>(c);
        }
        else if (name == "ExplosiveComponent")
        {
            ExplosiveComponent c;
            c.deserializeFromStorage(payload);
            addComponent<ExplosiveComponent>(c);
        }
        else if (name == "TransformComponent")
        {
            TransformComponent c;
            c.deserializeFromStorage(payload);
            addComponent<TransformComponent>(c);
        }
        else if (name == "AIComponent")
        {
            AIComponent c;
            c.deserializeFromStorage(payload);
            addComponent<AIComponent>(c);
        }
        else if (name == "PlayerControlledComponent")
        {
            PlayerControlledComponent c;
            c.deserializeFromStorage(payload);
            addComponent<PlayerControlledComponent>(std::move(c));
        }
        else if (name == "FallingBlockComponent")
        {
            FallingBlockComponent c;
            c.deserializeFromStorage(payload);
            addComponent<FallingBlockComponent>(c);
        }
        else if (name == "LightningBoltComponent")
        {
            LightningBoltComponent c;
            c.deserializeFromStorage(payload);
            addComponent<LightningBoltComponent>(c);
        }
        else if (name == "EffectsComponent")
        {
            EffectsComponent c;
            c.deserializeFromStorage(payload);
            addComponent<EffectsComponent>(c);
        }
    }

    // Entities restored from storage are not pending runtime mutations. Reset
    // any tick stamped by addComponent (g_network_entity_tick may carry a
    // value from a previous server/session) so their components are not
    // re-broadcast forever as delta updates.
    for (auto& [type_index, component] : components)
    {
        (void)type_index;
        if (component) component->last_modified_tick = 0;
    }
}

namespace
{
    std::unique_ptr<Component> makeClientComponentFromTransport(const std::string& name, const Tag& payload)
    {
        std::unique_ptr<Component> component;

        if (name == "PhysicsComponent")
        {
            auto c = std::make_unique<PhysicsComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "RenderComponent")
        {
            auto c = std::make_unique<RenderComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "AnimationComponent")
        {
            auto c = std::make_unique<AnimationComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "InventoryComponent")
        {
            auto c = std::make_unique<InventoryComponent>(1);
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "HealthComponent")
        {
            auto c = std::make_unique<HealthComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "StaminaComponent")
        {
            auto c = std::make_unique<StaminaComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "HungerComponent")
        {
            auto c = std::make_unique<HungerComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "OxygenComponent")
        {
            auto c = std::make_unique<OxygenComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "ItemComponent")
        {
            auto c = std::make_unique<ItemComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "ExplosiveComponent")
        {
            auto c = std::make_unique<ExplosiveComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "TransformComponent")
        {
            auto c = std::make_unique<TransformComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "AIComponent")
        {
            auto c = std::make_unique<AIComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "PlayerControlledComponent")
        {
            auto c = std::make_unique<PlayerControlledComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "FallingBlockComponent")
        {
            auto c = std::make_unique<FallingBlockComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "LightningBoltComponent")
        {
            auto c = std::make_unique<LightningBoltComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }
        else if (name == "EffectsComponent")
        {
            auto c = std::make_unique<EffectsComponent>();
            c->deserializeFromTransport(payload);
            component = std::move(c);
        }

        return component;
    }
}

void Entity::deserializeFromClientInit(Tag& tag)
{
    for (auto& [name, payload] : tag.get<TagCompound>())
    {
        auto component = makeClientComponentFromTransport(name, payload);
        if (!component) continue;

        Component* raw = component.get();
        std::type_index type(typeid(*raw));
        components[type] = std::move(component);
    }
}

void Entity::applyClientInit(Tag& tag)
{
    for (auto& [name, payload] : tag.get<TagCompound>())
    {
        Component* existing = nullptr;
        for (auto& [type_index, component] : components)
        {
            if (component && component->name() == name)
            {
                existing = component.get();
                break;
            }
        }

        if (existing)
        {
            existing->deserializeFromTransport(payload);
            continue;
        }

        auto component = makeClientComponentFromTransport(name, payload);
        if (!component) continue;
        Component* raw = component.get();
        std::type_index type(typeid(*raw));
        components[type] = std::move(component);
    }
}

Tag Entity::serializeForClientUpdate(uint64_t since_tick) const
{
    TagCompound compound;

    for (const auto& [type_index, component] : components)
    {
        if (component->side() == ComponentSide::Server) continue;
        if (component->last_modified_tick <= since_tick) continue;
        compound[component->name()] = component->serializeForTransport();
    }

    return Tag(compound);
}