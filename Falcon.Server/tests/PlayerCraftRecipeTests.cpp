#include "Core/Event/EventBus.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/CraftingEventPacket.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/CraftingRecipeTable.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack makeItem(ServerNetworkHandler &owner, const std::string &identifier, int32_t count) {
        ItemStack item;
        item.mDefinition = owner.getItemDefinitions().getDefinition(identifier);
        item.mBlockDefinition = owner.getBlockDefinitions().getDefinition(identifier);
        item.mCount = count;
        return item;
    }

    ItemStackRequestSlotData slotOf(ContainerSlotType container, int32_t slot) {
        ItemStackRequestSlotData data;
        data.mContainer = container;
        data.mContainerName.mContainer = container;
        data.mSlot = slot;
        return data;
    }

    // a shapeless one-ingredient recipe (a log into planks, say): the simplest grid craft to drive
    bool findSimpleRecipe(ServerNetworkHandler &owner, int32_t &outNetId, std::string &outIngredient,
                          std::string &outOutput, int32_t &outOutputCount) {
        const std::vector<ItemStack> &outputs = owner.getRecipeOutputs();
        const std::vector<uint32_t> &sources = owner.getRecipeSourceIndices();
        const CraftingRecipeData *recipes = CraftingRecipeTable::getRecipes();
        const CraftingIngredientData *ingredients = CraftingRecipeTable::getIngredients();
        const CraftingOutputData *recipeOutputs = CraftingRecipeTable::getOutputs();

        for (size_t k = 0; k < outputs.size() && k < sources.size(); ++k) {
            const CraftingRecipeData &source = recipes[sources[k]];
            if (source.mWidth > 0 || source.mIngredientCount != 1 || source.mOutputCount == 0)
                continue;
            const CraftingIngredientData &ingredient = ingredients[source.mIngredientOffset];
            if (ingredient.mItemId == nullptr || ingredient.mCount != 1)
                continue;
            const CraftingOutputData &output = recipeOutputs[source.mOutputOffset];
            if (owner.getItemDefinitions().getDefinition(ingredient.mItemId) == nullptr
                || owner.getItemDefinitions().getDefinition(output.mItemId) == nullptr)
                continue;

            outNetId = (int32_t) k + 1;
            outIngredient = ingredient.mItemId;
            outOutput = output.mItemId;
            outOutputCount = output.mCount;
            return true;
        }
        return false;
    }

    void legacyCraftEvent(ServerNetworkHandler &owner, const ItemStack &ingredient, const ItemStack &output) {
        const NetworkIdentifier id("legacy-craft", 4001);
        ServerPlayer player(id, 4001);
        player.moveToLevel(owner.getLevel());
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &owner);
        PlayerInventory &inventory = player.getInventory();
        inventory.setCraftingItem(0, ingredient);
        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot)
            inventory.setItem(slot, makeItem(owner, "minecraft:stone", 64));

        CraftingEventPacket packet;
        packet.mOutputs.push_back(output);
        auto &events = owner.getEventBus().before().mCraftItem;
        int callbacks = 0;
        bool cancel = true;
        bool changeGrid = false;
        const auto subscription = events.subscribe([&](CraftItemBeforeEvent &event) {
            ++callbacks;
            require(event.mInputs.size() == 1 && event.mInputs.front().mCount == 1
                            && event.mSlots.size() == 1 && event.mSlots.front().second == 1,
                    "the event did not report the consumed ingredient");
            event.setCancelled(cancel);
            if (changeGrid)
                inventory.setCraftingItem(0, ItemStack::air());
        });

        bool payloadReadOnly = true;
        LoadedPlugin listener;
        listener.mDescription.mName = "Craft fixture";
        listener.mEnabled = true;
        const FalconServerApi &api = PluginServerApi::get();
        const auto pluginSubscription = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_CRAFT_ITEM, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const FalconServerApi &api = PluginServerApi::get();
                    auto &payloadReadOnly = *static_cast<bool *>(data);
                    FalconItem *ingredient = api.eventDropAt(event, 0);
                    FalconItem *result = api.eventResult(event);
                    const uint32_t resultCount = api.itemCount(result);
                    api.itemSetCount(ingredient, 7);
                    api.itemSetCount(result, resultCount + 1);
                    api.eventSetDrops(event, nullptr, 0);
                    payloadReadOnly = payloadReadOnly && api.eventDropCount(event) == 1
                                      && api.itemCount(ingredient) == 1 && api.itemCount(result) == resultCount;
                }, &payloadReadOnly);
        require(pluginSubscription != 0, "could not subscribe to the craft event");

        InventoryHandler::handleCraftingEvent(owner, player, packet);
        require(callbacks == 0 && inventory.getCraftingItem(0).mCount == 1,
                "a craft with no room for its output fired an event or consumed its input");

        inventory.setItem(0, ItemStack::air());
        InventoryHandler::handleCraftingEvent(owner, player, packet);
        require(callbacks == 1 && inventory.getCraftingItem(0).mCount == 1 && inventory.getItem(0).isAir(),
                "cancelling the legacy craft changed the inventory");

        cancel = false;
        changeGrid = true;
        InventoryHandler::handleCraftingEvent(owner, player, packet);
        require(callbacks == 2 && inventory.getCraftingItem(0).isAir() && inventory.getItem(0).isAir(),
                "a legacy craft committed after the callback removed its ingredient");

        changeGrid = false;
        inventory.setCraftingItem(0, ingredient);
        InventoryHandler::handleCraftingEvent(owner, player, packet);
        require(callbacks == 3 && inventory.getCraftingItem(0).isAir()
                        && inventory.getItem(0).mDefinition == output.mDefinition
                        && inventory.getItem(0).mCount == output.mCount,
                "a validated legacy craft did not commit once");
        require(payloadReadOnly, "a plugin changed the validated inputs or output of a craft event");
        api.unsubscribe(pluginSubscription);
        events.unsubscribe(subscription);
    }

    void run(ServerNetworkHandler &owner) {
        int32_t netId = 0;
        int32_t outputCount = 0;
        std::string ingredient;
        std::string output;
        require(findSimpleRecipe(owner, netId, ingredient, output, outputCount),
                "no one-ingredient shapeless crafting recipe was loaded");

        legacyCraftEvent(owner, makeItem(owner, ingredient, 1), owner.getRecipeOutputs()[(size_t) netId - 1]);

        PlayerInventory inventory;
        // the 2x2 grid, local slot 0 = network slot 28
        inventory.setCraftingItem(0, makeItem(owner, ingredient, 1));

        ItemStackRequest request;
        request.mRequestId = -1;

        ItemStackRequestAction craft;
        craft.mType = ItemStackRequestActionType::CraftRecipe;
        craft.mRecipeNetworkId = netId;
        craft.mNumberOfRequestedCrafts = 1;
        request.mActions.push_back(craft);

        ItemStackRequestAction consume;
        consume.mType = ItemStackRequestActionType::Consume;
        consume.mCount = 1;
        consume.mSource = slotOf(ContainerSlotType::CraftingInput, PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST);
        request.mActions.push_back(consume);

        ItemStackRequestAction take;
        take.mType = ItemStackRequestActionType::Take;
        take.mCount = outputCount;
        take.mSource = slotOf(ContainerSlotType::CreatedOutput, 50);
        take.mDestination = slotOf(ContainerSlotType::Inventory, 0);
        request.mActions.push_back(take);

        const std::vector<CreativeItemData> creative;
        ItemStack crafted = ItemStack::air();
        ItemStackRequestContext requestContext;
        requestContext.mInventory = &inventory;
        requestContext.mCreativeItems = &creative;
        requestContext.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext.mCraftingTableOpen = true;
        requestContext.mFurnaceOpen = false;
        requestContext.mOpenContainer = nullptr;
        requestContext.mOutDroppedItems = nullptr;
        requestContext.mCodecContext = &owner.getCodecContext();
        requestContext.mOutBundles = nullptr;
        requestContext.mPlayerXpLevel = 0;
        requestContext.mCreativeMode = false;
        requestContext.mOutEnchantLevelsConsumed = nullptr;
        requestContext.mAnvilOpen = false;
        requestContext.mOutAnvilLevelsConsumed = nullptr;
        requestContext.mOutAnvilUsed = nullptr;
        requestContext.mCartographyMaps = nullptr;
        requestContext.mOutCartographyLock = nullptr;
        requestContext.mStonecutterRecipes = nullptr;
        int craftedGridWidth = 0;
        requestContext.mOutCraftedRecipeItem = &crafted;
        requestContext.mOutCraftGridWidth = &craftedGridWidth;
        const ItemStackResponseEntry entry = ItemStackRequestHandler::execute(requestContext, request);

        require(entry.mResult == ItemStackRequestHandler::RESULT_OK, "a valid grid craft was refused");
        require(!crafted.isAir() && crafted.mDefinition != nullptr
                        && crafted.mDefinition->getIdentifier() == output,
                "the crafted item reported to scripts is not the recipe output");
        require(crafted.mCount == outputCount, "the crafted item count is not the recipe output count");
        require(craftedGridWidth == CraftingGrid::SMALL_WIDTH, "the event did not record the actual craft grid");

        ItemStackRequest batch;
        batch.mRequestId = -4;
        ItemStackRequestAction automatic = craft;
        automatic.mType = ItemStackRequestActionType::CraftRecipeAuto;
        automatic.mNumberOfRequestedCrafts = 3;
        batch.mActions.push_back(automatic);

        ItemStackRequestAction prediction;
        prediction.mType = ItemStackRequestActionType::CraftResultsDeprecated;
        prediction.mTimesCrafted = 3;
        prediction.mResultItems.push_back(makeItem(owner, output, outputCount));
        batch.mActions.push_back(prediction);

        ItemStackRequestAction fromInventory = consume;
        fromInventory.mSource = slotOf(ContainerSlotType::HotbarAndInventory, 5);
        batch.mActions.push_back(fromInventory);
        fromInventory.mCount = 2;
        fromInventory.mSource = slotOf(ContainerSlotType::HotbarAndInventory, 6);
        batch.mActions.push_back(fromInventory);
        for (int slot = 0; slot < 3; ++slot) {
            ItemStackRequestAction takeBatch = take;
            takeBatch.mDestination = slotOf(ContainerSlotType::HotbarAndInventory, slot);
            batch.mActions.push_back(takeBatch);
        }

        PlayerInventory batchInventory;
        batchInventory.setItem(5, makeItem(owner, ingredient, 1));
        batchInventory.setItem(6, makeItem(owner, ingredient, 2));
        PlayerInventory shortBatch = batchInventory;
        shortBatch.setItem(6, makeItem(owner, ingredient, 1));

        const auto executeBatch = [&](PlayerInventory &target, const ItemStackRequest &craftRequest) {
        ItemStackRequestContext requestContext;
        requestContext.mInventory = &target;
        requestContext.mCreativeItems = &creative;
        requestContext.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext.mCraftingTableOpen = false;
        requestContext.mFurnaceOpen = false;
        return ItemStackRequestHandler::execute(requestContext, craftRequest);
        };
        require(executeBatch(batchInventory, batch).mResult == ItemStackRequestHandler::RESULT_OK,
                "recipe book batch with an empty crafting grid was refused");
        require(batchInventory.getItem(5).isAir() && batchInventory.getItem(6).isAir(),
                "recipe book did not consume both ingredient stacks");
        for (int slot = 0; slot < 3; ++slot) {
            const ItemStack &result = batchInventory.getItem(slot);
            require(!result.isAir() && result.mDefinition->getIdentifier() == output && result.mCount == outputCount,
                    "recipe book did not produce the requested batch");
        }

        batch.mActions[3].mCount = 1;
        require(executeBatch(shortBatch, batch).mResult != ItemStackRequestHandler::RESULT_OK,
                "the recipe book accepted fewer ingredients than the batch needs");
        require(shortBatch.getItem(0).isAir() && shortBatch.getItem(5).mCount == 1
                        && shortBatch.getItem(6).mCount == 1,
                "the rejected recipe book batch changed the inventory");

        PlayerInventory mismatched;
        mismatched.setItem(5, makeItem(owner, ingredient, 1));
        mismatched.setItem(6, makeItem(owner, ingredient, 2));
        batch.mActions[3].mCount = 2;
        batch.mActions[0].mNumberOfRequestedCrafts = 1;
        require(executeBatch(mismatched, batch).mResult != ItemStackRequestHandler::RESULT_OK
                        && mismatched.getItem(0).isAir() && mismatched.getItem(6).mCount == 2,
                "the prediction overrode the recipe book batch size");

        ItemStackRequest withRemainder;
        withRemainder.mRequestId = -5;
        automatic.mRecipeNetworkId = 0;
        automatic.mNumberOfRequestedCrafts = 2;
        const auto &sources = owner.getRecipeSourceIndices();
        for (size_t index = 0; index < sources.size(); ++index) {
            if (sources[index] < CraftingRecipeTable::getRecipeCount()
                && std::string(CraftingRecipeTable::getRecipes()[sources[index]].mRecipeId) == "minecraft:honey_block") {
                automatic.mRecipeNetworkId = (int32_t) index + 1;
                break;
            }
        }
        require(automatic.mRecipeNetworkId != 0, "the honey block recipe was not loaded");
        prediction.mTimesCrafted = 2;
        prediction.mResultItems = {makeItem(owner, "minecraft:honey_block", 1),
                                   makeItem(owner, "minecraft:glass_bottle", 4)};
        fromInventory.mSource = slotOf(ContainerSlotType::HotbarAndInventory, 5);
        fromInventory.mCount = 8;
        take.mCount = 2;
        ItemStackRequestAction create;
        create.mType = ItemStackRequestActionType::Create;
        create.mSlot = 1;
        ItemStackRequestAction takeRemainder = take;
        takeRemainder.mCount = 8;
        takeRemainder.mDestination = slotOf(ContainerSlotType::Inventory, 1);
        withRemainder.mActions = {automatic, prediction, fromInventory, take, create, takeRemainder};

        PlayerInventory honey;
        honey.setItem(5, makeItem(owner, "minecraft:honey_bottle", 8));
        PlayerInventory invalidRemainder = honey;
        const auto executeHoney = [&](PlayerInventory &target) {
        ItemStackRequestContext requestContext2;
        requestContext2.mInventory = &target;
        requestContext2.mCreativeItems = &creative;
        requestContext2.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext2.mRecipeSourceIndices = &sources;
        requestContext2.mCraftingTableOpen = true;
        requestContext2.mFurnaceOpen = false;
        requestContext2.mOpenContainer = nullptr;
        requestContext2.mOutDroppedItems = nullptr;
        requestContext2.mCodecContext = &owner.getCodecContext();
        return ItemStackRequestHandler::execute(requestContext2, withRemainder);
        };
        require(executeHoney(honey).mResult == ItemStackRequestHandler::RESULT_OK && honey.getItem(5).isAir()
                        && honey.getItem(0).mCount == 2
                        && honey.getItem(0).mDefinition->getIdentifier() == "minecraft:honey_block"
                        && honey.getItem(1).mCount == 8
                        && honey.getItem(1).mDefinition->getIdentifier() == "minecraft:glass_bottle",
                "the honey block batch did not return the recipe's empty bottles");
        withRemainder.mActions[4].mSlot = 2;
        require(executeHoney(invalidRemainder).mResult != ItemStackRequestHandler::RESULT_OK
                        && invalidRemainder.getItem(0).isAir() && invalidRemainder.getItem(5).mCount == 8,
                "an invalid result index left a partial craft in the inventory");

        // the ingredients a craft was matched on cannot be swapped away before they are consumed
        take.mCount = outputCount;
        PlayerInventory swapped;
        swapped.setCraftingItem(0, makeItem(owner, ingredient, 1));
        swapped.setItem(5, makeItem(owner, "minecraft:dirt", 1));
        ItemStackRequest forged;
        forged.mRequestId = -3;
        forged.mActions.push_back(craft);
        ItemStackRequestAction swap;
        swap.mType = ItemStackRequestActionType::Swap;
        swap.mSource = slotOf(ContainerSlotType::CraftingInput, PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST);
        swap.mDestination = slotOf(ContainerSlotType::Inventory, 5);
        forged.mActions.push_back(swap);
        forged.mActions.push_back(consume);
        forged.mActions.push_back(take);
        ItemStackRequestContext requestContext2;
        requestContext2.mInventory = &swapped;
        requestContext2.mCreativeItems = &creative;
        requestContext2.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext2.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext2.mCraftingTableOpen = false;
        requestContext2.mFurnaceOpen = false;
        requestContext2.mOpenContainer = nullptr;
        requestContext2.mOutDroppedItems = nullptr;
        requestContext2.mCodecContext = &owner.getCodecContext();
        requestContext2.mOutBundles = nullptr;
        requestContext2.mPlayerXpLevel = 0;
        requestContext2.mCreativeMode = false;
        requestContext2.mOutEnchantLevelsConsumed = nullptr;
        requestContext2.mAnvilOpen = false;
        requestContext2.mOutAnvilLevelsConsumed = nullptr;
        requestContext2.mOutAnvilUsed = nullptr;
        requestContext2.mCartographyMaps = nullptr;
        requestContext2.mOutCartographyLock = nullptr;
        requestContext2.mStonecutterRecipes = nullptr;
        requestContext2.mOutCraftedRecipeItem = nullptr;
        const ItemStackResponseEntry refused = ItemStackRequestHandler::execute(requestContext2, forged);
        require(refused.mResult != ItemStackRequestHandler::RESULT_OK,
                "a craft paid with another item than its ingredient was accepted");
        require(swapped.getItem(0).isAir() && !swapped.getItem(5).isAir()
                        && swapped.getItem(5).mDefinition->getIdentifier() == "minecraft:dirt",
                "a refused craft still changed the inventory");

        // a request that crafts nothing leaves the crafted item untouched
        ItemStackRequest empty;
        empty.mRequestId = -2;
        ItemStack none = ItemStack::air();
        PlayerInventory spare;
                ItemStackRequestContext requestContext3;
        requestContext3.mInventory = &spare;
        requestContext3.mCreativeItems = &creative;
        requestContext3.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext3.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext3.mCraftingTableOpen = false;
        requestContext3.mFurnaceOpen = false;
        requestContext3.mOpenContainer = nullptr;
        requestContext3.mOutDroppedItems = nullptr;
        requestContext3.mCodecContext = &owner.getCodecContext();
        requestContext3.mOutBundles = nullptr;
        requestContext3.mPlayerXpLevel = 0;
        requestContext3.mCreativeMode = false;
        requestContext3.mOutEnchantLevelsConsumed = nullptr;
        requestContext3.mAnvilOpen = false;
        requestContext3.mOutAnvilLevelsConsumed = nullptr;
        requestContext3.mOutAnvilUsed = nullptr;
        requestContext3.mCartographyMaps = nullptr;
        requestContext3.mOutCartographyLock = nullptr;
        requestContext3.mStonecutterRecipes = nullptr;
        requestContext3.mOutCraftedRecipeItem = &none;
        ItemStackRequestHandler::execute(requestContext3, empty);
        require(none.isAir(), "a request with no craft still reported a crafted item");
    }
}

int main() {
    try {
        ServerNetworkHandler owner("Player craft recipe", "", 1);
        run(owner);
    } catch (const std::exception &error) {
        std::clog << "Player craft recipe regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
