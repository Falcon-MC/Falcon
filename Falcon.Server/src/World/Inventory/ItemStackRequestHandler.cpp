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

namespace {

    using ItemCounts = std::map<std::pair<std::string, int32_t>, int32_t>;

    bool isTradeSlot(ContainerSlotType container) {
        return container == ContainerSlotType::Trade2Ingredient1 || container == ContainerSlotType::Trade2Ingredient2
               || container == ContainerSlotType::TradeIngredient1 || container == ContainerSlotType::TradeIngredient2;
    }

    bool isInventorySlot(ContainerSlotType container) {
        return container == ContainerSlotType::Inventory || container == ContainerSlotType::Hotbar
               || container == ContainerSlotType::HotbarAndInventory;
    }

    struct TouchedSlot {
        FullContainerName mContainerName;
        int mSlot = 0;
    };

    struct BundleView {
        int32_t mId = 0;
        ContainerSlotType mOwnerContainer = ContainerSlotType::Unknown;
        int mOwnerSlot = 0;
        int mWeightLimit = 0;
        std::vector<ItemStack> mContents;
    };

    struct RequestContext {
        const std::vector<CreativeItemData> *mCreativeItems = nullptr;
        const std::vector<ItemStack> *mRecipeOutputs = nullptr;
        const std::vector<uint32_t> *mRecipeSourceIndices = nullptr;
        ItemStack mCreatedOutput;
        std::vector<ItemStack> *mDroppedItems = nullptr;
        bool mCraftingTableOpen = false;
        bool mFurnaceOpen = false;
        Container *mOpenContainer = nullptr;
        std::vector<ItemStack> mContainerSlots;
        CraftingRecipeMatch mCraftingMatch;
        std::vector<int32_t> mCraftingRequired;
        std::vector<int32_t> mCraftingConsumed;
        int mCraftingGridWidth = 0;
        bool mCraftingActive = false;
        bool mAutoCraft = false;
        bool mAutoCraftResultSeen = false;
        bool mAutoCraftPrimarySelected = false;
        ItemCounts mAutoCraftIngredients;
        std::vector<ItemStack> mAutoCraftAdditionalOutputs;
        bool mCraftRecipeSeen = false;
        bool mCreatedOutputActive = false;
        bool mCreatedOutputCreative = false;
        const PacketCodecContext *mCodecContext = nullptr;
        std::vector<std::unique_ptr<BundleView>> mBundles;
        int32_t mPlayerXpLevel = 0;
        bool mCreativeMode = false;
        int32_t mEnchantLevelsConsumed = 0;
        bool mEnchantActive = false;
        int32_t mEnchantMaterialRequired = 0;
        int32_t mEnchantInputConsumed = 0;
        int32_t mEnchantMaterialConsumed = 0;
        const ItemStackRequest *mRequest = nullptr;
        bool mGrindstoneOpen = false;
        bool mGrindstoneActive = false;
        int32_t mGrindstoneXpCost = 0;
        std::array<bool, PlayerInventory::GRINDSTONE_SIZE> mGrindstoneOwed{};
        bool mLoomOpen = false;
        bool mLoomActive = false;
        // banners and dyes the loom craft takes, one of each per banner made
        int32_t mLoomRequired = 0;
        std::array<int32_t, PlayerInventory::LOOM_SIZE> mLoomConsumed{};
        bool mAnvilOpen = false;
        bool mAnvilActive = false;
        int32_t mAnvilLevelsConsumed = 0;
        int32_t mAnvilInputRequired = 0;
        int32_t mAnvilMaterialRequired = 0;
        int32_t mAnvilInputConsumed = 0;
        int32_t mAnvilMaterialConsumed = 0;
        const CartographyRecipes::Maps *mCartographyMaps = nullptr;
        // the maps a crafting grid recipe reads, given away from the cartography table
        const CartographyRecipes::Maps *mCraftingMaps = nullptr;
        bool mCartographyActive = false;
        int32_t mCartographyInputRequired = 0;
        int32_t mCartographyAdditionalRequired = 0;
        int32_t mCartographyInputConsumed = 0;
        int32_t mCartographyAdditionalConsumed = 0;
        CartographyLock mCartographyLock;
        CartographyExpansion mCartographyExpansion;
        const std::unordered_map<int32_t, uint32_t> *mStonecutterRecipes = nullptr;
        const CraftingDataPacket *mSmithingRecipes = nullptr;
        int32_t mClientProtocol = 0;
        bool mOffhandParity = false;
        bool mSmithingActive = false;
        std::array<int, PlayerInventory::SMITHING_SIZE> mSmithingConsumed{};
        bool mStonecutterActive = false;
        int32_t mStonecutterInputRequired = 0;
        int32_t mStonecutterInputConsumed = 0;
        // a grid recipe produced this output: the item the player crafted, for playerCraftRecipe
        ItemStack mCraftedRecipeOutput;
        bool mCraftedRecipe = false;
        bool mObserveCraft = false;
        bool mObserveEnchant = false;
        int mCraftRepetitions = 1;
        int mCraftRecipeId = 0;
        std::vector<ItemStack> mCraftInputs;
        std::vector<std::pair<int32_t, int32_t>> mCraftSlots;
        ItemStack mEnchantInput;
        ItemStack mEnchantOutput;
        int32_t mEnchantRequiredLevel = 0;
        int32_t mEnchantCost = 0;
        int32_t mEnchantOptionId = 0;
        const MerchantOffers *mTradeOffers = nullptr;
        // the open compound creator, element constructor, material reducer or lab table
        ContainerType mChemistryTable = ContainerType::None;
        bool mChemistryActive = false;
        // the craft's other results, each the created output once the one before is taken
        std::vector<ItemStack> mChemistryOutputs;
        // the elements the compound craft takes by atomic number, and what consumes took so far
        std::map<int32_t, int32_t> mCompoundRequired;
        std::map<int32_t, int32_t> mCompoundConsumed;
        int32_t mReducerRequired = 0;
        int32_t mReducerConsumed = 0;
        LabTableCombine mLabTableCombine;
        int32_t mBeaconLevels = -1;
        bool mBeaconActive = false;
        int32_t mBeaconConsumed = 0;
        BeaconChoice mBeaconChoice;
        bool mTradeActive = false;
        // an automatic trade may also pay from the inventory
        bool mTradeAuto = false;
        TradeCraft mTrade;
        std::array<ItemStack, PlayerInventory::TRADE_SIZE> mTradeWanted;
        std::array<int32_t, PlayerInventory::TRADE_SIZE> mTradeRequired{};
        std::array<int32_t, PlayerInventory::TRADE_SIZE> mTradeConsumed{};
    };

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

    // each loom slot takes only its own kind of item, as the game's screen does
    bool acceptsInLoomSlot(ContainerSlotType container, const ItemStack &item) {
        switch (PlayerInventory::loomIndex(container)) {
            case 0: return item.isAir() || BannerPatterns::isBanner(item);
            case 1: return item.isAir() || BannerPatterns::dyeColorOf(item) != 0xFF;
            case 2: return item.isAir() || BannerPatterns::itemIndexOf(item) != BannerPatterns::NO_ITEM;
            default: return true;
        }
    }

