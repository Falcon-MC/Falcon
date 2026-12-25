#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"

#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    constexpr int32_t DIRT = 1;
    constexpr int32_t SWORD = 2;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack stack(const char *identifier, int count) {
        ItemStack item;
        item.mDefinition = std::make_shared<ItemDefinition>(identifier, 1, false, Tag());
        item.mCount = count;
        return item;
    }

    std::vector<CreativeItemData> creativeItems() {
        std::vector<CreativeItemData> items(2);
        items[0].mNetId = DIRT;
        items[0].mItem = stack("minecraft:dirt", 1);
        items[1].mNetId = SWORD;
        items[1].mItem = stack("minecraft:diamond_sword", 1);
        return items;
    }

    ItemStackRequestSlotData slotOf(ContainerSlotType container, int32_t slot) {
        ItemStackRequestSlotData data;
        data.mContainer = container;
        data.mContainerName.mContainer = container;
        data.mSlot = slot;
        return data;
    }

    ItemStackRequestAction fromCreative(ItemStackRequestActionType type, int32_t count) {
        ItemStackRequestAction action;
        action.mType = type;
        action.mCount = count;
        action.mSource = slotOf(ContainerSlotType::CreatedOutput, 50);
        return action;
    }

    ItemStackRequestAction placeInto(ContainerSlotType container, int32_t slot, int32_t count) {
        ItemStackRequestAction place = fromCreative(ItemStackRequestActionType::Place, count);
        place.mDestination = slotOf(container, slot);
        return place;
    }

    bool request(PlayerInventory &inventory, int32_t creativeItem, const std::vector<ItemStackRequestAction> &actions,
                 std::vector<ItemStack> *dropped = nullptr) {
        ItemStackRequest request;
        request.mRequestId = -1;

        ItemStackRequestAction craft;
        craft.mType = ItemStackRequestActionType::CraftCreative;
        craft.mCreativeItemNetworkId = creativeItem;
        craft.mNumberOfRequestedCrafts = 1;
        request.mActions.push_back(craft);

        ItemStackRequestAction results;
        results.mType = ItemStackRequestActionType::CraftResultsDeprecated;
        request.mActions.push_back(results);

        request.mActions.insert(request.mActions.end(), actions.begin(), actions.end());

        const std::vector<CreativeItemData> creative = creativeItems();
        const std::vector<ItemStack> recipeOutputs;
        const std::vector<uint32_t> recipeSourceIndices;
        ItemStackRequestContext context;
        context.mInventory = &inventory;
        context.mCreativeItems = &creative;
        context.mRecipeOutputs = &recipeOutputs;
        context.mRecipeSourceIndices = &recipeSourceIndices;
        context.mOutDroppedItems = dropped;
        context.mCreativeMode = true;
        return ItemStackRequestHandler::execute(context, request).mResult == ItemStackRequestHandler::RESULT_OK;
    }

    bool holds(const PlayerInventory &inventory, int slot, int count) {
        const ItemStack &item = inventory.getItem(slot);
        return count == 0 ? item.isAir() : !item.isAir() && item.mCount == count;
    }

    void shiftClickFillsStacksFirst() {
        PlayerInventory inventory;
        inventory.setItem(3, stack("minecraft:dirt", 40));
        inventory.setItem(12, stack("minecraft:dirt", 50));

        require(request(inventory, DIRT,
                        {placeInto(ContainerSlotType::Hotbar, 3, 24), placeInto(ContainerSlotType::Inventory, 12, 14),
                         placeInto(ContainerSlotType::Hotbar, 0, 26)}),
                "a shift click shared between three slots was refused");
        require(holds(inventory, 3, 64) && holds(inventory, 12, 64) && holds(inventory, 0, 26),
                "a shift click did not share the stack between the slots");
        require(inventory.getItem(3).mNetId != inventory.getItem(12).mNetId
                        && inventory.getItem(12).mNetId != inventory.getItem(0).mNetId,
                "two slots filled by one shift click share an id");
    }

    void shiftClickIntoEmptyOrFullInventory() {
        PlayerInventory empty;
        require(request(empty, DIRT, {placeInto(ContainerSlotType::HotbarAndInventory, 0, 64)}) && holds(empty, 0, 64),
                "a full stack was refused in an empty slot");
        require(request(empty, SWORD, {placeInto(ContainerSlotType::HotbarAndInventory, 1, 1)}) && holds(empty, 1, 1),
                "a sword was refused in an empty slot");

        PlayerInventory full;
        full.setItem(0, stack("minecraft:dirt", 60));
        require(request(full, DIRT, {placeInto(ContainerSlotType::Hotbar, 0, 4)}) && holds(full, 0, 64),
                "the rest of the stack with nowhere to go refused the request");
    }

    void oneStackPerRequest() {
        PlayerInventory inventory;
        require(!request(inventory, DIRT,
                         {placeInto(ContainerSlotType::Hotbar, 0, 64), placeInto(ContainerSlotType::Hotbar, 1, 1)})
                        && holds(inventory, 0, 0) && holds(inventory, 1, 0),
                "more than a stack came out of one creative item");
        require(!request(inventory, SWORD,
                         {placeInto(ContainerSlotType::Hotbar, 0, 1), placeInto(ContainerSlotType::Hotbar, 1, 1)}),
                "two swords came out of one creative item");
    }

    void dropFromTheCreativeInventory() {
        for (int32_t count: {1, 64}) {
            PlayerInventory inventory;
            std::vector<ItemStack> dropped;
            require(request(inventory, DIRT, {fromCreative(ItemStackRequestActionType::Drop, count)}, &dropped)
                            && dropped.size() == 1 && dropped.front().mCount == count,
                    "dropping " + std::to_string(count) + " from the creative inventory was refused");
        }
    }
}

int main() {
    try {
        shiftClickFillsStacksFirst();
        shiftClickIntoEmptyOrFullInventory();
        oneStackPerRequest();
        dropFromTheCreativeInventory();
    } catch (const std::exception &error) {
        std::clog << "Creative inventory regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
