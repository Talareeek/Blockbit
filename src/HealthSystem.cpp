#include "../include/HealthSystem.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/InventoryComponent.hpp"
#include "../include/ItemComponent.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/PhysicsComponent.hpp"
#include "../include/RenderComponent.hpp"
#include "../include/EffectsComponent.hpp"
#include "../include/Prefab.hpp"

#include <algorithm>

void HealthSystem(ServerWorld& world, float dt, uint64_t tick)
{
    std::vector<UUID> toDelete;

    struct PendingDrop
    {
        bb::Vector2<double> position;
        ItemStack stack;
    };
    std::vector<PendingDrop> pending_drops;

    for(auto& [id, entity] : world.getEntities())
    {
        if(!entity.hasComponent<HealthComponent>()) continue;

        if(entity.hasComponent<TransformComponent>()
           && !world.isChunkLoaded(entity.getComponent<TransformComponent>().chunkPosition())) continue;

        auto& health = entity.getComponent<HealthComponent>();

        if(health.since_last_damaged < HealthComponent::DAMAGE_FLASH_DURATION)
        {
            health.since_last_damaged += dt;
            if(health.since_last_damaged > HealthComponent::DAMAGE_FLASH_DURATION)
            {
                health.since_last_damaged = HealthComponent::DAMAGE_FLASH_DURATION;
            }
            health.markModified(tick);
        }

        if(health.max_health > health.base_max_health)
        {
            health.base_max_health = health.max_health;
            health.markModified(tick);
        }

        if(health.max_health < health.base_max_health)
        {
            bool distorting = false;
            if(entity.hasComponent<EffectsComponent>())
            {
                for(const auto& e : entity.getComponent<EffectsComponent>().effects)
                {
                    if(e.id == EffectID::BoundaryDistortion) { distorting = true; break; }
                }
            }

            if(!distorting)
            {
                constexpr float RESTORE_INTERVAL = 2.0f;
                health.since_last_restore += dt;
                while(health.since_last_restore >= RESTORE_INTERVAL && health.max_health < health.base_max_health)
                {
                    health.max_health += 1;
                    health.since_last_restore -= RESTORE_INTERVAL;
                    health.markModified(tick);
                }
                if(health.max_health >= health.base_max_health) health.since_last_restore = 0.0f;
            }
            else
            {
                health.since_last_restore = 0.0f;
            }
        }
        else
        {
            health.since_last_restore = 0.0f;
        }

        if(health.health <= 0 || health.dead)
        {
            health.dead = true;
            health.death_timeout += dt;

            if(!entity.hasComponent<InventoryComponent>() || !entity.hasComponent<TransformComponent>()) continue;

            auto& inventory = entity.getComponent<InventoryComponent>();
            auto& transform = entity.getComponent<TransformComponent>();

            for(auto& item : inventory.inventory.slots)
            {
                if(item.empty()) continue;
                pending_drops.push_back({transform.center(), item});
            }

            inventory.inventory.slots.clear();
        }
        else
        {
            health.death_timeout = 0;
        }

        if(health.health <= 0 && health.death_timeout >= HealthComponent::DEATH_TIMEOUT)
        {
            toDelete.push_back(entity.getID());            
        }
    }

    for(const auto& drop : pending_drops)
    {
        spawnDroppedItem(world, drop.position, drop.stack, randomDropSpread(600.0f));
    }

    for(auto& id : toDelete)
    {
        world.removeEntity(id);
    }
}