    const char *const ENCHANTING_MATERIAL = "minecraft:lapis_lazuli";

    bool isEnchantingMaterial(const ItemStack &item) {
        return !item.isAir() && item.mDefinition->getIdentifier() == ENCHANTING_MATERIAL;
    }

    // the table's second slot takes lapis lazuli only: whatever sits there pays for the enchantment
    bool acceptsInEnchantingSlot(ContainerSlotType container, const ItemStack &item) {
        return container != ContainerSlotType::EnchantingMaterial || item.isAir() || isEnchantingMaterial(item);
    }

    bool acceptsInBeaconSlot(ContainerSlotType container, const ItemStack &item) {
        return container != ContainerSlotType::BeaconPayment || item.isAir()
               || BeaconBlockActor::isPaymentItem(item.mDefinition->getIdentifier());
    }

    bool acceptsInOpenContainer(const RequestContext &context, const ItemStack *slot, const ItemStack &item,
                                int count = -1) {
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

    // armor slots take only the matching piece, the head slot also head-worn blocks, as vanilla does;
    // else four chestplates in four slots would stack protection
    bool acceptsInArmorSlot(const FullContainerName &name, int slot, const ItemStack &item) {
        if (name.mContainer != ContainerSlotType::Armor || item.isAir())
            return true;

        const CustomItemDefinition *custom =
                CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier());
        if (custom != nullptr && custom->mWearableSlot != ArmorSlot::None)
            return (int) custom->mWearableSlot - (int) ArmorSlot::Head == slot;

        const ItemData *data = ItemDataTable::find(item.mDefinition->getIdentifier());
        if (data != nullptr && data->mArmorSlot != ArmorSlot::None)
            return (int) data->mArmorSlot - (int) ArmorSlot::Head == slot;

        if (slot == PlayerInventory::ARMOR_HEAD) {
            const Block *block = VanillaBlocks::fromIdentifier(item.mDefinition->getIdentifier());
            return block != nullptr && block->isWornOnHead();
        }

        return false;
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

        const bool creativeSource = context.mCreatedOutputCreative && source == &context.mCreatedOutput;

        if (source->isAir() || action.mCount <= 0 || (!creativeSource && action.mCount > source->mCount)) {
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

        if (!acceptsInSmithingSlot(context, action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInLoomSlot(action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInBeaconSlot(action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInEnchantingSlot(action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInArmorSlot(action.mDestination.mContainerName, action.mDestination.mSlot, *source)) {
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

        if (creativeSource) {
            *source = ItemStack::air();
        } else {
            source->mCount -= action.mCount;
            if (source->mCount <= 0) {
                *source = ItemStack::air();
            }
        }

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

        if (!acceptsInSmithingSlot(context, action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInSmithingSlot(context, action.mSource.mContainerName.mContainer, *destination)
            || !acceptsInLoomSlot(action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInLoomSlot(action.mSource.mContainerName.mContainer, *destination)
            || !acceptsInBeaconSlot(action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInBeaconSlot(action.mSource.mContainerName.mContainer, *destination)
            || !acceptsInEnchantingSlot(action.mDestination.mContainerName.mContainer, *source)
            || !acceptsInEnchantingSlot(action.mSource.mContainerName.mContainer, *destination)
            || !acceptsInArmorSlot(action.mDestination.mContainerName, action.mDestination.mSlot, *source)
            || !acceptsInArmorSlot(action.mSource.mContainerName, action.mSource.mSlot, *destination)) {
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

    bool consumeTradeItem(RequestContext &context, ContainerSlotType container, const ItemStack &item, int count);

    bool removeItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched, bool dropped = false) {
        ItemStack *source = resolveSlot(inventory, context, action.mSource.mContainerName, action.mSource.mSlot);
        if (source == nullptr || source->isAir() || action.mCount <= 0 || action.mCount > source->mCount) {
            return false;
        }

        if (action.mSource.mContainerName.mContainer == ContainerSlotType::FurnaceResult) {
            return false;
        }

        if (context.mAutoCraft && action.mType == ItemStackRequestActionType::Consume) {
            if (!isInventorySlot(action.mSource.mContainerName.mContainer))
                return false;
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

        inventory.assignNetId(*source);
        markTouched(touched, action.mSource.mContainerName, action.mSource.mSlot);
        return true;
    }

    bool createCreativeItem(RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCreativeItems == nullptr || !context.mCreativeMode) {
            return false;
        }

        for (const CreativeItemData &entry: *context.mCreativeItems) {
            if (entry.mNetId != action.mCreativeItemNetworkId) {
                continue;
            }

            context.mCreatedOutput = entry.mItem;
            context.mCreatedOutputActive = true;
            context.mCreatedOutputCreative = true;
            return true;
        }

        return false;
    }

    bool craftEnchant(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                      std::vector<TouchedSlot> &touched) {
        std::vector<EnchantmentInstance> enchantments;
        int32_t consumeCost = 0;
        int32_t requiredLevel = 0;
        if (!EnchantmentHelper::readOption(action.mRecipeNetworkId, enchantments, consumeCost, requiredLevel))
            return false;

        // the table enchants an item once: an enchanted one gets no options, and takes none rolled for another
        ItemStack *input = inventory.resolveSlot(ContainerSlotType::EnchantingInput, 0);
        if (input == nullptr || input->isAir() || !ItemEnchantments::read(*input).empty())
            return false;

        ItemStack *lapis = inventory.resolveSlot(ContainerSlotType::EnchantingMaterial, 0);

        if (!context.mCreativeMode) {
            if (context.mPlayerXpLevel < requiredLevel)
                return false;

            if (lapis == nullptr || !isEnchantingMaterial(*lapis) || lapis->mCount < consumeCost)
                return false;
        }

        ItemStack enchanted = *input;
        enchanted.mCount = 1;
        if (context.mCodecContext != nullptr && enchanted.mDefinition != nullptr
            && enchanted.mDefinition->getIdentifier() == "minecraft:book") {
            std::shared_ptr<ItemDefinition> enchantedBook = context.mCodecContext->getItemDefinitions().getDefinition(
                    "minecraft:enchanted_book");
            if (enchantedBook != nullptr)
                enchanted.mDefinition = std::move(enchantedBook);
        }
        ItemEnchantments::write(enchanted, enchantments);

        if (context.mObserveEnchant) {
            context.mEnchantInput = *input;
            context.mEnchantInput.mCount = 1;
            context.mEnchantOutput = enchanted;
            context.mEnchantRequiredLevel = requiredLevel;
            context.mEnchantCost = consumeCost;
        }
        context.mCreatedOutput = std::move(enchanted);
        context.mCreatedOutputActive = true;
        context.mEnchantActive = true;
        context.mEnchantOptionId = action.mRecipeNetworkId;
        context.mEnchantMaterialRequired = context.mCreativeMode ? 0 : consumeCost;

        if (!context.mCreativeMode)
            context.mEnchantLevelsConsumed = consumeCost;

        return true;
    }

    const ItemStack *predictedResult(const ItemStackRequest &request) {
        for (const ItemStackRequestAction &action: request.mActions) {
            if (action.mType == ItemStackRequestActionType::CraftResultsDeprecated && !action.mResultItems.empty())
                return &action.mResultItems.front();
        }
        return nullptr;
    }

    bool craftGrindstone(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (!context.mGrindstoneOpen || context.mCraftRecipeSeen || context.mCreatedOutputActive
            || !context.mCreatedOutput.isAir() || context.mCodecContext == nullptr || action.mNumberOfRequestedCrafts != 1)
            return false;

        const ItemStack &input = inventory.getGrindstoneItem(0);
        const ItemStack &additional = inventory.getGrindstoneItem(1);
        GrindstoneResult result = GrindstoneRepair::createResult(
                input, additional, context.mCodecContext->getItemDefinitions().getDefinition("minecraft:book"));
        if (result.mItem.isAir() || action.mRepairCost != AnvilRepair::getRepairCost(result.mItem))
            return false;

        context.mCraftRecipeSeen = true;
        context.mGrindstoneActive = true;
        context.mGrindstoneOwed = {!input.isAir(), !additional.isAir()};
        context.mGrindstoneXpCost = result.mExperienceCost;
        context.mCreatedOutput = std::move(result.mItem);
        context.mCreatedOutputActive = true;
        return true;
    }

    // the anvil sends its typed name as a filter string and leaves crafting to the server: the result is
    // recomputed from the input and material slots
    bool craftAnvil(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || !context.mAnvilOpen || context.mRequest == nullptr)
            return false;
        context.mCraftRecipeSeen = true;

        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::AnvilInput, 0);
        const ItemStack *material = inventory.resolveSlot(ContainerSlotType::AnvilMaterial, 0);
        if (input == nullptr || material == nullptr || input->isAir())
            return false;

        const std::vector<std::string> &names = context.mRequest->mFilterStrings;
        const std::string *name = nullptr;
        if (action.mFilteredStringIndex >= 0 && (size_t) action.mFilteredStringIndex < names.size())
            name = &names[(size_t) action.mFilteredStringIndex];

        // an unnamed item shows its localized name in the text box, never the server's name for it: the client's
        // predicted result tells whether a new name was typed
        const ItemStack *predicted = predictedResult(*context.mRequest);
        if (name != nullptr && !name->empty() && !AnvilRepair::hasCustomName(*input) && predicted != nullptr
            && !AnvilRepair::hasCustomName(*predicted))
            name = nullptr;

        if (name != nullptr && !AnvilRepair::isTypedName(*name))
            return false;

        std::shared_ptr<ItemDefinition> enchantedBook;
        if (context.mCodecContext != nullptr)
            enchantedBook = context.mCodecContext->getItemDefinitions().getDefinition("minecraft:enchanted_book");

        AnvilResult result = AnvilRepair::createResult(*input, *material, name, context.mCreativeMode, enchantedBook);
        if (result.mResult.isAir())
            return false;

        if (!context.mCreativeMode && context.mPlayerXpLevel < result.mCost)
            return false;

        context.mCreatedOutput = std::move(result.mResult);
        context.mCreatedOutputActive = true;
        context.mAnvilActive = true;
        context.mAnvilInputRequired = input->mCount;
        context.mAnvilMaterialRequired = std::min(result.mMaterialCost, material->isAir() ? 0 : material->mCount);
        if (!context.mCreativeMode)
            context.mAnvilLevelsConsumed = result.mCost;
        return true;
    }

    // the table sends the typed name like the anvil and leaves the result to the server
    bool craftCartography(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCartographyMaps == nullptr || context.mRequest == nullptr)
            return false;
        context.mCraftRecipeSeen = true;

        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::CartographyInput, 0);
        const ItemStack *additional = inventory.resolveSlot(ContainerSlotType::CartographyAdditional, 0);
        if (input == nullptr || additional == nullptr || input->isAir())
            return false;

        const std::vector<std::string> &names = context.mRequest->mFilterStrings;
        const std::string *name = nullptr;
        if (action.mType == ItemStackRequestActionType::CraftRecipeOptional && action.mFilteredStringIndex >= 0
            && (size_t) action.mFilteredStringIndex < names.size())
            name = &names[(size_t) action.mFilteredStringIndex];

        const ItemStack *predicted = predictedResult(*context.mRequest);
        if (name != nullptr && !name->empty() && !AnvilRepair::hasCustomName(*input) && predicted != nullptr
            && !AnvilRepair::hasCustomName(*predicted))
            name = nullptr;

        if (name != nullptr && !AnvilRepair::isTypedName(*name))
            return false;

        CartographyResult result = CartographyRecipes::createResult(*input, *additional, name,
                                                                    *context.mCartographyMaps);
        if (result.mResult.isAir())
            return false;

        context.mCreatedOutput = std::move(result.mResult);
        context.mCreatedOutputActive = true;
        context.mCartographyActive = true;
        context.mCartographyInputRequired = result.mInputCost;
        context.mCartographyAdditionalRequired = result.mAdditionalCost;
        context.mCartographyLock = result.mLock;
        context.mCartographyExpansion = result.mExpansion;
        return true;
    }

    // the offer must be wanted in what is consumed; either wanted slot may hold either item
    bool consumeTradeItem(RequestContext &context, ContainerSlotType container, const ItemStack &item, int count) {
        if (!isTradeSlot(container) && !(context.mTradeAuto && isInventorySlot(container)))
            return false;

        for (size_t index = 0; index < context.mTradeWanted.size(); ++index) {
            const ItemStack &wanted = context.mTradeWanted[index];
            if (wanted.isAir() || wanted.mDefinition->getIdentifier() != item.mDefinition->getIdentifier()
                || wanted.mDamage != item.mDamage || (wanted.mTag.isCompound() && !wanted.mTag.isEmpty() && !(wanted.mTag == item.mTag))
                || context.mTradeConsumed[index] + count > context.mTradeRequired[index])
                continue;
            context.mTradeConsumed[index] += count;
            return true;
        }
        return false;
    }

    // the client names the offer by its net id and the number of trades; the game checks only that it is in stock;
    // an automatic trade is always one
    bool craftTrade(RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen)
            return false;
        context.mCraftRecipeSeen = true;

        const int32_t index = context.mTradeOffers->indexOfNetId(action.mRecipeNetworkId);
        if (index < 0)
            return false;
        const MerchantOffer &offer = context.mTradeOffers->mOffers[(size_t) index];
        const bool automatic = action.mType == ItemStackRequestActionType::CraftRecipeAuto;
        const int crafts = automatic ? 1 : action.mNumberOfRequestedCrafts;
        if (offer.isOutOfStock() || crafts <= 0 || offer.mSell.isAir() || offer.mBuyA.isAir())
            return false;
        // the client knows the net id of every offer and names its own number of trades: neither a tier the
        // trader has not reached nor more trades than the stock holds
        if (offer.mTier > context.mTradeOffers->mUnlockedTier
            || (offer.mMaxUses >= 0 && crafts > offer.mMaxUses - offer.mUses))
            return false;

        ItemStack output = offer.mSell;
        output.mCount *= crafts;
        output.mUsingNetId = false;
        output.mNetId = 0;
        context.mCreatedOutput = std::move(output);
        context.mCreatedOutputActive = true;

        context.mTradeActive = true;
        context.mTradeAuto = automatic;
        context.mTrade.mOfferIndex = index;
        context.mTrade.mCrafts = crafts;
        context.mTradeWanted[0] = offer.mBuyA;
        context.mTradeRequired[0] = offer.mBuyA.mCount * crafts;
        context.mTradeWanted[1] = offer.mBuyB;
        context.mTradeRequired[1] = offer.mBuyB.isAir() ? 0 : offer.mBuyB.mCount * crafts;
        return true;
    }

    bool matchesSmithingIngredient(const ItemStack &item, const RecipeIngredientEntry &ingredient) {
        if (item.isAir() || !ingredient.mHasItem)
            return false;
        const std::string &identifier = item.mDefinition->getIdentifier();
        if (ingredient.mType == RecipeIngredientType::Name)
            return identifier == ingredient.mItemId;
        const auto &tags = CraftingRecipeTable::getItemTags(identifier);
        return ingredient.mType == RecipeIngredientType::ItemTag
               && std::find(tags.begin(), tags.end(), ingredient.mItemTag) != tags.end();
    }

    bool applyArmorTrim(ItemStack &output, const ItemStack &addition, const ItemStack &patternItem) {
        static const TrimDataPacket trims = ArmorTrims::getPacket();
        const auto pattern = std::find_if(trims.mPatterns.begin(), trims.mPatterns.end(), [&](const auto &entry) {
            return entry.mItemName == patternItem.mDefinition->getIdentifier();
        });
        const auto material = std::find_if(trims.mMaterials.begin(), trims.mMaterials.end(), [&](const auto &entry) {
            return entry.mItemName == addition.mDefinition->getIdentifier();
        });
        if (pattern == trims.mPatterns.end() || material == trims.mMaterials.end())
            return false;
        const Tag *previous = output.mTag.isCompound() ? output.mTag.get("Trim") : nullptr;
        if (previous != nullptr && previous->isCompound() && previous->getString("Pattern") == pattern->mPatternId
            && previous->getString("Material") == material->mMaterialId)
            return false;

        Tag trim = Tag::ofCompound();
        trim.putString("Pattern", pattern->mPatternId);
        trim.putString("Material", material->mMaterialId);
        if (!output.mTag.isCompound())
            output.mTag = Tag::ofCompound();
        output.mTag.put("Trim", std::move(trim));
        return true;
    }

    bool craftSmithing(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCodecContext == nullptr || action.mNumberOfRequestedCrafts > 1)
            return false;
        context.mCraftRecipeSeen = true;

        const ItemStack &base = inventory.getSmithingItem(0);
        const ItemStack &addition = inventory.getSmithingItem(1);
        const ItemStack &pattern = inventory.getSmithingItem(2);
        for (const bool trim: {false, true}) {
            const auto &recipes = trim ? context.mSmithingRecipes->mSmithingTrimRecipes
                                       : context.mSmithingRecipes->mSmithingTransformRecipes;
            for (const SmithingRecipeEntry &recipe: recipes) {
                if (recipe.mRecipeNetId != action.mRecipeNetworkId)
                    continue;
                if (!CraftingRecipeTable::isKnownBy(recipe.mRecipeId, context.mClientProtocol)
                    || !matchesSmithingIngredient(base, recipe.mInput)
                    || !matchesSmithingIngredient(addition, recipe.mAddition)
                    || !matchesSmithingIngredient(pattern, recipe.mTemplate))
                    return false;

                ItemStack output = base;
                output.mCount = 1;
                output.mUsingNetId = false;
                output.mNetId = 0;
                if (trim) {
                    if (!applyArmorTrim(output, addition, pattern))
                        return false;
                } else {
                    output.mDefinition = context.mCodecContext->getItemDefinitions().getDefinition(
                            recipe.mOutput.mRuntimeId);
                    if (output.mDefinition == nullptr)
                        return false;
                }

                context.mCraftedRecipeOutput = output;
                context.mCraftedRecipe = true;
                context.mCreatedOutput = std::move(output);
                context.mCreatedOutputActive = true;
                context.mSmithingActive = true;
                return true;
            }
        }
        return false;
    }

    // the client only names the recipe: it must exist and take the item in the input slot
    bool craftStonecutter(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCodecContext == nullptr)
            return false;
        context.mCraftRecipeSeen = true;

        const auto found = context.mStonecutterRecipes->find(action.mRecipeNetworkId);
        if (found == context.mStonecutterRecipes->end()
            || found->second >= CraftingRecipeTable::getStonecutterRecipeCount())
            return false;

        const StonecutterRecipeData &recipe = CraftingRecipeTable::getStonecutterRecipes()[found->second];
        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::StonecutterInput,
                                                       PlayerInventory::STONECUTTER_INPUT_NETWORK_SLOT);
        if (input == nullptr || !StonecutterRecipes::matchesInput(recipe, *input))
            return false;

        const int repetitions = action.mNumberOfRequestedCrafts <= 0 ? 1 : action.mNumberOfRequestedCrafts;
        if (repetitions > input->mCount)
            return false;

        ItemStack output = StonecutterRecipes::createOutput(recipe, *context.mCodecContext);
        if (output.isAir())
            return false;

        output.mCount *= repetitions;
        context.mCreatedOutput = std::move(output);
        context.mCreatedOutputActive = true;
        context.mStonecutterActive = true;
        context.mStonecutterInputRequired = repetitions;
        return true;
    }

    // the client names the pattern and how many banners; the game makes as many as both the banners and the
    // dyes allow, each the same as the screen's result
    bool craftLoom(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || !context.mLoomOpen || context.mCreatedOutputActive)
            return false;
        context.mCraftRecipeSeen = true;

        const BannerPatterns::Pattern *pattern = BannerPatterns::find(action.mPatternId);
        if (pattern == nullptr)
            return false;

        const ItemStack &banner = inventory.getLoomItem(0);
        const ItemStack &dye = inventory.getLoomItem(1);
        ItemStack output = BannerPatterns::loomResult(banner, dye, inventory.getLoomItem(2), *pattern);
        if (output.isAir())
            return false;

        const int crafts = action.mTimesCrafted <= 0 ? 1 : action.mTimesCrafted;
        if (crafts > banner.mCount || crafts > dye.mCount || crafts > PlayerInventory::getMaxStackSize(output))
            return false;

        output.mCount = crafts;
        context.mCreatedOutput = std::move(output);
        context.mCreatedOutputActive = true;
        context.mLoomActive = true;
        context.mLoomRequired = crafts;
        return true;
    }

    // summed by kind: one result item per kind and count, however the client split them
    ItemCounts countByKind(const std::vector<ItemStack> &items) {
        ItemCounts counts;
        for (const ItemStack &item: items) {
            if (!item.isAir() && item.mDefinition != nullptr && item.mCount > 0)
                counts[{item.mDefinition->getIdentifier(), item.mDamage}] += item.mCount;
        }
        return counts;
    }

    bool validateAutoCraft(RequestContext &context) {
        if (context.mAutoCraftIngredients.empty())
            return false;
        const size_t sourceIndex = (*context.mRecipeSourceIndices)[(size_t) context.mCraftRecipeId - 1];
        const int gridWidth = context.mCraftingGridWidth;
        std::vector<CraftingIngredientData> required;
        if (sourceIndex < CraftingRecipeTable::getRecipeCount()) {
            const CraftingRecipeData &recipe = CraftingRecipeTable::getRecipes()[sourceIndex];
            if (recipe.mWidth > gridWidth || recipe.mHeight > gridWidth
                || recipe.mIngredientCount > (uint32_t) CraftingGrid::getSize(gridWidth))
                return false;
            const CraftingIngredientData *ingredients = CraftingRecipeTable::getIngredients() + recipe.mIngredientOffset;
            required.assign(ingredients, ingredients + recipe.mIngredientCount);
            context.mCraftingMatch.mRecipe = &recipe;
        } else {
            const size_t customIndex = sourceIndex - CraftingRecipeTable::getRecipeCount();
            const auto &recipes = CustomContentRegistry::getInstance().getRecipes();
            if (customIndex >= recipes.size())
                return false;
            const CustomRecipe &recipe = recipes[customIndex];
            if (recipe.mWidth > gridWidth || recipe.mHeight > gridWidth
                || recipe.mInputs.size() > (size_t) CraftingGrid::getSize(gridWidth))
                return false;
            for (const CustomRecipeIngredient &ingredient: recipe.mInputs) {
                if (!ingredient.mEmpty)
                    required.push_back({ingredient.mItemId.c_str(), -1, ingredient.mCount});
            }
        }

        ItemCounts &consumed = context.mAutoCraftIngredients;
        // fixed variants get first pick when the same item is also required with any aux value
        for (const CraftingIngredientData &ingredient: required) {
            if (ingredient.mItemId == nullptr || ingredient.mAuxValue < 0)
                continue;
            const auto found = consumed.find({ingredient.mItemId, ingredient.mAuxValue});
            const int64_t count = (int64_t) ingredient.mCount * context.mCraftRepetitions;
            if (count <= 0 || found == consumed.end() || found->second < count)
                return false;
            found->second -= (int) count;
        }
        for (const CraftingIngredientData &ingredient: required) {
            if (ingredient.mItemId == nullptr || ingredient.mAuxValue >= 0)
                continue;
            int64_t remaining = (int64_t) ingredient.mCount * context.mCraftRepetitions;
            if (remaining <= 0)
                return false;
            for (auto &[key, count]: consumed) {
                if (key.first != ingredient.mItemId)
                    continue;
                const int used = (int) std::min<int64_t>(count, remaining);
                count -= used;
                remaining -= used;
            }
            if (remaining != 0)
                return false;
        }
        return std::all_of(consumed.begin(), consumed.end(), [](const auto &entry) { return entry.second == 0; });
    }

    bool handleAutoCraftAction(RequestContext &context, const ItemStackRequestAction &action) {
        switch (action.mType) {
            case ItemStackRequestActionType::CraftResultsDeprecated:
                if (context.mAutoCraftResultSeen || context.mCraftingActive || !context.mAutoCraftIngredients.empty()
                    || action.mTimesCrafted != context.mCraftRepetitions)
                    return false;
                context.mAutoCraftResultSeen = true;
                return true;
            case ItemStackRequestActionType::Create: {
                if (action.mSlot == 0) {
                    if (context.mAutoCraftPrimarySelected)
                        return false;
                    context.mAutoCraftPrimarySelected = true;
                    return true;
                }
                if (action.mSlot < 1 || (size_t) action.mSlot > context.mAutoCraftAdditionalOutputs.size()
                    || !context.mCreatedOutput.isAir())
                    return false;
                ItemStack &result = context.mAutoCraftAdditionalOutputs[(size_t) action.mSlot - 1];
                if (result.isAir())
                    return false;
                context.mCreatedOutput = std::move(result);
                result = ItemStack::air();
                return true;
            }
            case ItemStackRequestActionType::Consume:
                return !context.mCraftingActive;
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
                if (action.mSource.mContainerName.mContainer != ContainerSlotType::CreatedOutput
                    || (!isInventorySlot(action.mDestination.mContainerName.mContainer)
                        && action.mDestination.mContainerName.mContainer != ContainerSlotType::Cursor))
                    return false;
                context.mAutoCraftPrimarySelected = true;
                if (!context.mCraftingActive)
                    context.mCraftingActive = validateAutoCraft(context);
                return context.mCraftingActive;
            default:
                return false;
        }
    }

    // the chemistry screens never became server authoritative: the client names its results, and each table's
    // rule is checked here instead of a recipe id; other screens keep passing the action through
    bool craftChemistry(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        const ContainerType table = context.mChemistryTable;
        if (table != ContainerType::CompoundCreator && table != ContainerType::ElementConstructor
            && table != ContainerType::MaterialReducer)
            return true;
        if (context.mCraftRecipeSeen || context.mCreatedOutputActive || action.mResultItems.empty())
            return false;
        context.mCraftRecipeSeen = true;
        for (const ItemStack &result: action.mResultItems) {
            if (result.isAir() || result.mDefinition == nullptr || result.mCount <= 0
                || result.mCount > PlayerInventory::getMaxStackSize(result))
                return false;
        }

        std::vector<ItemStack> results;
        // the client's descriptor: only the kind and count are its to name, the item is made here; kept whole it
        // would carry the client's own block, tag and adventure lists into the inventory
        for (const ItemStack &described: action.mResultItems) {
            ItemStack result;
            result.mDefinition = described.mDefinition;
            if (context.mCodecContext != nullptr)
                result.mBlockDefinition = context.mCodecContext->getBlockDefinitions().getDefinition(
                        described.mDefinition->getIdentifier());
            result.mCount = described.mCount;
            result.mDamage = described.mDamage;
            results.push_back(std::move(result));
        }

        if (table == ContainerType::ElementConstructor) {
            // the unknown element only comes out of the material reducer; an element has no data value
            const std::string &identifier = results.front().mDefinition->getIdentifier();
            if (results.size() != 1 || results.front().mDamage != 0
                || ChemistryRecipes::elementNumber(identifier) <= 0)
                return false;
        } else if (table == ContainerType::CompoundCreator) {
            const ItemStack &result = results.front();
            if (results.size() != 1 || result.mCount != 1
                || result.mDefinition->getIdentifier() != ChemistryRecipes::COMPOUND)
                return false;
            // the grid holds the formula exactly, stack sizes included, and nothing else
            std::map<int32_t, int32_t> held;
            for (int index = 0; index < PlayerInventory::COMPOUND_CREATOR_SIZE; ++index) {
                const ItemStack &item = inventory.getCompoundCreatorItem(index);
                if (item.isAir())
                    continue;
                const int32_t element = item.mDefinition == nullptr
                                                ? -1
                                                : ChemistryRecipes::elementNumber(item.mDefinition->getIdentifier());
                if (element <= 0)
                    return false;
                held[element] += item.mCount;
            }
            const std::vector<ChemistryRecipes::Count> heldCounts(held.begin(), held.end());
            if (ChemistryRecipes::compoundFor(heldCounts) != result.mDamage)
                return false;
            context.mCompoundRequired = held;
        } else {
            const ItemStack &input = inventory.getMaterialReducerInput();
            const int crafts = action.mTimesCrafted <= 0 ? 1 : action.mTimesCrafted;
            const MaterialReductionData *reduction =
                    input.isAir() || input.mDefinition == nullptr
                            ? nullptr
                            : CraftingRecipeTable::findMaterialReduction(input.mDefinition->getIdentifier(),
                                                                         input.mDamage);
            if (reduction == nullptr || crafts > input.mCount)
                return false;
            std::map<std::pair<std::string, int32_t>, int32_t> expected;
            for (const MaterialReductionData::Output &output: reduction->mOutputs)
                expected[{output.mItemId, 0}] += output.mCount * crafts;
            if (countByKind(results) != expected)
                return false;
            context.mReducerRequired = crafts;
        }

        context.mCreatedOutput = std::move(results.front());
        context.mChemistryOutputs.assign(std::make_move_iterator(results.begin() + 1),
                                         std::make_move_iterator(results.end()));
        context.mCreatedOutputActive = true;
        context.mChemistryActive = true;
        return true;
    }

    // the lab table reacts with everything it holds and keeps nothing; the product comes out of the table once
    // the reaction plays
    bool combineLabTable(RequestContext &context, std::vector<TouchedSlot> &touched) {
        if (context.mChemistryTable != ContainerType::LabTable || context.mOpenContainer == nullptr
            || context.mLabTableCombine.mCombined)
            return false;

        static std::mt19937 random{std::random_device{}()};
        const ChemistryRecipes::Reaction reaction = ChemistryRecipes::react(context.mContainerSlots, random);
        if (reaction.mType == LabTableReactionType::None)
            return false;

        FullContainerName name;
        name.mContainer = ContainerSlotType::LabTableInput;
        for (size_t slot = 0; slot < context.mContainerSlots.size(); ++slot) {
            if (context.mContainerSlots[slot].isAir())
                continue;
            context.mContainerSlots[slot] = ItemStack::air();
            markTouched(touched, name, (int) slot);
        }
        context.mLabTableCombine = {true, reaction};
        return true;
    }

    struct MultiCraft {
        ItemStack mResult = ItemStack::air();
        std::vector<int32_t> mRequiredBySlot;
    };

    // the grid decides the result, as the client only names the recipe
    using GridSolver = std::function<bool(const std::vector<ItemStack> &, MultiCraft &)>;

    void captureCraftInputs(RequestContext &context, const std::vector<ItemStack> &grid,
                            const std::vector<int32_t> &required, int repetitions) {
        if (!context.mObserveCraft)
            return;
        context.mCraftRepetitions = repetitions;
        for (size_t slot = 0; slot < required.size(); ++slot) {
            if (required[slot] <= 0)
                continue;
            ItemStack ingredient = grid[slot];
            context.mCraftSlots.emplace_back((int32_t) slot, ingredient.mCount);
            ingredient.mCount = required[slot];
            context.mCraftInputs.push_back(std::move(ingredient));
        }
    }

    bool craftFromGrid(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                       bool repeatable, const GridSolver &solve) {
        const int repetitions = action.mNumberOfRequestedCrafts <= 0 ? 1 : action.mNumberOfRequestedCrafts;
        if (repetitions > 1 && !repeatable)
            return false;
        bool tableHasItems = false;
        for (const ItemStack &item: inventory.getCraftingTableContents()) {
            if (!item.isAir()) {
                tableHasItems = true;
                break;
            }
        }
        if (tableHasItems && !context.mCraftingTableOpen)
            return false;

        const int gridWidth = tableHasItems ? 3 : 2;
        const std::vector<ItemStack> &grid = tableHasItems ? inventory.getCraftingTableContents()
                                                           : inventory.getCraftingContents();
        MultiCraft craft;
        if (!solve(grid, craft))
            return false;

        std::vector<int32_t> required = craft.mRequiredBySlot;
        for (size_t slot = 0; slot < required.size(); ++slot) {
            required[slot] *= repetitions;
            if (required[slot] > 0 && grid[slot].mCount < required[slot])
                return false;
        }
        if (craft.mResult.mCount * repetitions > PlayerInventory::getMaxStackSize(craft.mResult))
            return false;

        context.mCreatedOutput = craft.mResult;
        context.mCreatedOutput.mCount = craft.mResult.mCount * repetitions;
        context.mCreatedOutputActive = true;
        captureCraftInputs(context, grid, required, repetitions);
        context.mCraftRecipeId = action.mRecipeNetworkId;
        context.mCraftingMatch = CraftingRecipeMatch{nullptr, craft.mRequiredBySlot};
        context.mCraftingRequired = std::move(required);
        context.mCraftingConsumed.assign(context.mCraftingRequired.size(), 0);
        context.mCraftingGridWidth = gridWidth;
        context.mCraftingActive = true;
        context.mCraftedRecipeOutput = craft.mResult;
        context.mCraftedRecipe = true;
        return true;
    }

    bool craftBannerRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        const BannerRecipes::Kind kind = BannerRecipes::kindOf(action.mRecipeNetworkId);
        const GridSolver solve = [&](const std::vector<ItemStack> &grid, MultiCraft &out) {
            BannerRecipes::Craft craft;
            if (!BannerRecipes::craft(kind, grid, craft))
                return false;
            out.mResult = std::move(craft.mResult);
            out.mRequiredBySlot = std::move(craft.mRequiredBySlot);
            return true;
        };
        return craftFromGrid(inventory, context, action, true, solve);
    }

