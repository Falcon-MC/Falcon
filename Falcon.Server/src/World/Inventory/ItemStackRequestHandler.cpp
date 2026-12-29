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
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "World/Inventory/ItemStackRequestDetail.h"

using namespace ItemStackRequests;

namespace ItemStackRequests {


    ItemStack *findBundleOwner(PlayerInventory &inventory, RequestContext &context, int32_t bundleId,
                               ContainerSlotType &outContainer, int &outSlot) {
        if (context.mOpenContainer != nullptr) {
            for (size_t slot = 0; slot < context.mContainerSlots.size(); ++slot) {
                ItemStack &item = context.mContainerSlots[slot];
                if (!BundleInventory::isBundle(item) || BundleInventory::getBundleId(item) != bundleId) {
                    continue;
                }
                outContainer = ContainerSlotType::LevelEntity;
                outSlot = (int) slot - context.mOpenContainer->getEquipmentSlotCount();
                return &item;
            }
        }

        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot) {
            ItemStack *item = inventory.resolveSlot(ContainerSlotType::Inventory, slot);
            if (item == nullptr || !BundleInventory::isBundle(*item)) {
                continue;
            }
            if (BundleInventory::getBundleId(*item) != bundleId) {
                continue;
            }
            outContainer = ContainerSlotType::Inventory;
            outSlot = slot;
            return item;
        }

        ItemStack *cursor = inventory.resolveSlot(ContainerSlotType::Cursor, 0);
        if (cursor != nullptr && BundleInventory::isBundle(*cursor)
            && BundleInventory::getBundleId(*cursor) == bundleId) {
            outContainer = ContainerSlotType::Cursor;
            outSlot = 0;
            return cursor;
        }

        ItemStack *offhand = inventory.resolveSlot(ContainerSlotType::Offhand, 1);
        if (offhand != nullptr && BundleInventory::isBundle(*offhand)
            && BundleInventory::getBundleId(*offhand) == bundleId) {
            outContainer = ContainerSlotType::Offhand;
            outSlot = 1;
            return offhand;
        }

