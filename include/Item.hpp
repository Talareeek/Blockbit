#ifndef ITEM_HPP
#define ITEM_HPP

#include <cstdint>
#include <unordered_map>
#include <string>
#include <vector>
#include <functional>
#include <optional>

#include "UUID.hpp"

#include <SFML/System/Vector2.hpp>
#include <SFML/Graphics/Color.hpp>

#include "../include/Entity.hpp"

#include "AssetManager.hpp"
#include "Behavior.hpp"
#include "ContentKeys.hpp"

class World;
struct ItemStack;

enum class ItemRarity
{
    Common,
    Rare,
    Super_Rare,
    Epic,
    Mythic
};

enum class ItemCategory
{
    Block,
    Tool,
    Weapon,
    Consumable,
    Misc
};

enum class ToolType
{
    Pickaxe,
    Axe,
    Shovel,
    None
};

inline constexpr float HAND_SPEED = 1.0f;
inline constexpr float WOOD_SPEED = 2.0f;
inline constexpr float STONE_SPEED = 4.0f;
inline constexpr float GOLD_SPEED = 12.0f;
inline constexpr float IRON_SPEED = 6.0f;
inline constexpr float DIAMOND_SPEED = 8.0f;
inline constexpr float RUBY_SPEED = 10.0f;


inline std::unordered_map<int, float> level_based_speed =
{
    {0, HAND_SPEED},
    {1, WOOD_SPEED},
    {2, STONE_SPEED},
    {3, GOLD_SPEED},
    {4, IRON_SPEED},
    {5, DIAMOND_SPEED},
    {6, RUBY_SPEED}
};

struct ToolProperties
{
    ToolType tool_type;

    int level;
};

struct FoodProperties
{
    float hunger = 0.0f;
    float saturation = 0.0f;
};

struct ItemData
{
    std::string name;
    RuntimeID texture;
    uint32_t maxStackSize;

    ItemRarity rarity = ItemRarity::Common;

    ItemCategory category;

    std::optional<ToolProperties> tool;

    std::optional<uint32_t> maxDurability;
    std::optional<FoodProperties> food;

    // Per-item attack behaviour. If `damage` is unset, hits roll a random
    // 4..5. `attack_delay` is the minimum seconds between consecutive hits by
    // this item and is used by Input.cpp ATTACK_START.
    std::optional<uint32_t> damage;
    float attack_delay = 0.25f;

    // Opt-in to bottle rendering. The texture is treated as a 32x16 strip
    // (frame at x=0..16, white liquid at x=16..32); Slot.cpp draws the liquid
    // half tinted by the stack's MagicEffectItemComponent (via EffectRegistry
    // colour), then the frame half on top — so one bottle.png produces any
    // potion colour without a separate ItemKey per effect.
    bool is_bottle = false;

    // Declarative behavior — read by dispatchItemUse. `type = None` falls
    // back to the legacy `onUse` lambda so the port can happen one item at a
    // time without forcing a big-bang rewrite. Once Phase 1c lands and
    // itemDatabase stops carrying lambdas, onUse can be removed.
    ItemBehavior behavior;

    // `stack` is the exact stack being consumed — pass it in so onUse can
    // read per-instance data (MagicEffectItemComponent, enchantments, etc.)
    // without the lambda needing to hunt for the slot by itemID.
    std::function<bool(World& world, sf::Vector2<double> mouse, UUID user, const ItemStack& stack)> onUse =
        [](World&, sf::Vector2<double>, UUID, const ItemStack&) -> bool { return false; };
};

extern std::unordered_map<ItemKey, ItemData> itemDatabase;

struct ItemStack
{
    ItemKey itemID;
    uint32_t quantity;

    std::optional<UUID> instanceID;

    bool empty() const;

    bool isUnique() const { return instanceID.has_value(); }
};

struct Inventory
{
    std::vector<ItemStack> slots;

    Inventory(size_t size);

    ItemStack addItemWithLeftover(ItemKey itemID, uint32_t quantity);

    ItemStack addStackWithLeftover(ItemStack stack);

    ItemStack removeItemWithLeftover(ItemKey itemID, uint32_t quantity);
};

extern bool addItem(Inventory& inventory, ItemKey itemID, uint32_t quantity);

// Linear scan over itemDatabase matching ItemData::name. Comparison is
// case-insensitive and treats '_' as equivalent to ' ' so both
// "Diamond_Pickaxe" and "diamond pickaxe" resolve. Returns std::nullopt when
// nothing matches.
std::optional<ItemKey> findItemIdByName(const std::string& name);


struct Recipe
{
    std::vector<ItemStack> ingredients;
    bool requires_crafting_table = false;
};

inline bool operator==(const ItemStack& a, const ItemStack& b)
{
    return a.itemID == b.itemID && a.quantity == b.quantity && a.instanceID == b.instanceID;
}

namespace std
{
    template<>
    struct hash<ItemStack>
    {
        size_t operator()(const ItemStack& stack) const noexcept
        {
            size_t h1 = std::hash<std::string>{}(stack.itemID);
            size_t h2 = std::hash<uint32_t>{}(stack.quantity);
            size_t h = h1 ^ (h2 + 0x9e3779b9 + (h1 << 6) + (h1 >> 2));

            if (stack.instanceID.has_value())
            {
                size_t h3 = std::hash<UUID>{}(*stack.instanceID);
                h ^= h3 + 0x9e3779b9 + (h << 6) + (h >> 2);
            }

            return h;
        }
    };
}

extern std::unordered_map<ItemStack, Recipe> recipes;

extern bool canStack(const ItemStack& a, const ItemStack& b);

// Smelting: input ItemKey -> (output ItemKey, seconds required).
struct SmeltRecipe
{
    ItemKey output;
    float  cook_time;
};

extern std::unordered_map<ItemKey, SmeltRecipe> smeltingRecipes;

// Fuel: ItemKey -> seconds of burn each unit provides.
extern std::unordered_map<ItemKey, float> fuelBurnTimes;

#endif // ITEM_HPP
