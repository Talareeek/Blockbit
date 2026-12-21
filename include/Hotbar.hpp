#ifndef HOTBAR_HPP
#define HOTBAR_HPP

#include "UIElement.hpp"
#include "InventoryComponent.hpp"
#include "Slot.hpp"

#include <cstdint>


class Hotbar : public UIElement
{
private:

    InventoryComponent* inventory = nullptr;

    Slot slots[9];

public:

    Hotbar();

    Hotbar(InventoryComponent* inventory);

    void handleEvent(const bb::Event& event) override;

    void update(float dt) override;

    void render(bb::RenderWindow& window) override;

    uint8_t getSelectedSlot() const;

    void setSelectedSlot(uint8_t slot); 
};


#endif // HOTBAR_HPP