        return nullptr;
    }

    // two bundles under one id: which one a request means cannot be told
    bool isBundleIdShared(PlayerInventory &inventory, const RequestContext &context, int32_t bundleId) {
        int owners = 0;
        const auto count = [&owners, bundleId](const ItemStack *item) {
            if (item != nullptr && BundleInventory::isBundle(*item) && BundleInventory::getBundleId(*item) == bundleId)
                ++owners;
        };

        if (context.mOpenContainer != nullptr) {
            for (const ItemStack &item: context.mContainerSlots)
                count(&item);
        }
        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot)
            count(inventory.resolveSlot(ContainerSlotType::Inventory, slot));
        count(inventory.resolveSlot(ContainerSlotType::Cursor, 0));
        count(inventory.resolveSlot(ContainerSlotType::Offhand, 1));
        return owners > 1;
    }

    BundleView *resolveBundle(PlayerInventory &inventory, RequestContext &context, int32_t bundleId) {
        if (context.mCodecContext == nullptr) {
            return nullptr;
        }

        for (const std::unique_ptr<BundleView> &view: context.mBundles) {
            if (view->mId == bundleId) {
                return view.get();
            }
        }

        ContainerSlotType ownerContainer = ContainerSlotType::Unknown;
        int ownerSlot = 0;
        ItemStack *owner = findBundleOwner(inventory, context, bundleId, ownerContainer, ownerSlot);
        if (owner == nullptr || isBundleIdShared(inventory, context, bundleId)) {
            return nullptr;
        }

        std::unique_ptr<BundleView> view(new BundleView());
        view->mId = bundleId;
        view->mOwnerContainer = ownerContainer;
        view->mOwnerSlot = ownerSlot;
        view->mWeightLimit = BundleInventory::getWeightLimit(*owner);
        view->mContents = BundleInventory::readContents(*owner, *context.mCodecContext);
        context.mBundles.push_back(std::move(view));
        return context.mBundles.back().get();
    }

    ItemStack *resolveSlot(PlayerInventory &inventory, RequestContext &context, const FullContainerName &name,
                           int slot) {
        const ContainerSlotType container = name.mContainer;
        if (container == ContainerSlotType::DynamicContainer) {
            if (!name.mHasDynamicId || slot < 0 || slot >= BundleInventory::SIZE) {
                return nullptr;
            }
            BundleView *view = resolveBundle(inventory, context, name.mDynamicId);
            if (view == nullptr) {
                return nullptr;
            }
            return &view->mContents[(size_t) slot];
        }
        if (PlayerInventory::grindstoneIndex(container) >= 0 && !context.mGrindstoneOpen)
            return nullptr;
        if (PlayerInventory::loomIndex(container) >= 0 && !context.mLoomOpen)
            return nullptr;
        if (container == ContainerSlotType::GrindstoneResult)
            return context.mGrindstoneActive && slot == 50 ? &context.mCreatedOutput : nullptr;
        if (PlayerInventory::smithingIndex(container) >= 0 && context.mSmithingRecipes == nullptr)
            return nullptr;
        if (container == ContainerSlotType::SmithingTableResult)
            return context.mSmithingActive && slot == 50 ? &context.mCreatedOutput : nullptr;
        // the client calls the created output slot 0 or 50: both map to the per-request virtual slot
        if (container == ContainerSlotType::CreatedOutput) {
            if (slot != 0 && slot != 50)
                return nullptr;
            if (context.mCreatedOutput.isAir() && !context.mChemistryOutputs.empty()) {
                context.mCreatedOutput = std::move(context.mChemistryOutputs.front());
                context.mChemistryOutputs.erase(context.mChemistryOutputs.begin());
            }
            return &context.mCreatedOutput;
        }
        if (container == ContainerSlotType::CompoundCreatorInput
            && context.mChemistryTable != ContainerType::CompoundCreator)
            return nullptr;
        if ((container == ContainerSlotType::MaterialReducerInput
             || container == ContainerSlotType::MaterialReducerOutput)
            && context.mChemistryTable != ContainerType::MaterialReducer)
            return nullptr;
        if (container == ContainerSlotType::LabTableInput) {
            if (context.mChemistryTable != ContainerType::LabTable || context.mOpenContainer == nullptr || slot < 0
                || (size_t) slot >= context.mContainerSlots.size())
                return nullptr;
            return &context.mContainerSlots[(size_t) slot];
        }
        if (container == ContainerSlotType::LevelEntity || container == ContainerSlotType::HorseEquip
            || container == ContainerSlotType::Barrel || container == ContainerSlotType::ShulkerBox
            || container == ContainerSlotType::CrafterBlockContainer
            || container == ContainerSlotType::VirtualContainer) {
            const int index = context.mOpenContainer == nullptr
                                      ? -1 : context.mOpenContainer->getNetworkSlotIndex(container, slot);
            return index >= 0 && (size_t) index < context.mContainerSlots.size()
                           ? &context.mContainerSlots[(size_t) index] : nullptr;
        }
        if (container == ContainerSlotType::CraftingInput && slot >= PlayerInventory::CRAFTING_TABLE_NETWORK_SLOT_FIRST
            && slot < PlayerInventory::CRAFTING_TABLE_NETWORK_SLOT_FIRST + PlayerInventory::CRAFTING_TABLE_SIZE
            && !context.mCraftingTableOpen) {
            return nullptr;
        }
        if ((container == ContainerSlotType::AnvilInput || container == ContainerSlotType::AnvilMaterial)
            && !context.mAnvilOpen) {
            return nullptr;
        }
        if ((container == ContainerSlotType::CartographyInput || container == ContainerSlotType::CartographyAdditional)
            && context.mCartographyMaps == nullptr) {
            return nullptr;
        }
        if (isTradeSlot(container) && context.mTradeOffers == nullptr) {
            return nullptr;
        }
        if (container == ContainerSlotType::StonecutterInput && context.mStonecutterRecipes == nullptr) {
            return nullptr;
        }
        if (container == ContainerSlotType::BeaconPayment && context.mBeaconLevels < 0) {
            return nullptr;
        }
        if (container == ContainerSlotType::FurnaceIngredient || container == ContainerSlotType::BlastFurnaceIngredient
            || container == ContainerSlotType::SmokerIngredient || container == ContainerSlotType::FurnaceFuel
            || container == ContainerSlotType::FurnaceResult) {
            if (!context.mFurnaceOpen) {
                return nullptr;
            }
            return inventory.resolveSlot(container, slot);
        }
        return inventory.resolveSlot(container, slot);
    }

    int craftingSlotIndex(ContainerSlotType container, int slot, int gridWidth) {
        if (container != ContainerSlotType::CraftingInput) {
            return -1;
        }
        if (gridWidth == 2 && slot >= PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST
            && slot < PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST + PlayerInventory::CRAFTING_SIZE) {
            return slot - PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST;
        }
        if (gridWidth == 3 && slot >= PlayerInventory::CRAFTING_TABLE_NETWORK_SLOT_FIRST
            && slot < PlayerInventory::CRAFTING_TABLE_NETWORK_SLOT_FIRST + PlayerInventory::CRAFTING_TABLE_SIZE) {
            return slot - PlayerInventory::CRAFTING_TABLE_NETWORK_SLOT_FIRST;
        }
        return -1;
    }

    bool sameContainerName(const FullContainerName &left, const FullContainerName &right) {
        if (left.mContainer != right.mContainer) {
            return false;
        }
        if (left.mContainer != ContainerSlotType::DynamicContainer) {
            return true;
        }
        return left.mHasDynamicId == right.mHasDynamicId && left.mDynamicId == right.mDynamicId;
    }

    void markTouched(std::vector<TouchedSlot> &touched, const FullContainerName &name, int slot) {
        for (const TouchedSlot &entry: touched) {
            if (sameContainerName(entry.mContainerName, name) && entry.mSlot == slot) {
                return;
            }
        }

        TouchedSlot entry;
        entry.mContainerName = name;
        entry.mSlot = slot;
        touched.push_back(entry);
    }

    ItemStackResponseSlot describeSlot(int slot, const ItemStack &item) {
        ItemStackResponseSlot response;
        response.mSlot = slot;
        response.mHotbarSlot = slot;
        response.mCount = item.isAir() ? 0 : item.mCount;
        response.mStackNetworkId = item.mUsingNetId ? item.mNetId : 0;
        response.mDurabilityCorrection = item.isAir() ? 0 : item.mDamage;
        return response;
    }

    void appendResponseSlot(std::vector<ItemStackResponseContainer> &containers, const FullContainerName &container,
                            int slot, const ItemStack &item) {
        for (ItemStackResponseContainer &existing: containers) {
            if (!sameContainerName(existing.mContainerName, container)) {
                continue;
            }

            for (ItemStackResponseSlot &existingSlot: existing.mItems) {
                if (existingSlot.mSlot == slot) {
                    existingSlot = describeSlot(slot, item);
                    return;
                }
            }

            existing.mItems.push_back(describeSlot(slot, item));
            return;
        }

        ItemStackResponseContainer created;
        created.mContainerName = container;
        created.mItems.push_back(describeSlot(slot, item));
        containers.push_back(created);
    }

    bool acceptsBundleWeight(RequestContext &context, const BundleView &view, const std::vector<ItemStack> &projected) {
        return BundleInventory::getTotalWeight(projected, *context.mCodecContext) <= view.mWeightLimit;
    }

    bool checkBundleCapacity(PlayerInventory &inventory, RequestContext &context, const FullContainerName &destination,
                             int slot, const ItemStack &source, int count) {
        if (destination.mContainer != ContainerSlotType::DynamicContainer) {
            return true;
        }
        if (context.mCodecContext == nullptr || slot < 0 || slot >= BundleInventory::SIZE) {
            return false;
        }

        BundleView *view = resolveBundle(inventory, context, destination.mDynamicId);
        if (view == nullptr) {
            return false;
        }

        if (BundleInventory::isBundle(source) && BundleInventory::getBundleId(source) == destination.mDynamicId) {
            return false;
        }

        if (!BundleInventory::accepts(source)) {
            return false;
        }

        std::vector<ItemStack> projected = view->mContents;
        ItemStack &target = projected[(size_t) slot];
        if (target.isAir()) {
            target = source;
            target.mCount = count;
        } else {
            target.mCount += count;
        }

        return acceptsBundleWeight(context, *view, projected);
    }

    bool checkBundleSwap(PlayerInventory &inventory, RequestContext &context, const FullContainerName &destination,
                         int slot, const ItemStack &incoming) {
        if (destination.mContainer != ContainerSlotType::DynamicContainer) {
            return true;
        }
        if (context.mCodecContext == nullptr || slot < 0 || slot >= BundleInventory::SIZE) {
            return false;
        }

        BundleView *view = resolveBundle(inventory, context, destination.mDynamicId);
        if (view == nullptr) {
            return false;
        }

        if (BundleInventory::isBundle(incoming) && BundleInventory::getBundleId(incoming) == destination.mDynamicId) {
            return false;
        }

        if (!BundleInventory::accepts(incoming)) {
            return false;
        }

        std::vector<ItemStack> projected = view->mContents;
        projected[(size_t) slot] = incoming;
        return acceptsBundleWeight(context, *view, projected);
    }

    bool matchesSmithingIngredient(const ItemStack &item, const RecipeIngredientEntry &ingredient);

    bool acceptsInSmithingSlot(const RequestContext &context, ContainerSlotType container, const ItemStack &item) {
        const int index = PlayerInventory::smithingIndex(container);
        if (index < 0 || item.isAir())
            return true;
        if (context.mSmithingRecipes == nullptr)
            return false;
        for (bool trim: {false, true}) {
            const auto &recipes = trim ? context.mSmithingRecipes->mSmithingTrimRecipes
                                       : context.mSmithingRecipes->mSmithingTransformRecipes;
            for (const auto &recipe: recipes) {
                const auto &ingredient = index == 0 ? recipe.mInput
                                                    : (index == 1 ? recipe.mAddition : recipe.mTemplate);
                if (matchesSmithingIngredient(item, ingredient))
                    return true;
            }
        }
        return false;
    }

    const char *const ENCHANTING_MATERIAL = "minecraft:lapis_lazuli";

    bool isEnchantingMaterial(const ItemStack &item) {
        return !item.isAir() && item.mDefinition->getIdentifier() == ENCHANTING_MATERIAL;
    }

    bool acceptsInOpenContainer(const RequestContext &context, const ItemStack *slot, const ItemStack &item,
                                int count) {
        if (context.mOpenContainer == nullptr || context.mContainerSlots.empty() || item.isAir())
            return true;

        const ItemStack *first = context.mContainerSlots.data();
        const ItemStack *last = first + context.mContainerSlots.size();
        if (slot < first || slot >= last)
            return true;

        const int index = (int) (slot - first);
        if (context.mOpenContainer->isSlotDisabled(index))
            return false;
        if (count < 0 || count == item.mCount)
            return context.mOpenContainer->canHoldInSlot(index, item);
        ItemStack placed = item;
        placed.mCount = count;
        return context.mOpenContainer->canHoldInSlot(index, placed);
    }
}

