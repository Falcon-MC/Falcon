#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackRequestHandler.h"

#include "Core/Event/EventBus.h"

#include "Core/Debug/BedrockLog.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "World/Inventory/AnvilRepair.h"
#include "World/Item/BannerPatterns.h"
#include "World/Inventory/BundleInventory.h"
#include "World/Inventory/BannerRecipes.h"
#include "World/Inventory/CartographyRecipes.h"
#include "World/Inventory/ChemistryRecipes.h"
#include "World/Inventory/GridRecipes.h"
#include "World/Inventory/GrindstoneRepair.h"
#include "World/Inventory/StonecutterRecipes.h"
#include "World/Actor/Trade/MerchantOffers.h"
#include "World/Item/ArmorTrims.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/EnchantmentHelper.h"
#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemProperties.h"
#include "World/Level/Block/Actor/BeaconBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "Scripting/Content/CustomContentRegistry.h"

#include <functional>
#include <algorithm>
#include <map>
#include <random>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "World/Inventory/ItemStackRequestDetail.h"

namespace ItemStackRequests {

    namespace {
        // boxes dyed together hold different things: they leave one at a time, the next one with its own data
        bool takesKeptData(const RequestContext &context, const ItemStack *source, int count) {
            return source != &context.mCreatedOutput || context.mKeptData.size() <= 1 || count == 1;
        }

        void giveNextKeptData(RequestContext &context, const ItemStack *source) {
            if (source != &context.mCreatedOutput || context.mKeptData.empty())
                return;
            context.mKeptData.erase(context.mKeptData.begin());
            if (!context.mKeptData.empty() && !context.mCreatedOutput.isAir())
                context.mCreatedOutput.mTag = context.mKeptData.front();
        }
    }

