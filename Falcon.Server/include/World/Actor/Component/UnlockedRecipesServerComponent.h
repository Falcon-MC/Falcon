#pragma once

#include "World/Inventory/RecipeUnlocking.h"

struct UnlockedRecipesServerComponent {
    static constexpr bool in_place_delete = true;

    PlayerRecipeUnlocks mUnlocks;
};