namespace {

    bool applyAction(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched) {
        if (context.mAutoCraft) {
            if (!handleAutoCraftAction(context, action))
                return false;
            if (action.mType == ItemStackRequestActionType::CraftResultsDeprecated
                || action.mType == ItemStackRequestActionType::Create)
                return true;
        }

        if (context.mGrindstoneActive) {
            switch (action.mType) {
                case ItemStackRequestActionType::Take:
                case ItemStackRequestActionType::Place:
                case ItemStackRequestActionType::Consume:
                case ItemStackRequestActionType::Drop:
                case ItemStackRequestActionType::Create:
                case ItemStackRequestActionType::CraftResultsDeprecated:
                    break;
                default:
                    return false;
            }
        }

        if (rejectedByPendingCraft(context, action))
            return false;

        switch (action.mType) {
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
                if (rejectedByOffhand(inventory, context, action.mDestination.mContainerName,
                                      action.mSource.mContainerName, action.mSource.mSlot))
                    return false;
                break;

            case ItemStackRequestActionType::Swap:
                if (rejectedByOffhand(inventory, context, action.mDestination.mContainerName,
                                      action.mSource.mContainerName, action.mSource.mSlot)
                    || rejectedByOffhand(inventory, context, action.mSource.mContainerName,
                                         action.mDestination.mContainerName, action.mDestination.mSlot))
                    return false;
                break;

            default:
                break;
        }

        switch (action.mType) {
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
            case ItemStackRequestActionType::Drop:
            case ItemStackRequestActionType::Destroy:
                if (isBoundArmor(inventory, context, action.mSource.mContainerName, action.mSource.mSlot))
                    return false;
                break;

            case ItemStackRequestActionType::Swap:
                if (isBoundArmor(inventory, context, action.mSource.mContainerName, action.mSource.mSlot)
                    || isBoundArmor(inventory, context, action.mDestination.mContainerName, action.mDestination.mSlot))
                    return false;
                break;

            default:
                break;
        }

        switch (action.mType) {
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
                if (rejectedByLock(inventory, context, action.mSource.mContainerName, action.mSource.mSlot,
                                   action.mDestination.mContainerName))
                    return false;
                break;

            case ItemStackRequestActionType::Swap:
                if (rejectedByLock(inventory, context, action.mSource.mContainerName, action.mSource.mSlot,
                                   action.mDestination.mContainerName)
                    || rejectedByLock(inventory, context, action.mDestination.mContainerName, action.mDestination.mSlot,
                                      action.mSource.mContainerName))
                    return false;
                break;

            case ItemStackRequestActionType::Drop:
            case ItemStackRequestActionType::Destroy:
            case ItemStackRequestActionType::Consume:
                if (isLocked(inventory, context, action.mSource.mContainerName, action.mSource.mSlot))
                    return false;
                break;

            default:
                break;
        }

        switch (action.mType) {
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
                return moveItems(inventory, context, action, touched);

            case ItemStackRequestActionType::Swap:
                return swapItems(inventory, context, action, touched);

            case ItemStackRequestActionType::Drop:
                return removeItems(inventory, context, action, touched, true);

            case ItemStackRequestActionType::Destroy:
            case ItemStackRequestActionType::Consume:
                return removeItems(inventory, context, action, touched);

            case ItemStackRequestActionType::CraftCreative:
                return createCreativeItem(context, action);

            case ItemStackRequestActionType::CraftRecipe:
            case ItemStackRequestActionType::CraftRecipeAuto:
                if (context.mTradeOffers != nullptr)
                    return craftTrade(context, action);
                if (context.mCartographyMaps != nullptr)
                    return craftCartography(inventory, context, action);
                if (context.mSmithingRecipes != nullptr)
                    return craftSmithing(inventory, context, action);
                if (context.mStonecutterRecipes != nullptr)
                    return craftStonecutter(inventory, context, action);
                return craftRecipe(inventory, context, action, touched);

            case ItemStackRequestActionType::CraftRepairAndDisenchant:
                return craftGrindstone(inventory, context, action);

            case ItemStackRequestActionType::CraftLoom:
                return craftLoom(inventory, context, action);

            case ItemStackRequestActionType::CraftRecipeOptional:
                if (context.mCartographyMaps != nullptr)
                    return craftCartography(inventory, context, action);
                return craftAnvil(inventory, context, action);

            case ItemStackRequestActionType::CraftResultsDeprecated:
                return craftChemistry(inventory, context, action);

            case ItemStackRequestActionType::LabTableCombine:
                return combineLabTable(context, touched);

            case ItemStackRequestActionType::Create:
            case ItemStackRequestActionType::CraftNonImplemented:
            case ItemStackRequestActionType::MineBlock:
                return true;

            case ItemStackRequestActionType::BeaconPayment:
                return payBeacon(context, action);

            default:
                LOG_WARN(LogAreaID::Server, "Unhandled item stack request action %d",
                         itemStackRequestActionTypeToId(action.mType));
                return false;
        }
    }