    // results with their own map or a single source item are made one at a time
    bool craftGridRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        const GridRecipes::Kind kind = GridRecipes::kindOf(action.mRecipeNetworkId);
        if (context.mCodecContext == nullptr)
            return false;
        const PacketCodecContext &codec = *context.mCodecContext;
        const GridRecipes::Make make = [&codec](const std::string &identifier, int32_t count) {
            ItemStack stack;
            stack.mDefinition = codec.getItemDefinitions().getDefinition(identifier);
            if (stack.mDefinition == nullptr)
                return ItemStack::air();
            stack.mBlockDefinition = codec.getBlockDefinitions().getDefinition(identifier);
            stack.mCount = count;
            return stack;
        };
        const bool repeatable = kind == GridRecipes::Kind::Firework || kind == GridRecipes::Kind::DecoratedPot;
        return craftFromGrid(inventory, context, action, repeatable,
                             [&](const std::vector<ItemStack> &grid, MultiCraft &out) {
                                 GridRecipes::Craft craft;
                                 if (!GridRecipes::craft(kind, grid, make, context.mCraftingMaps, craft))
                                     return false;
                                 out.mResult = std::move(craft.mResult);
                                 out.mRequiredBySlot = std::move(craft.mRequiredBySlot);
                                 context.mCartographyExpansion = craft.mExpansion;
                                 return true;
                             });
    }

    bool craftRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched) {
        if (context.mCraftRecipeSeen) {
            return false;
        }
        context.mCraftRecipeSeen = true;

        if (action.mRecipeNetworkId >= EnchantmentHelper::RECIPE_ID_BASE) {
            return craftEnchant(inventory, context, action, touched);
        }

        if (BannerRecipes::kindOf(action.mRecipeNetworkId) != BannerRecipes::Kind::None)
            return craftBannerRecipe(inventory, context, action);
        if (GridRecipes::kindOf(action.mRecipeNetworkId) != GridRecipes::Kind::None)
            return craftGridRecipe(inventory, context, action);

        if (context.mRecipeOutputs == nullptr) {
            return false;
        }

        const int32_t netId = action.mRecipeNetworkId;
        if (context.mRecipeSourceIndices == nullptr || netId <= 0 || (size_t) netId > context.mRecipeOutputs->size()
            || (size_t) netId > context.mRecipeSourceIndices->size()) {
            return false;
        }

        const ItemStack &output = (*context.mRecipeOutputs)[(size_t) netId - 1];
        if (output.isAir()) {
            return false;
        }

        const int repetitions = action.mNumberOfRequestedCrafts <= 0 ? 1 : action.mNumberOfRequestedCrafts;
        if (repetitions > 256) {
            return false;
        }

        if (action.mType == ItemStackRequestActionType::CraftRecipeAuto
            && std::any_of(context.mRequest->mActions.begin(), context.mRequest->mActions.end(),
                           [](const ItemStackRequestAction &entry) {
                               return entry.mType == ItemStackRequestActionType::Consume
                                      && isInventorySlot(entry.mSource.mContainerName.mContainer);
                           })) {
            if (output.mCount <= 0 || output.mCount > std::numeric_limits<int>::max() / 256)
                return false;
            context.mAutoCraft = true;
            context.mCraftingGridWidth = context.mCraftingTableOpen ? CraftingGrid::TABLE_WIDTH
                                                                   : CraftingGrid::SMALL_WIDTH;
            context.mCraftRepetitions = repetitions;
            context.mCraftRecipeId = netId;
            context.mCraftedRecipeOutput = output;
            context.mCraftedRecipe = true;
            context.mCreatedOutput = output;
            context.mCreatedOutput.mCount *= repetitions;
            context.mCreatedOutputActive = true;
            const size_t sourceIndex = (*context.mRecipeSourceIndices)[(size_t) netId - 1];
            if (sourceIndex < CraftingRecipeTable::getRecipeCount()) {
                const CraftingRecipeData &recipe = CraftingRecipeTable::getRecipes()[sourceIndex];
                const CraftingOutputData *results = CraftingRecipeTable::getOutputs() + recipe.mOutputOffset;
                for (uint32_t index = 1; index < recipe.mOutputCount; ++index) {
                    if (context.mCodecContext == nullptr || results[index].mCount <= 0
                        || results[index].mCount > std::numeric_limits<int>::max() / repetitions)
                        return false;
                    const CraftingOutputData &result = results[index];
                    ItemStack stack;
                    stack.mDefinition = context.mCodecContext->getItemDefinitions().getDefinition(result.mItemId);
                    if (stack.mDefinition == nullptr)
                        return false;
                    stack.mBlockDefinition = context.mCodecContext->getBlockDefinitions().getDefinition(result.mItemId);
                    stack.mCount = result.mCount * repetitions;
                    stack.mDamage = result.mDamage;
                    stack.mTag = result.mTag;
                    context.mAutoCraftAdditionalOutputs.push_back(std::move(stack));
                }
            }
            return true;
        }

        bool tableHasItems = false;
        for (const ItemStack &item: inventory.getCraftingTableContents()) {
            if (!item.isAir()) {
                tableHasItems = true;
                break;
            }
        }

        if (tableHasItems && !context.mCraftingTableOpen) {
            return false;
        }

        // the request doesn't say which grid: any item left in the 3x3 table grid means the table
        const int gridWidth = tableHasItems ? 3 : 2;
        const std::vector<ItemStack> &grid = tableHasItems ? inventory.getCraftingTableContents()
                                                           : inventory.getCraftingContents();
        CraftingRecipeMatch match;
        if (!CraftingManager::matchNetworkRecipe(grid, gridWidth, netId, *context.mRecipeOutputs,
                                                 *context.mRecipeSourceIndices, match)) {
            return false;
        }

        std::vector<int32_t> required = match.mRequiredBySlot;
        for (int32_t &count: required) {
            count *= repetitions;
        }
        for (size_t slot = 0; slot < required.size(); ++slot) {
            if (required[slot] > 0 && grid[slot].mCount < required[slot]) {
                return false;
            }
        }

        context.mCreatedOutput = output;
        context.mCreatedOutput.mCount = output.mCount * repetitions;
        context.mCreatedOutputActive = true;
        captureCraftInputs(context, grid, required, repetitions);
        context.mCraftRecipeId = netId;
        context.mCraftingMatch = std::move(match);
        context.mCraftingRequired = std::move(required);
        context.mCraftingConsumed.assign(context.mCraftingRequired.size(), 0);
        context.mCraftingGridWidth = gridWidth;
        context.mCraftingActive = true;
        // the recipe output as declared, not multiplied by the requested craft count
        context.mCraftedRecipeOutput = output;
        context.mCraftedRecipe = true;
        return true;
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

}

