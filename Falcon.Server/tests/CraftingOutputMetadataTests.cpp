#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "World/Inventory/CraftingManager.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/CrafterBlock.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const std::string BLUE_BANNER_RECIPE = "minecraft:blue_banner";
    const int32_t BLUE_BANNER_DAMAGE = 4;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack item(ServerNetworkHandler &owner, const char *identifier) {
        ItemStack result = owner.createItemStack(identifier, 1);
        require(!result.isAir(), std::string("missing recipe input ") + identifier);
        return result;
    }

    std::vector<ItemStack> blueBannerGrid(ServerNetworkHandler &owner) {
        std::vector<ItemStack> grid(9, ItemStack::air());
        for (int slot = 0; slot < 6; ++slot)
            grid[(size_t) slot] = item(owner, "minecraft:blue_wool");
        grid[7] = item(owner, "minecraft:stick");
        return grid;
    }

    int32_t blueBannerNetworkId(ServerNetworkHandler &owner) {
        owner.getRecipeOutputs();
        for (const auto &entry: owner.getVanillaRecipeIdsMutable()) {
            if (entry.second == BLUE_BANNER_RECIPE)
                return entry.first;
        }
        return 0;
    }

    ItemStack blueBannerResult(ServerNetworkHandler &owner) {
        const std::vector<ItemStack> grid = blueBannerGrid(owner);
        return CraftingManager::findResult(grid, 3, owner.getRecipeOutputs(), owner.getRecipeSourceIndices());
    }

    void metadata() {
        ServerNetworkHandler owner("Crafting output metadata", "", 1);
        const ItemStack result = blueBannerResult(owner);
        require(!result.isAir() && result.mDefinition != nullptr
                        && result.mDefinition->getIdentifier() == "minecraft:banner"
                        && result.mDamage == BLUE_BANNER_DAMAGE,
                "crafting a blue banner did not preserve its output metadata");

        const int32_t networkId = blueBannerNetworkId(owner);
        require(networkId > 0, "the blue banner recipe has no network id");
        const CraftingDataPacket &packet = owner.getCachedCraftingData();
        const auto recipe = std::find_if(packet.mShapedRecipes.begin(), packet.mShapedRecipes.end(),
                                         [networkId](const CraftingRecipeEntry &entry) {
                                             return entry.mRecipeNetId == networkId;
                                         });
        require(recipe != packet.mShapedRecipes.end() && recipe->mOutputs.size() == 1
                        && recipe->mOutputs.front().mMeta == BLUE_BANNER_DAMAGE,
                "the crafting packet did not send the blue banner's output metadata");

        CrafterBlockActor crafter;
        for (int slot = 0; slot < 6; ++slot)
            crafter.getInventory().setContainerItem(slot, item(owner, "minecraft:blue_wool"));
        crafter.getInventory().setContainerItem(7, item(owner, "minecraft:stick"));
        const std::vector<ItemStack> automated = CrafterBlock::craftResults(owner, crafter);
        require(automated.size() == 1 && automated.front().mDefinition != nullptr
                        && automated.front().mDefinition->getIdentifier() == "minecraft:banner"
                        && automated.front().mDamage == BLUE_BANNER_DAMAGE,
                "the crafter did not preserve the blue banner's output metadata");
    }

    void nbt() {
        ServerNetworkHandler owner("Crafting output NBT", "", 1);
        const ItemStack result = blueBannerResult(owner);
        require(result.mTag.isCompound() && result.mTag.getInt("Type", -1) == 0,
                "crafting a blue banner did not preserve its output tag");

        const int32_t networkId = blueBannerNetworkId(owner);
        const CraftingDataPacket &packet = owner.getCachedCraftingData();
        const auto recipe = std::find_if(packet.mShapedRecipes.begin(), packet.mShapedRecipes.end(),
                                         [networkId](const CraftingRecipeEntry &entry) {
                                             return entry.mRecipeNetId == networkId;
                                         });
        require(recipe != packet.mShapedRecipes.end() && recipe->mOutputs.size() == 1
                        && recipe->mOutputs.front().mTag.isCompound()
                        && recipe->mOutputs.front().mTag.getInt("Type", -1) == 0,
                "the crafting packet did not send the blue banner's output tag");

        CrafterBlockActor crafter;
        for (int slot = 0; slot < 6; ++slot)
            crafter.getInventory().setContainerItem(slot, item(owner, "minecraft:blue_wool"));
        crafter.getInventory().setContainerItem(7, item(owner, "minecraft:stick"));
        const std::vector<ItemStack> automated = CrafterBlock::craftResults(owner, crafter);
        require(automated.size() == 1 && automated.front().mTag.isCompound()
                        && automated.front().mTag.getInt("Type", -1) == 0,
                "the crafter did not preserve the blue banner's output tag");
    }

    ItemStack filledBox(ServerNetworkHandler &owner, const std::string &content) {
        ItemStack box = item(owner, "minecraft:undyed_shulker_box");
        box.mTag = Tag::ofCompound();
        box.mTag.put("Items", Tag::ofString(content));
        return box;
    }

    std::string contentOf(const ItemStack &box) {
        if (box.isAir() || box.mDefinition->getIdentifier() != "minecraft:blue_shulker_box")
            return "no blue box";
        return box.mTag.isCompound() ? box.mTag.getString("Items", "no items") : "no data";
    }

    ItemStackRequestAction step(ItemStackRequestActionType type, ContainerSlotType from, int32_t slot,
                                ContainerSlotType to = ContainerSlotType::Inventory, int32_t toSlot = 0) {
        ItemStackRequestAction action;
        action.mType = type;
        action.mCount = 1;
        action.mSource.mContainer = action.mSource.mContainerName.mContainer = from;
        action.mSource.mSlot = slot;
        action.mDestination.mContainer = action.mDestination.mContainerName.mContainer = to;
        action.mDestination.mSlot = toSlot;
        return action;
    }

    bool craft(ServerNetworkHandler &owner, PlayerInventory &inventory, ItemStackRequestActionType type, int times,
               const std::vector<ItemStackRequestAction> &steps, bool &keepsData) {
        std::vector<ItemStack> grid(9, ItemStack::air());
        grid[0] = item(owner, "minecraft:undyed_shulker_box");
        grid[1] = item(owner, "minecraft:blue_dye");
        ItemStackRequest request;
        request.mRequestId = -1;
        ItemStackRequestAction recipe;
        recipe.mType = type;
        recipe.mRecipeNetworkId = CraftingManager::findNetworkRecipe(grid, 3, owner.getRecipeOutputs(),
                                                                     owner.getRecipeSourceIndices());
        require(recipe.mRecipeNetworkId > 0, "no recipe dyes a shulker box");
        recipe.mNumberOfRequestedCrafts = times;
        request.mActions.push_back(recipe);
        request.mActions.insert(request.mActions.end(), steps.begin(), steps.end());

        const std::vector<CreativeItemData> creative;
        ItemStackRequestContext context;
        context.mInventory = &inventory;
        context.mCreativeItems = &creative;
        context.mRecipeOutputs = &owner.getRecipeOutputs();
        context.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        context.mCraftingTableOpen = true;
        context.mCodecContext = &owner.getCodecContext();
        context.mOutResultKeepsData = &keepsData;
        return ItemStackRequestHandler::execute(context, request).mResult == ItemStackRequestHandler::RESULT_OK;
    }

    // a dyed shulker box still holds its items, by hand, from the recipe book and in a crafter
    void dyed() {
        ServerNetworkHandler owner("Crafting dyed data", "", 1);
        CrafterBlockActor crafter;
        crafter.getInventory().setContainerItem(3, item(owner, "minecraft:blue_dye"));
        crafter.getInventory().setContainerItem(5, filledBox(owner, "first"));
        const std::vector<ItemStack> automated = CrafterBlock::craftResults(owner, crafter);
        require(automated.size() == 1 && contentOf(automated.front()) == "first",
                "the crafter emptied the shulker box it dyed");

        using Type = ItemStackRequestActionType;
        const int32_t first = PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST;
        PlayerInventory byHand;
        byHand.setCraftingItem(0, item(owner, "minecraft:blue_dye"));
        byHand.setCraftingItem(1, filledBox(owner, "first"));
        bool keepsData = false;
        require(craft(owner, byHand, Type::CraftRecipe, 1,
                      {step(Type::Consume, ContainerSlotType::CraftingInput, first),
                       step(Type::Consume, ContainerSlotType::CraftingInput, first + 1),
                       step(Type::Take, ContainerSlotType::CreatedOutput, 50)}, keepsData),
                "dyeing a shulker box in the grid was refused");
        require(contentOf(byHand.getItem(0)) == "first", "dyeing a shulker box in the grid emptied it");
        require(keepsData, "the client is not told of the data it could not predict");

        // two boxes at once: each keeps its own
        PlayerInventory byBook;
        byBook.setItem(3, filledBox(owner, "first"));
        byBook.setItem(4, filledBox(owner, "second"));
        byBook.setItem(5, owner.createItemStack("minecraft:blue_dye", 2));
        ItemStackRequestAction dyes = step(Type::Consume, ContainerSlotType::Inventory, 5);
        dyes.mCount = 2;
        const std::vector<ItemStackRequestAction> consumed = {
                step(Type::Consume, ContainerSlotType::Inventory, 3),
                step(Type::Consume, ContainerSlotType::Inventory, 4), dyes};
        std::vector<ItemStackRequestAction> steps = consumed;
        steps.push_back(step(Type::Place, ContainerSlotType::CreatedOutput, 50, ContainerSlotType::Inventory, 10));
        steps.push_back(step(Type::Place, ContainerSlotType::CreatedOutput, 50, ContainerSlotType::Inventory, 11));
        require(craft(owner, byBook, Type::CraftRecipeAuto, 2, steps, keepsData),
                "dyeing two shulker boxes from the recipe book was refused");
        require(contentOf(byBook.getItem(10)) == "first" && contentOf(byBook.getItem(11)) == "second",
                "dyeing two shulker boxes from the recipe book did not keep what each held");
        require(byBook.getItem(3).isAir() && byBook.getItem(4).isAir() && byBook.getItem(5).isAir(),
                "dyeing two shulker boxes left an ingredient");
    }
}

int main(int argc, char **argv) {
    try {
        require(argc == 2, "expected metadata, nbt or dyed");
        const std::string scenario = argv[1];
        if (scenario == "metadata")
            metadata();
        else if (scenario == "nbt")
            nbt();
        else if (scenario == "dyed")
            dyed();
        else
            throw std::runtime_error("unknown test case");
    } catch (const std::exception &error) {
        std::clog << "Crafting output metadata regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