    bool prepareRequest(PlayerInventory &working, RequestContext &context, const ItemStackRequest &request,
                        std::vector<TouchedSlot> &touched) {
        for (const ItemStackRequestAction &action: request.mActions) {
            if (!applyAction(working, context, action, touched))
                return false;
        }

        // a craft must consume exactly the matched recipe's ingredients and take the whole output;
        // a leftover means a forged or desynced request
        if (context.mCraftingActive) {
            if (context.mCraftingRequired.size() != context.mCraftingConsumed.size())
                return false;
            for (size_t slot = 0; slot < context.mCraftingRequired.size(); ++slot) {
                if (context.mCraftingRequired[slot] != context.mCraftingConsumed[slot])
                    return false;
            }
        }

        if (context.mEnchantActive
            && (context.mEnchantInputConsumed != 1
                || context.mEnchantMaterialConsumed < context.mEnchantMaterialRequired)) {
            return false;
        }

        if (context.mAnvilActive
            && (context.mAnvilInputConsumed != context.mAnvilInputRequired
                || context.mAnvilMaterialConsumed != context.mAnvilMaterialRequired)) {
            return false;
        }

        if (context.mCartographyActive
            && (context.mCartographyInputConsumed != context.mCartographyInputRequired
                || context.mCartographyAdditionalConsumed != context.mCartographyAdditionalRequired)) {
            return false;
        }

        if (context.mStonecutterActive && context.mStonecutterInputConsumed != context.mStonecutterInputRequired)
            return false;

        if (context.mSmithingActive && !std::all_of(context.mSmithingConsumed.begin(), context.mSmithingConsumed.end(),
                                                     [](int count) { return count == 1; })) {
            return false;
        }

        if (context.mLoomActive
            && (context.mLoomConsumed[0] != context.mLoomRequired || context.mLoomConsumed[1] != context.mLoomRequired
                || context.mLoomConsumed[2] != 0)) {
            return false;
        }

        if (context.mGrindstoneActive
            && std::any_of(context.mGrindstoneOwed.begin(), context.mGrindstoneOwed.end(), [](bool owed) { return owed; })) {
            return false;
        }

        if (context.mChemistryActive
            && (context.mCompoundConsumed != context.mCompoundRequired
                || context.mReducerConsumed != context.mReducerRequired || !context.mChemistryOutputs.empty())) {
            return false;
        }

        // one item pays: none, or one taken without a payment, means a forged request
        if (context.mBeaconActive ? context.mBeaconConsumed != 1 : context.mBeaconConsumed != 0)
            return false;

        if (context.mTradeActive && context.mTradeConsumed != context.mTradeRequired)
            return false;

        // the rest of a creative stack is thrown away: the player may take a part of it only
        const bool craftLeft = !context.mCreatedOutput.isAir() && !context.mCreatedOutputCreative;
        if (context.mCreatedOutputActive && (craftLeft
            || std::any_of(context.mAutoCraftAdditionalOutputs.begin(), context.mAutoCraftAdditionalOutputs.end(),
                           [](const ItemStack &item) { return !item.isAir(); }))) {
            return false;
        }

        for (const std::unique_ptr<BundleView> &view: context.mBundles) {
            ItemStack *owner = findBundleOwner(working, context, view->mId, view->mOwnerContainer, view->mOwnerSlot);
            if (owner == nullptr || isBundleIdShared(working, context, view->mId))
                return false;

            FullContainerName ownerName;
            ownerName.mContainer = view->mOwnerContainer;
            BundleInventory::writeContents(*owner, view->mContents);
            markTouched(touched, ownerName, view->mOwnerSlot);
        }
        return true;
    }
}