    bool moveItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                   std::vector<TouchedSlot> &touched) {
        ItemStack *source = resolveSlot(inventory, context, action.mSource.mContainerName, action.mSource.mSlot);
        ItemStack *destination = resolveSlot(inventory, context, action.mDestination.mContainerName,
                                             action.mDestination.mSlot);

        if (context.mGrindstoneActive
            && (destination == &context.mCreatedOutput
                || PlayerInventory::grindstoneIndex(action.mDestination.mContainerName.mContainer) >= 0))
            return false;

        if (context.mSmithingActive
            && (destination == &context.mCreatedOutput
                || PlayerInventory::smithingIndex(action.mDestination.mContainerName.mContainer) >= 0))
            return false;

        if (context.mLoomActive
            && (destination == &context.mCreatedOutput
                || PlayerInventory::loomIndex(action.mDestination.mContainerName.mContainer) >= 0))
            return false;

        if (source == nullptr || destination == nullptr || source == destination) {
            return false;
        }

        if (action.mDestination.mContainerName.mContainer == ContainerSlotType::FurnaceResult) {
            return false;
        }

        if (source->isAir() || action.mCount <= 0 || action.mCount > source->mCount
            || !takesKeptData(context, source, action.mCount)) {
            return false;
        }

        if (!destination->isAir() && !PlayerInventory::canStack(*source, *destination)) {
            return false;
        }

        // an empty slot takes one full stack at most: a craft's whole output is taken in several moves
        if (destination->isAir() && action.mCount > PlayerInventory::getMaxStackSize(*source)) {
            return false;
        }

        const int placedCount = action.mCount + (destination->isAir() ? 0 : destination->mCount);
        if (!acceptsInOpenContainer(context, destination, *source, placedCount)) {
            return false;
        }

        if (!inventory.canHoldInSlotType(action.mDestination.mContainerName.mContainer, action.mDestination.mSlot,
                                         *source)
            || !acceptsInSmithingSlot(context, action.mDestination.mContainerName.mContainer, *source)) {
            return false;
        }

        if (!destination->isAir()
            && destination->mCount + action.mCount > PlayerInventory::getMaxStackSize(*destination)) {
            return false;
        }

        if (!checkBundleCapacity(inventory, context, action.mDestination.mContainerName, action.mDestination.mSlot,
                                 *source, action.mCount)) {
            return false;
        }

        if (destination->isAir()) {
            ItemStack moved = *source;
            moved.mCount = action.mCount;
            *destination = moved;
        } else {
            destination->mCount += action.mCount;
        }

        source->mCount -= action.mCount;
        if (source->mCount <= 0) {
            *source = ItemStack::air();
        }
        giveNextKeptData(context, source);

        inventory.assignNetId(*source);
        inventory.assignNetId(*destination);

        markTouched(touched, action.mSource.mContainerName, action.mSource.mSlot);
        markTouched(touched, action.mDestination.mContainerName, action.mDestination.mSlot);
        return true;
    }

    bool swapItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                   std::vector<TouchedSlot> &touched) {
        ItemStack *source = resolveSlot(inventory, context, action.mSource.mContainerName, action.mSource.mSlot);
        ItemStack *destination = resolveSlot(inventory, context, action.mDestination.mContainerName,
                                             action.mDestination.mSlot);

        if ((context.mSmithingActive || context.mGrindstoneActive || context.mLoomActive)
            && (source == &context.mCreatedOutput || destination == &context.mCreatedOutput))
            return false;

        if (source == nullptr || destination == nullptr || source == destination) {
            return false;
        }

        if (action.mSource.mContainerName.mContainer == ContainerSlotType::FurnaceResult
            || action.mDestination.mContainerName.mContainer == ContainerSlotType::FurnaceResult) {
            return false;
        }

        if (!checkBundleSwap(inventory, context, action.mSource.mContainerName, action.mSource.mSlot, *destination)
            || !checkBundleSwap(inventory, context, action.mDestination.mContainerName, action.mDestination.mSlot,
                                *source)) {
            return false;
        }

        if (!acceptsInOpenContainer(context, destination, *source)
            || !acceptsInOpenContainer(context, source, *destination)) {
            return false;
        }

        if (!inventory.canHoldInSlotType(action.mDestination.mContainerName.mContainer, action.mDestination.mSlot,
                                         *source)
            || !inventory.canHoldInSlotType(action.mSource.mContainerName.mContainer, action.mSource.mSlot,
                                            *destination)
            || !acceptsInSmithingSlot(context, action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInSmithingSlot(context, action.mSource.mContainerName.mContainer, *destination)) {
            return false;
        }

        // a created output can hold several stacks: the count is saved as one byte
        if (source->mCount > PlayerInventory::getMaxStackSize(*source)
            || destination->mCount > PlayerInventory::getMaxStackSize(*destination)) {
            return false;
        }

        std::swap(*source, *destination);

        inventory.assignNetId(*source);
        inventory.assignNetId(*destination);

        markTouched(touched, action.mSource.mContainerName, action.mSource.mSlot);
        markTouched(touched, action.mDestination.mContainerName, action.mDestination.mSlot);
        return true;
    }

    bool removeItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched, bool dropped) {
        ItemStack *source = resolveSlot(inventory, context, action.mSource.mContainerName, action.mSource.mSlot);
        if (source == nullptr || source->isAir() || action.mCount <= 0 || action.mCount > source->mCount
            || !takesKeptData(context, source, action.mCount)) {
            return false;
        }

        if (action.mSource.mContainerName.mContainer == ContainerSlotType::FurnaceResult) {
            return false;
        }

        if (context.mAutoCraft && action.mType == ItemStackRequestActionType::Consume) {
            if (!isInventorySlot(action.mSource.mContainerName.mContainer))
                return false;
            if (context.mKeptIngredient != nullptr && source->mDefinition->getIdentifier() == context.mKeptIngredient)
                keepItemData(context, *source, action.mCount);
            context.mAutoCraftIngredients[{source->mDefinition->getIdentifier(), source->mDamage}] += action.mCount;
            if (context.mObserveCraft) {
                ItemStack ingredient = *source;
                ingredient.mCount = action.mCount;
                context.mCraftInputs.push_back(std::move(ingredient));
            }
        } else if (context.mCraftingActive && action.mType == ItemStackRequestActionType::Consume) {
            const int gridSlot = craftingSlotIndex(action.mSource.mContainerName.mContainer, action.mSource.mSlot,
                                                   context.mCraftingGridWidth);
            if (gridSlot < 0 || (size_t) gridSlot >= context.mCraftingRequired.size()
                || context.mCraftingConsumed[(size_t) gridSlot] + action.mCount
                           > context.mCraftingRequired[(size_t) gridSlot]) {
                return false;
            }
            context.mCraftingConsumed[(size_t) gridSlot] += action.mCount;
        }

        if (context.mEnchantActive && action.mType == ItemStackRequestActionType::Consume) {
            const ContainerSlotType container = action.mSource.mContainerName.mContainer;
            if (container == ContainerSlotType::EnchantingInput)
                context.mEnchantInputConsumed += action.mCount;
            else if (container == ContainerSlotType::EnchantingMaterial)
                context.mEnchantMaterialConsumed += action.mCount;
        }

        if (context.mAnvilActive && action.mType == ItemStackRequestActionType::Consume) {
            const ContainerSlotType container = action.mSource.mContainerName.mContainer;
            if (container == ContainerSlotType::AnvilInput)
                context.mAnvilInputConsumed += action.mCount;
            else if (container == ContainerSlotType::AnvilMaterial)
                context.mAnvilMaterialConsumed += action.mCount;
        }

        if (context.mCartographyActive && action.mType == ItemStackRequestActionType::Consume) {
            const ContainerSlotType container = action.mSource.mContainerName.mContainer;
            if (container == ContainerSlotType::CartographyInput)
                context.mCartographyInputConsumed += action.mCount;
            else if (container == ContainerSlotType::CartographyAdditional)
                context.mCartographyAdditionalConsumed += action.mCount;
        }

        if (action.mType == ItemStackRequestActionType::Consume) {
            const int index = PlayerInventory::grindstoneIndex(action.mSource.mContainerName.mContainer);
            if (index >= 0 || context.mGrindstoneActive) {
                if (!context.mGrindstoneActive || index < 0 || action.mCount != 1
                    || !context.mGrindstoneOwed[(size_t) index])
                    return false;
                context.mGrindstoneOwed[(size_t) index] = false;
            }
        }
        if (context.mGrindstoneActive && source == &context.mCreatedOutput && !dropped)
            return false;

        if (context.mSmithingActive && action.mType == ItemStackRequestActionType::Consume) {
            const int index = PlayerInventory::smithingIndex(action.mSource.mContainerName.mContainer);
            if (index < 0 || action.mCount != 1 || context.mSmithingConsumed[(size_t) index] != 0)
                return false;
            context.mSmithingConsumed[(size_t) index] = 1;
        }

        // a loom craft pays one banner and one dye per banner; the pattern item stays
        if (action.mType == ItemStackRequestActionType::Consume) {
            const int index = PlayerInventory::loomIndex(action.mSource.mContainerName.mContainer);
            if (index >= 0) {
                if (!context.mLoomActive || index == 2
                    || context.mLoomConsumed[(size_t) index] + action.mCount > context.mLoomRequired)
                    return false;
                context.mLoomConsumed[(size_t) index] += action.mCount;
            }
        }

        // a compound takes its formula's elements; a reduction takes the one input it broke down
        if (action.mType == ItemStackRequestActionType::Consume) {
            const ContainerSlotType container = action.mSource.mContainerName.mContainer;
            if (container == ContainerSlotType::CompoundCreatorInput) {
                const int32_t element = ChemistryRecipes::elementNumber(source->mDefinition->getIdentifier());
                if (!context.mChemistryActive || element <= 0
                    || context.mCompoundConsumed[element] + action.mCount > context.mCompoundRequired[element])
                    return false;
                context.mCompoundConsumed[element] += action.mCount;
            } else if (container == ContainerSlotType::MaterialReducerInput) {
                if (!context.mChemistryActive || context.mReducerConsumed + action.mCount > context.mReducerRequired)
                    return false;
                context.mReducerConsumed += action.mCount;
            }
        }

        if (context.mStonecutterActive && action.mType == ItemStackRequestActionType::Consume
            && action.mSource.mContainerName.mContainer == ContainerSlotType::StonecutterInput)
            context.mStonecutterInputConsumed += action.mCount;

        // the payment slot only empties to pay
        if (action.mSource.mContainerName.mContainer == ContainerSlotType::BeaconPayment
            && action.mType == ItemStackRequestActionType::Consume) {
            if (!BeaconBlockActor::isPaymentItem(source->mDefinition->getIdentifier()))
                return false;
            context.mBeaconConsumed += action.mCount;
        }

        if (context.mTradeActive && action.mType == ItemStackRequestActionType::Consume
            && !consumeTradeItem(context, action.mSource.mContainerName.mContainer, *source, action.mCount))
            return false;

        // one item entity holds one stack: a created output can be several
        if (dropped && action.mCount > PlayerInventory::getMaxStackSize(*source))
            return false;

        if (dropped && context.mDroppedItems != nullptr) {
            ItemStack drop = *source;
            drop.mCount = action.mCount;
            drop.mUsingNetId = false;
            drop.mNetId = 0;
            context.mDroppedItems->push_back(drop);
        }

        source->mCount -= action.mCount;
        if (source->mCount <= 0) {
            *source = ItemStack::air();
        }
        giveNextKeptData(context, source);

        inventory.assignNetId(*source);
        markTouched(touched, action.mSource.mContainerName, action.mSource.mSlot);
        return true;
    }

    bool createCreativeItem(RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCreativeItems == nullptr || !context.mCreativeMode || context.mEnchantActive || context.mAnvilActive) {
            return false;
        }

        for (const CreativeItemData &entry: *context.mCreativeItems) {
            if (entry.mNetId != action.mCreativeItemNetworkId) {
                continue;
            }

            // the list shows one item, the player picks from a full stack: a shift click shares it between slots
            context.mCreatedOutput = entry.mItem;
            context.mCreatedOutput.mCount = PlayerInventory::getMaxStackSize(entry.mItem);
            context.mCreatedOutputActive = true;
            context.mCreatedOutputCreative = true;
            return true;
        }

        return false;
    }
    bool isBoundArmor(PlayerInventory &inventory, RequestContext &context, const FullContainerName &name, int slot) {
        if (context.mCreativeMode || name.mContainer != ContainerSlotType::Armor)
            return false;

        const ItemStack *item = resolveSlot(inventory, context, name, slot);
        return item != nullptr && ItemEnchantments::getLevel(*item, EnchantmentIds::BINDING) > 0;
    }

    bool isPlayerContainer(ContainerSlotType container) {
        return container == ContainerSlotType::Hotbar || container == ContainerSlotType::Inventory
               || container == ContainerSlotType::HotbarAndInventory || container == ContainerSlotType::Armor
               || container == ContainerSlotType::Offhand || container == ContainerSlotType::Cursor;
    }

    bool isLocked(PlayerInventory &inventory, RequestContext &context, const FullContainerName &name, int slot) {
        const ItemStack *item = resolveSlot(inventory, context, name, slot);
        return item != nullptr && ItemProperties::getLockMode(*item) != ItemLockMode::None;
    }

    bool rejectedByLock(PlayerInventory &inventory, RequestContext &context, const FullContainerName &source,
                        int sourceSlot, const FullContainerName &destination) {
        const ItemStack *item = resolveSlot(inventory, context, source, sourceSlot);
        if (item == nullptr)
            return false;

        switch (ItemProperties::getLockMode(*item)) {
            case ItemLockMode::None:
                return false;
            case ItemLockMode::LockInSlot:
                return true;
            case ItemLockMode::LockInInventory:
                return !isPlayerContainer(destination.mContainer);
        }
        return true;
    }

    bool rejectedByOffhand(PlayerInventory &inventory, RequestContext &context, const FullContainerName &destination,
                           const FullContainerName &source, int sourceSlot) {
        if (destination.mContainer != ContainerSlotType::Offhand || context.mOffhandParity)
            return false;

        const ItemStack *item = resolveSlot(inventory, context, source, sourceSlot);
        return item != nullptr && !ItemProperties::allowsOffhand(*item);
    }

    bool isCraftInput(ContainerSlotType container) {
        return container == ContainerSlotType::CraftingInput || container == ContainerSlotType::EnchantingInput
               || container == ContainerSlotType::EnchantingMaterial || container == ContainerSlotType::AnvilInput
               || container == ContainerSlotType::AnvilMaterial || container == ContainerSlotType::CartographyInput
               || container == ContainerSlotType::CartographyAdditional
               || container == ContainerSlotType::StonecutterInput || PlayerInventory::smithingIndex(container) >= 0
               || PlayerInventory::grindstoneIndex(container) >= 0 || PlayerInventory::loomIndex(container) >= 0
               || container == ContainerSlotType::CompoundCreatorInput
               || container == ContainerSlotType::MaterialReducerInput;
    }

    // the result was made from what the input slots held: until it is paid, they only give to a consume, or
    // another item would pay for it and the real ingredients would stay
    bool rejectedByPendingCraft(const RequestContext &context, const ItemStackRequestAction &action) {
        if (!context.mCraftingActive && !context.mEnchantActive && !context.mAnvilActive && !context.mCartographyActive
            && !context.mStonecutterActive && !context.mSmithingActive && !context.mGrindstoneActive
            && !context.mLoomActive && !context.mChemistryActive)
            return false;

        switch (action.mType) {
            // the enchanting table puts its result back in the input slot
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
                return isCraftInput(action.mSource.mContainerName.mContainer)
                       || (isCraftInput(action.mDestination.mContainerName.mContainer)
                           && action.mSource.mContainerName.mContainer != ContainerSlotType::CreatedOutput);
            case ItemStackRequestActionType::Swap:
                return isCraftInput(action.mSource.mContainerName.mContainer)
                       || isCraftInput(action.mDestination.mContainerName.mContainer);
            case ItemStackRequestActionType::Drop:
            case ItemStackRequestActionType::Destroy:
                return isCraftInput(action.mSource.mContainerName.mContainer);
            default:
                return false;
        }
    }

    // the item itself goes with a consume from the payment slot, checked once the request ends
    bool payBeacon(RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mBeaconLevels <= 0 || context.mBeaconActive
            || !BeaconBlockActor::isEffectAvailable(action.mPrimaryEffect, context.mBeaconLevels))
            return false;

        context.mBeaconActive = true;
        context.mBeaconChoice.mPaid = true;
        context.mBeaconChoice.mPrimary = action.mPrimaryEffect;
        context.mBeaconChoice.mSecondary = action.mSecondaryEffect;
        return true;
    }
}
