#pragma once

#include "World/Item/CraftingRecipeTable.h"
#include "World/Inventory/CraftingGrid.h"
#include "Protocol/Types/ItemStack.h"

#include <cstdint>
#include <vector>

struct CraftingRecipeMatch {
    const CraftingRecipeData *mRecipe = nullptr;
    std::vector<int32_t> mRequiredBySlot;
};

class CraftingManager {
public:
    static bool matchRecipe(const std::vector<ItemStack> &grid, int gridWidth, const CraftingRecipeData &recipe,
                            CraftingRecipeMatch &match);

    static bool matchNetworkRecipe(const std::vector<ItemStack> &grid, int gridWidth, int32_t networkId,
                                   const std::vector<ItemStack> &recipeOutputs,
                                   const std::vector<uint32_t> &recipeSourceIndices, CraftingRecipeMatch &match);

    // the network id of the first recipe the grid makes, 0 for none
    static int32_t findNetworkRecipe(const std::vector<ItemStack> &grid, int gridWidth,
                                     const std::vector<ItemStack> &recipeOutputs,
                                     const std::vector<uint32_t> &recipeSourceIndices);

    static ItemStack findResult(const std::vector<ItemStack> &grid, int gridWidth,
                                const std::vector<ItemStack> &recipeOutputs,
                                const std::vector<uint32_t> &recipeSourceIndices);

    static bool matchResult(const std::vector<ItemStack> &grid, int gridWidth, const ItemStack &result,
                            const std::vector<ItemStack> &recipeOutputs,
                            const std::vector<uint32_t> &recipeSourceIndices, CraftingRecipeMatch &match,
                            ItemStack &outOutput, int32_t *outNetworkId = nullptr);

    // the item of the grid whose data goes to the result, null for a recipe that keeps none
    static const ItemStack *findKeptItem(const std::vector<ItemStack> &grid, const CraftingRecipeData *recipe);
};
