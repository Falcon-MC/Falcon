#pragma once

#include "Protocol/Types/ContainerType.h"
#include "Protocol/Types/ItemStack.h"

#include <vector>

class PlayerInventory;

// the stations whose slots live in the player inventory: what a station holds goes back to the
// player when its screen closes, when the player leaves or when they die
class TemporaryContainer {
public:
    enum class Scope { ScreenClosed, PlayerLeft, PlayerDied };

    // collects and clears the slots a screen of that type holds; empty for a screen that keeps
    // nothing (furnace, crafting table and main inventory are handled separately)
    static std::vector<ItemStack> take(PlayerInventory &inventory, ContainerType type);

    // collects and clears every station's slots; leaving also empties the cursor, dying also
    // empties the trade screen's slots
    static std::vector<ItemStack> takeAll(PlayerInventory &inventory, Scope scope);
};