ItemStackResponseEntry ItemStackRequestHandler::execute(ItemStackRequestContext &inputs,
                                                        const ItemStackRequest &request) {
    PlayerInventory &inventory = *inputs.mInventory;
    const std::vector<CreativeItemData> &creativeItems = *inputs.mCreativeItems;
    const std::vector<ItemStack> &recipeOutputs = *inputs.mRecipeOutputs;
    const std::vector<uint32_t> &recipeSourceIndices = *inputs.mRecipeSourceIndices;
    const bool craftingTableOpen = inputs.mCraftingTableOpen;
    const bool furnaceOpen = inputs.mFurnaceOpen;
    Container *openContainer = inputs.mOpenContainer;
    std::vector<ItemStack> *outDroppedItems = inputs.mOutDroppedItems;
    const PacketCodecContext *codecContext = inputs.mCodecContext;
    std::vector<BundleSyncData> *outBundles = inputs.mOutBundles;
    const int32_t playerXpLevel = inputs.mPlayerXpLevel;
    const bool creativeMode = inputs.mCreativeMode;
    int32_t *outEnchantLevelsConsumed = inputs.mOutEnchantLevelsConsumed;
    const bool anvilOpen = inputs.mAnvilOpen;
    int32_t *outAnvilLevelsConsumed = inputs.mOutAnvilLevelsConsumed;
    bool *outAnvilUsed = inputs.mOutAnvilUsed;
    const CartographyRecipes::Maps *cartographyMaps = inputs.mCartographyMaps;
    CartographyLock *outCartographyLock = inputs.mOutCartographyLock;
    const std::unordered_map<int32_t, uint32_t> *stonecutterRecipes = inputs.mStonecutterRecipes;
    ItemStack *outCraftedRecipeItem = inputs.mOutCraftedRecipeItem;
    const MerchantOffers *tradeOffers = inputs.mTradeOffers;
    TradeCraft *outTrade = inputs.mOutTrade;
    const CraftingDataPacket *smithingRecipes = inputs.mSmithingRecipes;
    const int32_t clientProtocol = inputs.mClientProtocol;
    const bool grindstoneOpen = inputs.mGrindstoneOpen;
    int32_t *outGrindstoneXpCost = inputs.mOutGrindstoneXpCost;
    const int32_t beaconLevels = inputs.mBeaconLevels;
    BeaconChoice *outBeacon = inputs.mOutBeacon;
    const bool loomOpen = inputs.mLoomOpen;
    const CartographyRecipes::Maps *craftingMaps = inputs.mCraftingMaps;
    CartographyExpansion *outCartographyExpansion = inputs.mOutCartographyExpansion;
    ServerPlayer *eventPlayer = inputs.mEventPlayer;
    EventBus *eventBus = inputs.mEventBus;
    const ContainerType chemistryTable = inputs.mChemistryTable;
    LabTableCombine *outLabTableCombine = inputs.mOutLabTableCombine;
    const bool offhandParity = inputs.mOffhandParity;

    ItemStackResponseEntry entry;
    entry.mRequestId = request.mRequestId;
    entry.mResult = RESULT_OK;

    std::vector<TouchedSlot> touched;
    std::vector<ItemStack> localDroppedItems;

    // moving stacks between player slots never reads or commits the open window
    const auto withinInventory = [](const ItemStackRequestAction &action) {
        return (action.mType == ItemStackRequestActionType::Take || action.mType == ItemStackRequestActionType::Place
                || action.mType == ItemStackRequestActionType::Swap)
               && isInventorySlot(action.mSource.mContainerName.mContainer)
               && isInventorySlot(action.mDestination.mContainerName.mContainer);
    };

    // a single player-slot transfer validates before writing and has no later checks or events that can reject it
    std::optional<PlayerInventory> snapshot;
    if (request.mActions.size() != 1 || !withinInventory(request.mActions.front()))
        snapshot.emplace(inventory);
    PlayerInventory &working = snapshot ? *snapshot : inventory;
    std::optional<std::pair<ItemStack, ItemStack>> directBefore;
    if (!snapshot && inventory.tracksInventoryChanges()) {
        const auto &action = request.mActions.front();
        directBefore.emplace(inventory.getItem(action.mSource.mSlot), inventory.getItem(action.mDestination.mSlot));
    }

    const auto makeContext = [&] {
        RequestContext context;
        context.mCreativeItems = &creativeItems;
        context.mRecipeOutputs = &recipeOutputs;
        context.mRecipeSourceIndices = &recipeSourceIndices;
        context.mCreatedOutput = ItemStack::air();
        context.mDroppedItems = &localDroppedItems;
        context.mCraftingTableOpen = craftingTableOpen;
        context.mFurnaceOpen = furnaceOpen;
        context.mOpenContainer = openContainer;
        context.mCodecContext = codecContext;
        context.mPlayerXpLevel = playerXpLevel;
        context.mCreativeMode = creativeMode;
        context.mRequest = &request;
        context.mAnvilOpen = anvilOpen;
        context.mGrindstoneOpen = grindstoneOpen;
        context.mLoomOpen = loomOpen;
        context.mCartographyMaps = cartographyMaps;
        context.mCraftingMaps = craftingMaps;
        context.mStonecutterRecipes = stonecutterRecipes;
        context.mSmithingRecipes = smithingRecipes;
        context.mClientProtocol = clientProtocol;
        context.mOffhandParity = offhandParity;
        context.mTradeOffers = tradeOffers;
        context.mBeaconLevels = beaconLevels;
        context.mChemistryTable = chemistryTable;
        context.mObserveCraft = eventPlayer != nullptr && eventBus != nullptr
                                && eventBus->before().mCraftItem.hasSubscribers();
        context.mObserveEnchant = eventPlayer != nullptr && eventBus != nullptr
                                  && eventBus->before().mItemEnchant.hasSubscribers();
        context.mObserveAnvil = eventPlayer != nullptr && eventBus != nullptr && inputs.mAnvilLevel != nullptr
                                && eventBus->before().mAnvilUse.hasSubscribers();

        if (openContainer != nullptr && !std::all_of(request.mActions.begin(), request.mActions.end(), withinInventory)) {
            const int containerSize = openContainer->getContainerSize();
            context.mContainerSlots.reserve((size_t) containerSize);
            for (int slot = 0; slot < containerSize; ++slot)
                context.mContainerSlots.push_back(openContainer->getContainerItem(slot));
        }
        return context;
    };
    RequestContext context = makeContext();

    if (!prepareRequest(working, context, request, touched)) {
        entry.mResult = RESULT_ERROR;
        return entry;
    }

    bool enchantResultChanged = false;
    const bool notifyCraft = context.mObserveCraft && context.mCraftingActive;
    const bool notifyEnchant = context.mObserveEnchant && context.mEnchantActive;
    const bool notifyAnvil = context.mObserveAnvil && context.mAnvilActive;
    if (notifyCraft || notifyEnchant || notifyAnvil) {
        const PlayerInventory original = inventory;
        const uint64_t containerRevision = openContainer == nullptr ? 0 : openContainer->getRevision();
        const int32_t gameType = eventPlayer->getGameType();
        const bool wasDead = eventPlayer->isDead();
        const auto canCommit = [&] {
            return Actor::exists(eventPlayer) && (!inputs.mCanCommitAfterEvent || inputs.mCanCommitAfterEvent())
                   && eventPlayer->getGameType() == gameType && eventPlayer->isDead() == wasDead
                   && inventory.matchesSnapshot(original)
                   && (openContainer == nullptr || openContainer->getRevision() == containerRevision);
        };

        if (notifyCraft) {
            ItemStack output = context.mCraftedRecipeOutput;
            output.mCount *= context.mCraftRepetitions;
            const auto *recipe = context.mCraftingMatch.mRecipe;
            CraftItemBeforeEvent event(*eventPlayer, output, context.mCraftRepetitions, context.mCraftRecipeId,
                                       context.mCraftInputs, context.mCraftingGridWidth,
                                       recipe != nullptr ? recipe->mWidth : 0, context.mCraftSlots);
            eventBus->before().mCraftItem.emit(event);
            if (!canCommit() || event.isCancelled()) {
                entry.mResult = RESULT_ERROR;
                return entry;
            }
        }

        if (notifyEnchant) {
            ItemStack result = context.mEnchantOutput;
            ItemEnchantBeforeEvent event(*eventPlayer, context.mEnchantInput, result, context.mEnchantCost,
                                         context.mEnchantRequiredLevel);
            eventBus->before().mItemEnchant.emit(event);
            if (!canCommit() || event.isCancelled() || result.isAir() || result.mCount != 1
                || (!creativeMode && eventPlayer->getExperience().getXpLevel()
                                     < std::max(context.mEnchantRequiredLevel, context.mEnchantLevelsConsumed))) {
                entry.mResult = RESULT_ERROR;
                return entry;
            }

            enchantResultChanged = result != context.mEnchantOutput;
            if (enchantResultChanged) {
                // the new stack must pass the same slot and capacity checks as the predicted one
                result.mNetId = 0;
                result.mUsingNetId = false;
                working = original;
                context = makeContext();
                context.mEnchantReplacement = &result;
                touched.clear();
                localDroppedItems.clear();
                const bool valid = prepareRequest(working, context, request, touched);
                context.mEnchantReplacement = nullptr;
                if (!valid) {
                    entry.mResult = RESULT_ERROR;
                    return entry;
                }
            }
        }

        if (notifyAnvil) {
            AnvilUseBeforeEvent event(*eventPlayer, *inputs.mAnvilLevel, inputs.mAnvilPosition,
                                      context.mAnvilLevelsConsumed);
            eventBus->before().mAnvilUse.emit(event);
            if (!canCommit() || event.mLevelCost < 0
                || (!creativeMode && event.mLevelCost > eventPlayer->getExperience().getXpLevel())) {
                entry.mResult = RESULT_ERROR;
                return entry;
            }
            context.mAnvilLevelsConsumed = creativeMode ? 0 : event.mLevelCost;
        }
    }

    if (outBundles != nullptr) {
        for (const auto &view: context.mBundles) {
            BundleSyncData data;
            data.mBundleId = view->mId;
            data.mOwnerContainer = view->mOwnerContainer;
            data.mOwnerSlot = view->mOwnerSlot;
            data.mContents = view->mContents;
            outBundles->push_back(std::move(data));
        }
    }

    if (openContainer != nullptr) {
        for (size_t slot = 0; slot < context.mContainerSlots.size(); ++slot)
            openContainer->setContainerItem((int) slot, context.mContainerSlots[slot]);
    }

    if (snapshot) {
        inventory.commitItemChanges(std::move(*snapshot));
    } else if (directBefore.has_value()) {
        const auto &action = request.mActions.front();
        inventory.recordInventorySlotChange(action.mSource.mSlot, directBefore->first);
        inventory.recordInventorySlotChange(action.mDestination.mSlot, directBefore->second);
    }
    if (context.mEnchantActive)
        EnchantmentHelper::discardOptions({context.mEnchantOptionId});
    if (outDroppedItems != nullptr) {
        outDroppedItems->insert(outDroppedItems->end(), localDroppedItems.begin(), localDroppedItems.end());
    }

    if (inputs.mOutEnchantResultChanged != nullptr)
        *inputs.mOutEnchantResultChanged = enchantResultChanged;

    if (outEnchantLevelsConsumed != nullptr)
        *outEnchantLevelsConsumed = context.mEnchantLevelsConsumed;

    if (outAnvilLevelsConsumed != nullptr)
        *outAnvilLevelsConsumed = context.mAnvilLevelsConsumed;

    if (outAnvilUsed != nullptr)
        *outAnvilUsed = context.mAnvilActive;

    if (outGrindstoneXpCost != nullptr && context.mGrindstoneActive)
        *outGrindstoneXpCost = context.mGrindstoneXpCost;

    if (context.mCraftedRecipe) {
        if (outCraftedRecipeItem != nullptr)
            *outCraftedRecipeItem = context.mCraftedRecipeOutput;
        if (inputs.mOutCraftGridWidth != nullptr)
            *inputs.mOutCraftGridWidth = context.mCraftingGridWidth;
        if (inputs.mOutResultKeepsData != nullptr)
            *inputs.mOutResultKeepsData = context.mResultKeepsData;
    }

    if (outCartographyLock != nullptr)
        *outCartographyLock = context.mCartographyLock;

    if (outCartographyExpansion != nullptr)
        *outCartographyExpansion = context.mCartographyExpansion;

    if (outTrade != nullptr && context.mTradeActive)
        *outTrade = context.mTrade;

    if (outBeacon != nullptr)
        *outBeacon = context.mBeaconChoice;

    if (outLabTableCombine != nullptr)
        *outLabTableCombine = context.mLabTableCombine;

    for (const TouchedSlot &slot: touched) {
        if (slot.mContainerName.mContainer == ContainerSlotType::CreatedOutput
            || slot.mContainerName.mContainer == ContainerSlotType::SmithingTableResult
            || slot.mContainerName.mContainer == ContainerSlotType::GrindstoneResult) {
            continue;
        }

        if (slot.mContainerName.mContainer == ContainerSlotType::DynamicContainer) {
            const BundleView *view = nullptr;
            for (const std::unique_ptr<BundleView> &candidate: context.mBundles) {
                if (candidate->mId == slot.mContainerName.mDynamicId) {
                    view = candidate.get();
                    break;
                }
            }

            if (view == nullptr || slot.mSlot < 0 || slot.mSlot >= BundleInventory::SIZE) {
                continue;
            }

            appendResponseSlot(entry.mContainers, slot.mContainerName, slot.mSlot,
                               view->mContents[(size_t) slot.mSlot]);
            continue;
        }

        if (slot.mContainerName.mContainer == ContainerSlotType::LevelEntity
            || slot.mContainerName.mContainer == ContainerSlotType::HorseEquip
            || slot.mContainerName.mContainer == ContainerSlotType::Barrel
            || slot.mContainerName.mContainer == ContainerSlotType::ShulkerBox
            || slot.mContainerName.mContainer == ContainerSlotType::CrafterBlockContainer
            || slot.mContainerName.mContainer == ContainerSlotType::LabTableInput
            || slot.mContainerName.mContainer == ContainerSlotType::VirtualContainer) {
            const int index = openContainer == nullptr
                                      ? -1 : openContainer->getNetworkSlotIndex(slot.mContainerName.mContainer, slot.mSlot);
            if (index < 0 || (size_t) index >= context.mContainerSlots.size())
                continue;

            appendResponseSlot(entry.mContainers, slot.mContainerName, slot.mSlot,
                               context.mContainerSlots[(size_t) index]);
            continue;
        }

        const ItemStack *item = inventory.resolveSlot(slot.mContainerName.mContainer, slot.mSlot);
        if (item == nullptr) {
            continue;
        }

        appendResponseSlot(entry.mContainers, slot.mContainerName, slot.mSlot, *item);
    }

    return entry;
}
