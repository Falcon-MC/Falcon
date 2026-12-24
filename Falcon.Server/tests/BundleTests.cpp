#include "Core/NBT/NbtIo.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Inventory/BundleInventory.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"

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

    ItemStack makeBundle(ServerNetworkHandler &owner, int32_t id, int32_t diamonds) {
        ItemStack bundle = makeItem(owner, "minecraft:bundle", 1);
        bundle.mTag = Tag::ofCompound();
        bundle.mTag.putInt(BundleInventory::TAG_BUNDLE_ID, id);
        std::vector<ItemStack> contents((size_t) BundleInventory::SIZE, ItemStack::air());
        if (diamonds > 0)
            contents[0] = makeItem(owner, "minecraft:diamond", diamonds);
        BundleInventory::writeContents(bundle, contents);
        return bundle;
    }

    int32_t diamondsIn(ServerNetworkHandler &owner, const ItemStack &bundle) {
        int32_t count = 0;
        for (const ItemStack &item: BundleInventory::readContents(bundle, owner.getCodecContext()))
            count += item.isAir() ? 0 : item.mCount;
        return count;
    }

    ItemStackResponseEntry takeOne(ServerNetworkHandler &owner, PlayerInventory &inventory, int32_t bundleId) {
        ItemStackRequestAction take;
        take.mType = ItemStackRequestActionType::Take;
        take.mCount = 1;
        take.mSource.mContainer = ContainerSlotType::DynamicContainer;
        take.mSource.mContainerName.mContainer = ContainerSlotType::DynamicContainer;
        take.mSource.mContainerName.mHasDynamicId = true;
        take.mSource.mContainerName.mDynamicId = bundleId;
        take.mSource.mSlot = 0;
        take.mDestination.mContainer = ContainerSlotType::Inventory;
        take.mDestination.mContainerName.mContainer = ContainerSlotType::Inventory;
        take.mDestination.mSlot = 5;

        ItemStackRequest request;
        request.mRequestId = -1;
        request.mActions.push_back(take);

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
        requestContext.mPlayerXpLevel = 0;
        requestContext.mCreativeMode = false;
        requestContext.mOutEnchantLevelsConsumed = nullptr;
        requestContext.mAnvilOpen = false;
        requestContext.mOutAnvilLevelsConsumed = nullptr;
        requestContext.mOutAnvilUsed = nullptr;
        requestContext.mCartographyMaps = nullptr;
        requestContext.mOutCartographyLock = nullptr;
        requestContext.mStonecutterRecipes = nullptr;
        requestContext.mOutCraftedRecipeItem = nullptr;
        return ItemStackRequestHandler::execute(requestContext, request);
    }

    ItemStackResponseEntry placeInto(ServerNetworkHandler &owner, PlayerInventory &inventory, int fromSlot,
                                     int32_t bundleId) {
        ItemStackRequestAction place;
        place.mType = ItemStackRequestActionType::Place;
        place.mCount = 1;
        place.mSource.mContainer = ContainerSlotType::Inventory;
        place.mSource.mContainerName.mContainer = ContainerSlotType::Inventory;
        place.mSource.mSlot = fromSlot;
        place.mDestination.mContainer = ContainerSlotType::DynamicContainer;
        place.mDestination.mContainerName.mContainer = ContainerSlotType::DynamicContainer;
        place.mDestination.mContainerName.mHasDynamicId = true;
        place.mDestination.mContainerName.mDynamicId = bundleId;
        place.mDestination.mSlot = 1;

        ItemStackRequest request;
        request.mRequestId = -1;
        request.mActions.push_back(place);

        const std::vector<CreativeItemData> creative;
        ItemStackRequestContext requestContext2;
        requestContext2.mInventory = &inventory;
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
        return ItemStackRequestHandler::execute(requestContext2, request);
    }

    // a bundle holds bundles, never a shulker box; nested as deep as the weight allows, it still saves
    void nesting(ServerNetworkHandler &owner) {
        PlayerInventory inventory;
        inventory.setItem(0, makeBundle(owner, 21, 0));
        inventory.setItem(1, makeItem(owner, "minecraft:undyed_shulker_box", 1));
        inventory.setItem(2, makeBundle(owner, 22, 1));

        require(placeInto(owner, inventory, 1, 21).mResult != ItemStackRequestHandler::RESULT_OK
                        && !inventory.getItem(1).isAir(),
                "a bundle took a shulker box");
        require(placeInto(owner, inventory, 2, 21).mResult == ItemStackRequestHandler::RESULT_OK
                        && inventory.getItem(2).isAir(),
                "a bundle refused another bundle");

        // sixteen bundles weigh a full one: the deepest a player can nest them
        ItemStack nested = makeBundle(owner, 100, 1);
        for (int32_t level = 1; level < 16; ++level) {
            ItemStack outer = makeBundle(owner, 100 + level, 0);
            std::vector<ItemStack> contents((size_t) BundleInventory::SIZE, ItemStack::air());
            contents[0] = nested;
            BundleInventory::writeContents(outer, contents);
            nested = std::move(outer);
        }
        Tag player = Tag::ofCompound();
        player.put("Inventory", Tag::ofList(Tag::Type::Compound, {ItemStackNbt::write(nested, 0)}));

        BinaryStream written;
        NbtIo::writeTag(written, player, NbtVariant::LittleEndian);
        ReadOnlyBinaryStream stream(written.getBuffer());
        require(NbtIo::readTag(stream, NbtVariant::LittleEndian) == player,
                "nested bundles did not survive being saved and read back");
    }

    // ids restart with the server: a bundle kept from before can meet a new one under the same id
    void run(ServerNetworkHandler &owner) {
        PlayerInventory inventory;
        inventory.setItem(0, makeBundle(owner, 7, 8));
        inventory.setItem(1, makeBundle(owner, 7, 0));

        require(takeOne(owner, inventory, 7).mResult != ItemStackRequestHandler::RESULT_OK,
                "a request on an id two bundles share was accepted");
        require(diamondsIn(owner, inventory.getItem(0)) == 8 && diamondsIn(owner, inventory.getItem(1)) == 0
                        && inventory.getItem(5).isAir(),
                "a refused bundle request changed the inventory");

        require(BundleInventory::separateBundleIds(inventory, nullptr), "the shared id was not noticed");
        const int32_t first = BundleInventory::getBundleId(inventory.getItem(0));
        const int32_t second = BundleInventory::getBundleId(inventory.getItem(1));
        require(first != second && first >= 0 && second >= 0, "the two bundles still share an id");
        require(diamondsIn(owner, inventory.getItem(0)) == 8 && diamondsIn(owner, inventory.getItem(1)) == 0,
                "giving a bundle a new id changed its contents");
        require(!BundleInventory::separateBundleIds(inventory, nullptr), "distinct ids were changed again");

        require(takeOne(owner, inventory, first).mResult == ItemStackRequestHandler::RESULT_OK,
                "a request on a bundle with its own id was refused");
        require(diamondsIn(owner, inventory.getItem(0)) == 7 && diamondsIn(owner, inventory.getItem(1)) == 0
                        && !inventory.getItem(5).isAir() && inventory.getItem(5).mCount == 1,
                "taking one item out of a bundle did not move exactly one");
    }
}

int main() {
    try {
        ServerNetworkHandler owner("Bundle", "", 1);
        run(owner);
        nesting(owner);
    } catch (const std::exception &error) {
        std::clog << "Bundle regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
