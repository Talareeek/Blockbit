#ifndef INVENTORY_SYSTEM_HPP
#define INVENTORY_SYSTEM_HPP

#include "ServerWorld.hpp"
#include "Entity.hpp"
#include <vector>

extern void InventorySystem(ServerWorld& world, uint64_t tick);

#endif // INVENTORY_SYSTEM_HPP