ItemStackResponseEntry ItemStackRequestHandler::execute(
        PlayerInventory &inventory, const ItemStackRequest &request, const std::vector<CreativeItemData> &creativeItems,
        const std::vector<ItemStack> &recipeOutputs, const std::vector<uint32_t> &recipeSourceIndices,
        bool craftingTableOpen, bool furnaceOpen, Container *openContainer, std::vector<ItemStack> *outDroppedItems,
        const PacketCodecContext *codecContext, std::vector<BundleSyncData> *outBundles, int32_t playerXpLevel,
        bool creativeMode, int32_t *outEnchantLevelsConsumed, bool anvilOpen, int32_t *outAnvilLevelsConsumed,
        bool *outAnvilUsed, const CartographyRecipes::Maps *cartographyMaps, CartographyLock *outCartographyLock,
        const std::unordered_map<int32_t, uint32_t> *stonecutterRecipes, ItemStack *outCraftedRecipeItem,
        const MerchantOffers *tradeOffers, TradeCraft *outTrade, const CraftingDataPacket *smithingRecipes,
        int32_t clientProtocol, bool grindstoneOpen, int32_t *outGrindstoneXpCost, int32_t beaconLevels,
        BeaconChoice *outBeacon, bool loomOpen, const CartographyRecipes::Maps *craftingMaps,
        CartographyExpansion *outCartographyExpansion, ServerPlayer *eventPlayer, EventBus *eventBus,
        ContainerType chemistryTable, LabTableCombine *outLabTableCombine, bool offhandParity) {
    ItemStackResponseEntry entry;
    entry.mRequestId = request.mRequestId;
    entry.mResult = RESULT_OK;

    // all-or-nothing: actions run on copies of the inventory, open container and bundle contents; nothing is written
    // back unless all succeed and the end-of-request checks pass
    PlayerInventory working = inventory;
    std::vector<TouchedSlot> touched;
    std::vector<ItemStack> localDroppedItems;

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

    // moving stacks between player slots never reads or commits the open window
    const auto withinInventory = [](const ItemStackRequestAction &action) {
        return (action.mType == ItemStackRequestActionType::Take || action.mType == ItemStackRequestActionType::Place
                || action.mType == ItemStackRequestActionType::Swap)
               && isInventorySlot(action.mSource.mContainerName.mContainer)
               && isInventorySlot(action.mDestination.mContainerName.mContainer);
    };
    if (openContainer != nullptr && !std::all_of(request.mActions.begin(), request.mActions.end(), withinInventory)) {
        const int containerSize = openContainer->getContainerSize();
        context.mContainerSlots.reserve((size_t) containerSize);
        for (int slot = 0; slot < containerSize; ++slot)
            context.mContainerSlots.push_back(openContainer->getContainerItem(slot));
    }

    for (const ItemStackRequestAction &action: request.mActions) {
        if (!applyAction(working, context, action, touched)) {
            entry.mResult = RESULT_ERROR;
            entry.mContainers.clear();
            return entry;
        }
    }

    // a craft must consume exactly the matched recipe's ingredients and take the whole output;
    // a leftover means a forged or desynced request
    if (context.mCraftingActive) {
        if (context.mCraftingRequired.size() != context.mCraftingConsumed.size()) {
            entry.mResult = RESULT_ERROR;
            return entry;
        }
        for (size_t slot = 0; slot < context.mCraftingRequired.size(); ++slot) {
            if (context.mCraftingRequired[slot] != context.mCraftingConsumed[slot]) {
                entry.mResult = RESULT_ERROR;
                entry.mContainers.clear();
                return entry;
            }
        }
    }

    if (context.mEnchantActive
        && (context.mEnchantInputConsumed != 1
            || context.mEnchantMaterialConsumed < context.mEnchantMaterialRequired)) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mAnvilActive
        && (context.mAnvilInputConsumed != context.mAnvilInputRequired
            || context.mAnvilMaterialConsumed != context.mAnvilMaterialRequired)) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mCartographyActive
        && (context.mCartographyInputConsumed != context.mCartographyInputRequired
            || context.mCartographyAdditionalConsumed != context.mCartographyAdditionalRequired)) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mStonecutterActive && context.mStonecutterInputConsumed != context.mStonecutterInputRequired) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mSmithingActive && !std::all_of(context.mSmithingConsumed.begin(), context.mSmithingConsumed.end(),
                                                 [](int count) { return count == 1; })) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mLoomActive
        && (context.mLoomConsumed[0] != context.mLoomRequired || context.mLoomConsumed[1] != context.mLoomRequired
            || context.mLoomConsumed[2] != 0)) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mGrindstoneActive
        && std::any_of(context.mGrindstoneOwed.begin(), context.mGrindstoneOwed.end(), [](bool owed) { return owed; })) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mChemistryActive
        && (context.mCompoundConsumed != context.mCompoundRequired
            || context.mReducerConsumed != context.mReducerRequired || !context.mChemistryOutputs.empty())) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    // one item pays: none, or one taken without a payment, means a forged request
    if (context.mBeaconActive ? context.mBeaconConsumed != 1 : context.mBeaconConsumed != 0) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mTradeActive && context.mTradeConsumed != context.mTradeRequired) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mCreatedOutputActive && (!context.mCreatedOutput.isAir()
        || std::any_of(context.mAutoCraftAdditionalOutputs.begin(), context.mAutoCraftAdditionalOutputs.end(),
                       [](const ItemStack &item) { return !item.isAir(); }))) {
        entry.mResult = RESULT_ERROR;
        entry.mContainers.clear();
        return entry;
    }

    if (context.mObserveCraft && context.mCraftingActive) {
        ItemStack output = context.mCraftedRecipeOutput;
        output.mCount *= context.mCraftRepetitions;
        const auto *recipe = context.mCraftingMatch.mRecipe;
        CraftItemBeforeEvent event(*eventPlayer, output, context.mCraftRepetitions, context.mCraftRecipeId,
                                   context.mCraftInputs, context.mCraftingGridWidth,
                                   recipe != nullptr ? recipe->mWidth : 0, context.mCraftSlots);
        eventBus->before().mCraftItem.emit(event);
        if (event.isCancelled()) {
            entry.mResult = RESULT_ERROR;
            return entry;
        }
    }

    if (context.mObserveEnchant && context.mEnchantActive) {
        ItemEnchantBeforeEvent event(*eventPlayer, context.mEnchantInput, context.mEnchantOutput, context.mEnchantCost,
                                     context.mEnchantRequiredLevel);
        eventBus->before().mItemEnchant.emit(event);
        if (event.isCancelled()) {
            entry.mResult = RESULT_ERROR;
            return entry;
        }
    }

    for (const std::unique_ptr<BundleView> &view: context.mBundles) {
        ItemStack *owner = findBundleOwner(working, context, view->mId, view->mOwnerContainer, view->mOwnerSlot);
        if (owner == nullptr || isBundleIdShared(working, context, view->mId)) {
            entry.mResult = RESULT_ERROR;
            entry.mContainers.clear();
            return entry;
        }

        FullContainerName ownerName;
        ownerName.mContainer = view->mOwnerContainer;
        BundleInventory::writeContents(*owner, view->mContents);
        markTouched(touched, ownerName, view->mOwnerSlot);

        if (outBundles != nullptr) {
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

    inventory = std::move(working);
    if (context.mEnchantActive)
        EnchantmentHelper::discardOptions({context.mEnchantOptionId});
    if (outDroppedItems != nullptr) {
        outDroppedItems->insert(outDroppedItems->end(), localDroppedItems.begin(), localDroppedItems.end());
    }

    if (outEnchantLevelsConsumed != nullptr)
        *outEnchantLevelsConsumed = context.mEnchantLevelsConsumed;

    if (outAnvilLevelsConsumed != nullptr)
        *outAnvilLevelsConsumed = context.mAnvilLevelsConsumed;

    if (outAnvilUsed != nullptr)
        *outAnvilUsed = context.mAnvilActive;

    if (outGrindstoneXpCost != nullptr && context.mGrindstoneActive)
        *outGrindstoneXpCost = context.mGrindstoneXpCost;

    if (outCraftedRecipeItem != nullptr && context.mCraftedRecipe)
        *outCraftedRecipeItem = context.mCraftedRecipeOutput;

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
