#ifndef INVENTORY_VIEW_HPP
#define INVENTORY_VIEW_HPP

#include "View.hpp"
#include "Item.hpp"
#include "UUID.hpp"
#include "Slot.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

// The inventory view presents the player's own 36 slots plus a "cursor
// stack" (slot index 36) that follows the mouse, Minecraft-style. The
// payload for each SetContent / ViewEvent is the raw bytes of an ItemStack
// (same convention as ChestView).

enum class InventoryViewAction : uint8_t
{
    LeftClick  = 0,
    RightClick = 1,
    Craft      = 2,
    CraftAll   = 3
};

inline constexpr uint16_t INVENTORY_VIEW_SLOT_COUNT  = 36;
inline constexpr uint16_t INVENTORY_VIEW_CURSOR_SLOT = 36;

class ServerInventoryView : public ServerView
{
private:

    UUID owner;

    ItemStack cursor_stack{Items::None, 0};

    std::array<ItemStack, INVENTORY_VIEW_SLOT_COUNT> last_slots{};
    ItemStack last_cursor{Items::None, 0};

    std::deque<SetContentData> pending;

    void pushSlotUpdate(uint16_t target, const ItemStack& stack);

    void handleLeftClick(World& world, uint16_t slot, uint64_t tick);
    void handleRightClick(World& world, uint16_t slot, uint64_t tick);
    void handleCraft(World& world, const ItemStack& requested, uint64_t tick);
    void handleCraftAll(World& world, const ItemStack& requested, uint64_t tick);

    static bool decodeStack(const std::vector<uint8_t>& payload, ItemStack& out);

public:

    explicit ServerInventoryView(UUID owner);

    ViewType type() const override { return ViewType::Inventory; }

    void handleViewEvent(World& world, const ViewEventData& event_data, uint64_t tick) override;
    void update(World& world, uint64_t tick) override;
    void onClose(World& world, uint64_t tick) override;

    std::deque<SetContentData> drainPendingContentUpdates() override;
    void collectLiveInstanceIDs(std::unordered_set<UUID>& out) const override;
};

class ClientInventoryView : public ClientView
{
private:

    ItemStack slot_stacks[INVENTORY_VIEW_SLOT_COUNT]{};
    ItemStack cursor_stack{Items::None, 0};

    Slot slots[INVENTORY_VIEW_SLOT_COUNT];

    std::vector<Slot> crafting_slots;
    ItemStack selected_recipe{Items::None, 0};

    bb::FloatRect craft_button_bounds{};
    bb::FloatRect craft_all_button_bounds{};

    bool craft_hovered = false;
    bool craft_all_hovered = false;
    bool craft_pressed = false;
    bool craft_all_pressed = false;

    int recipe_scroll_offset = 0;
    bb::FloatRect recipe_area_bounds{};

    uint8_t page = 0;

    std::deque<ViewEventData> pending;

    void renderPagesBackground(bb::RenderWindow& window);
    void renderCursor(bb::RenderWindow& window);
    void renderIngredientList(bb::RenderWindow& window, float scale);
    void renderCraftButtonOverlays(bb::RenderWindow& window);

    void pushClick(uint16_t slot, InventoryViewAction action, const ItemStack& stack);
    void sendCraftRequest(InventoryViewAction action);

public:

    ClientInventoryView();

    ViewType type() const override { return ViewType::Inventory; }

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;

    void handleContentUpdate(const SetContentData& set_content_data) override;

    std::deque<ViewEventData> drainPendingEvents() override;
};

#endif // INVENTORY_VIEW_HPP
