#include "Network/ServerNetworkHandler.h"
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
    int32_t registerOption() {
        std::vector<EnchantOptionData> options(3);
        for (EnchantOptionData &option: options) {
            option.mCost = 30;
            EnchantEntry sharpness;
            sharpness.mType = EnchantmentIds::SHARPNESS;
            sharpness.mLevel = 1;
            option.mEnchants0.push_back(sharpness);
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
}

int main() {
    try {
        ServerNetworkHandler owner("Enchanting table", "", 1);
        run(owner);
    } catch (const std::exception &error) {
        std::clog << "Enchanting table regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
