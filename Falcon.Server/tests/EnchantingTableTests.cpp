#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/EnchantmentHelper.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Level.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    using Action = ItemStackRequestActionType;
    using Slot = ContainerSlotType;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack makeItem(ServerNetworkHandler &owner, const std::string &identifier, int32_t count) {
        ItemStack item;
        item.mDefinition = owner.getItemDefinitions().getDefinition(identifier);
        require(item.mDefinition != nullptr, "missing item definition " + identifier);
        item.mCount = count;
        return item;
    }

    ItemStackRequestSlotData slot(Slot type, int index) {
        ItemStackRequestSlotData result;
        result.mContainer = type;
        result.mContainerName.mContainer = type;
        result.mSlot = index;
        return result;
    }

    ItemStackRequestAction move(Action type, Slot from, int fromSlot, Slot to, int toSlot, int count) {
        ItemStackRequestAction result;
        result.mType = type;
        result.mCount = count;
        result.mSource = slot(from, fromSlot);
        result.mDestination = slot(to, toSlot);
        return result;
    }

    ItemStackRequestAction consume(Slot from, int count) {
        ItemStackRequestAction result;
        result.mType = Action::Consume;
        result.mCount = count;
        result.mSource = slot(from, 0);
        return result;
    }

    int execute(ServerNetworkHandler &owner, PlayerInventory &inventory, const ItemStackRequest &request) {
        const std::vector<CreativeItemData> creative;
        ItemStackRequestContext requestContext;
        requestContext.mInventory = &inventory;
        requestContext.mCreativeItems = &creative;
        requestContext.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext.mCraftingTableOpen = false;
        requestContext.mFurnaceOpen = false;
        requestContext.mOpenContainer = nullptr;
        requestContext.mOutDroppedItems = nullptr;
        requestContext.mCodecContext = &owner.getCodecContext();
        requestContext.mOutBundles = nullptr;
        requestContext.mPlayerXpLevel = 30;
        return ItemStackRequestHandler::execute(requestContext, request)
                .mResult;
    }

    // the third option of a table: three levels and three of the material
    int32_t registerOption(int32_t enchantment = EnchantmentIds::SHARPNESS) {
        std::vector<EnchantOptionData> options(3);
        for (EnchantOptionData &option: options) {
            option.mCost = 30;
            EnchantEntry entry;
            entry.mType = enchantment;
            entry.mLevel = 1;
            option.mEnchants0.push_back(entry);
        }
        EnchantmentHelper::registerOptions(options);
        EnchantmentHelper::discardOptions({options[0].mEnchantNetId, options[1].mEnchantNetId});
        return options[2].mEnchantNetId;
    }

    ItemStackRequest enchant(int32_t option) {
        ItemStackRequestAction craft;
        craft.mType = Action::CraftRecipe;
        craft.mRecipeNetworkId = option;
        craft.mNumberOfRequestedCrafts = 1;

        ItemStackRequest request;
        request.mRequestId = -1;
        request.mActions = {craft, consume(Slot::EnchantingInput, 1), consume(Slot::EnchantingMaterial, 3),
                            move(Action::Place, Slot::CreatedOutput, 50, Slot::EnchantingInput, 0, 1)};
        return request;
    }

    void run(ServerNetworkHandler &owner) {
        const int32_t option = registerOption();

        // the second slot takes lapis lazuli only
        PlayerInventory inventory;
        inventory.setItem(0, makeItem(owner, "minecraft:dirt", 3));
        inventory.setItem(1, makeItem(owner, "minecraft:lapis_lazuli", 3));
        ItemStackRequest fill;
        fill.mActions = {move(Action::Place, Slot::Inventory, 0, Slot::EnchantingMaterial, 0, 3)};
        require(execute(owner, inventory, fill) == ItemStackRequestHandler::RESULT_ERROR,
                "the enchanting table took dirt as its material");
        fill.mActions = {move(Action::Place, Slot::Inventory, 1, Slot::EnchantingMaterial, 0, 3)};
        require(execute(owner, inventory, fill) == ItemStackRequestHandler::RESULT_OK,
                "the enchanting table refused lapis lazuli");

        // whatever sits in the slot, only lapis lazuli pays
        PlayerInventory unpaid;
        *unpaid.resolveSlot(Slot::EnchantingInput, 0) = makeItem(owner, "minecraft:diamond_sword", 1);
        *unpaid.resolveSlot(Slot::EnchantingMaterial, 0) = makeItem(owner, "minecraft:dirt", 3);
        require(execute(owner, unpaid, enchant(option)) == ItemStackRequestHandler::RESULT_ERROR
                        && ItemEnchantments::read(*unpaid.resolveSlot(Slot::EnchantingInput, 0)).empty(),
                "dirt paid for an enchantment");

        *inventory.resolveSlot(Slot::EnchantingInput, 0) = makeItem(owner, "minecraft:diamond_sword", 1);
        require(execute(owner, inventory, enchant(option)) == ItemStackRequestHandler::RESULT_OK
                        && ItemEnchantments::getLevel(*inventory.resolveSlot(Slot::EnchantingInput, 0),
                                                      EnchantmentIds::SHARPNESS) == 1
                        && inventory.resolveSlot(Slot::EnchantingMaterial, 0)->isAir(),
                "lapis lazuli did not pay for the enchantment");

        // an enchanted item takes no option, even one rolled for a plain item of its kind
        const int32_t again = registerOption();
        *inventory.resolveSlot(Slot::EnchantingMaterial, 0) = makeItem(owner, "minecraft:lapis_lazuli", 3);
        require(execute(owner, inventory, enchant(again)) == ItemStackRequestHandler::RESULT_ERROR,
                "an enchanted item was enchanted again");
        EnchantmentHelper::discardOptions({again});
    }

    void enchantEvent(ServerNetworkHandler &owner) {
        const NetworkIdentifier id("enchant-event", 4001);
        ServerPlayer player(id, 4001);
        player.getExperience().setXpLevel(30);
        PlayerInventory &inventory = player.getInventory();
        auto &input = *inventory.resolveSlot(Slot::EnchantingInput, 0);
        auto &lapis = *inventory.resolveSlot(Slot::EnchantingMaterial, 0);
        const ItemStack helmet = makeItem(owner, "minecraft:diamond_helmet", 1);
        const ItemStack material = makeItem(owner, "minecraft:lapis_lazuli", 3);
        input = helmet;
        lapis = material;

        int32_t levels = -1;
        bool replaced = false;
        std::vector<ItemStack> drops;
        ItemStackRequestContext context;
        context.mInventory = &inventory;
        context.mCreativeItems = &owner.getCreativeItems();
        context.mRecipeOutputs = &owner.getRecipeOutputs();
        context.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        context.mCodecContext = &owner.getCodecContext();
        context.mPlayerXpLevel = 30;
        context.mOutEnchantLevelsConsumed = &levels;
        context.mOutEnchantResultChanged = &replaced;
        context.mOutDroppedItems = &drops;
        context.mEventPlayer = &player;
        context.mEventBus = &owner.getEventBus();

        const ItemStack pickaxe = makeItem(owner, "minecraft:diamond_pickaxe", 1);
        struct Decision {
            PlayerInventory &mInventory;
            const ItemStack &mMaterial;
            int mCalls = 0;
            uint32_t mResultCount = 1;
            bool mCancel = true;
            bool mMutateInventory = false;
            bool mPayloadValid = true;
        } decision{inventory, material};
        LoadedPlugin listener;
        listener.mDescription.mName = "Enchanting fixture";
        listener.mEnabled = true;
        const FalconServerApi &api = PluginServerApi::get();
        const auto subscription = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_ITEM_ENCHANT, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const FalconServerApi &api = PluginServerApi::get();
                    auto &decision = *static_cast<Decision *>(data);
                    ++decision.mCalls;
                    const char *inputType = api.itemIdentifier(api.eventItem(event));
                    auto *result = api.eventResult(event);
                    decision.mPayloadValid = decision.mPayloadValid && inputType != nullptr
                            && std::string(inputType) == "minecraft:diamond_helmet"
                            && api.eventAmount(event) == 3 && api.eventPreviousAmount(event) == 30
                            && api.itemEnchantmentLevel(result, EnchantmentIds::PROTECTION) == 1;
                    auto *replacement = api.itemCreate("minecraft:diamond_pickaxe", 1);
                    decision.mPayloadValid &= replacement != nullptr;
                    api.itemSetCount(replacement, decision.mResultCount);
                    api.eventSetResult(event, replacement);
                    api.itemDestroy(replacement);
                    api.eventSetCancelled(event, decision.mCancel);
                    if (decision.mMutateInventory)
                        decision.mInventory.setItem(7, decision.mMaterial);
                }, &decision);
        require(subscription != 0, "could not subscribe to the enchantment event");

        const int32_t option = registerOption(EnchantmentIds::PROTECTION);
        const ItemStackRequest request = enchant(option);
        const auto rejectedWithoutPayment = [&](const ItemStackRequest &attempt) {
            require(ItemStackRequestHandler::execute(context, attempt).mResult == ItemStackRequestHandler::RESULT_ERROR
                            && input == helmet && lapis == material && inventory.getArmor(0).isAir() && drops.empty()
                            && levels == -1 && !replaced,
                    "a rejected enchantment changed its ingredients, output, or payment");
        };

        ItemStackRequest incomplete = request;
        incomplete.mActions.pop_back();
        rejectedWithoutPayment(incomplete);
        require(decision.mCalls == 0, "an incomplete enchantment fired the event");
        rejectedWithoutPayment(request);
        require(decision.mCalls == 1, "the cancelled enchantment did not fire exactly once");

        decision.mCancel = false;
        decision.mResultCount = 2;
        rejectedWithoutPayment(request);
        require(decision.mCalls == 2, "the oversized replacement did not fire exactly once");

        decision.mResultCount = 1;
        ItemStackRequest incompatible = request;
        incompatible.mActions.back() = move(Action::Take, Slot::CreatedOutput, 50, Slot::Armor, 0, 1);
        rejectedWithoutPayment(incompatible);
        require(decision.mCalls == 3, "the original helmet was not accepted in the armor slot during preparation");

        decision.mMutateInventory = true;
        rejectedWithoutPayment(request);
        require(inventory.getItem(7).mDefinition == material.mDefinition,
                "the transaction overwrote a callback's inventory change");
        decision.mMutateInventory = false;

        const auto entry = ItemStackRequestHandler::execute(context, request);
        require(entry.mResult == ItemStackRequestHandler::RESULT_OK && replaced && levels == 3
                        && decision.mCalls == 5 && decision.mPayloadValid,
                "the enchantment event had incorrect data or failed to commit the replacement exactly once");
        require(input.mDefinition == pickaxe.mDefinition && input.mCount == 1 && input.mUsingNetId
                        && lapis.isAir() && drops.empty(),
                "the replacement did not commit with the original payment");
        int32_t cost = 0;
        require(!EnchantmentHelper::peekOptionCost(option, cost), "a committed enchantment kept its option");
        api.unsubscribe(subscription);
    }
}

int main() {
    try {
        ServerNetworkHandler owner("Enchanting table", "", 1);
        run(owner);
        enchantEvent(owner);
    } catch (const std::exception &error) {
        std::clog << "Enchanting table regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
