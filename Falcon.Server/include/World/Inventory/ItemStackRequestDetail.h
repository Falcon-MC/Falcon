#pragma once

// shared internals of the item stack request actions, split across the ItemStackRequest*.cpp files

#include "World/Inventory/ItemStackRequestHandler.h"

#include "Protocol/Packets/CraftingDataPacket.h"

#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace ItemStackRequests {

    using ItemCounts = std::map<std::pair<std::string, int32_t>, int32_t>;

    inline bool isTradeSlot(ContainerSlotType container) {
        return container == ContainerSlotType::Trade2Ingredient1 || container == ContainerSlotType::Trade2Ingredient2
               || container == ContainerSlotType::TradeIngredient1 || container == ContainerSlotType::TradeIngredient2;
    }

    inline bool isInventorySlot(ContainerSlotType container) {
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
        // an automatic craft only shows its items when it consumes them: the one whose data the result keeps, and
        // that data for each result still to take
        const char *mKeptIngredient = nullptr;
        std::vector<Tag> mKeptData;
        bool mResultKeepsData = false;
        bool mObserveCraft = false;
        bool mObserveEnchant = false;
        bool mObserveAnvil = false;
        int mCraftRepetitions = 1;
        int mCraftRecipeId = 0;
        std::vector<ItemStack> mCraftInputs;
        std::vector<std::pair<int32_t, int32_t>> mCraftSlots;
        ItemStack mEnchantInput;
        ItemStack mEnchantOutput;
        const ItemStack *mEnchantReplacement = nullptr;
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

    bool isTradeSlot(ContainerSlotType container);
    bool isInventorySlot(ContainerSlotType container);
    ItemStack *findBundleOwner(PlayerInventory &inventory, RequestContext &context, int32_t bundleId,
                               ContainerSlotType &outContainer, int &outSlot);
    bool isBundleIdShared(PlayerInventory &inventory, const RequestContext &context, int32_t bundleId);
    BundleView *resolveBundle(PlayerInventory &inventory, RequestContext &context, int32_t bundleId);
    ItemStack *resolveSlot(PlayerInventory &inventory, RequestContext &context, const FullContainerName &name,
                           int slot);
    int craftingSlotIndex(ContainerSlotType container, int slot, int gridWidth);
    bool sameContainerName(const FullContainerName &left, const FullContainerName &right);
    void markTouched(std::vector<TouchedSlot> &touched, const FullContainerName &name, int slot);
    void appendResponseSlot(std::vector<ItemStackResponseContainer> &containers, const FullContainerName &container,
                            int slot, const ItemStack &item);
    bool acceptsBundleWeight(RequestContext &context, const BundleView &view, const std::vector<ItemStack> &projected);
    bool checkBundleCapacity(PlayerInventory &inventory, RequestContext &context, const FullContainerName &destination,
                             int slot, const ItemStack &source, int count);
    bool checkBundleSwap(PlayerInventory &inventory, RequestContext &context, const FullContainerName &destination,
                         int slot, const ItemStack &incoming);
    bool matchesSmithingIngredient(const ItemStack &item, const RecipeIngredientEntry &ingredient);
    bool acceptsInSmithingSlot(const RequestContext &context, ContainerSlotType container, const ItemStack &item);
    bool isEnchantingMaterial(const ItemStack &item);
    bool acceptsInOpenContainer(const RequestContext &context, const ItemStack *slot, const ItemStack &item,
                                int count = -1);
    bool consumeTradeItem(RequestContext &context, ContainerSlotType container, const ItemStack &item, int count);

    // the actions and station crafts applyAction dispatches to
    bool moveItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                   std::vector<TouchedSlot> &touched);
    bool swapItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                   std::vector<TouchedSlot> &touched);
    bool removeItems(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched, bool dropped = false);
    // the results take the data of the items being dyed, one each in the order they are consumed
    void keepItemData(RequestContext &context, const ItemStack &ingredient, int count);
    bool createCreativeItem(RequestContext &context, const ItemStackRequestAction &action);
    bool craftEnchant(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                      std::vector<TouchedSlot> &touched);
    bool craftGrindstone(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool craftAnvil(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool craftCartography(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool craftTrade(RequestContext &context, const ItemStackRequestAction &action);
    bool craftSmithing(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool craftStonecutter(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool craftLoom(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool handleAutoCraftAction(RequestContext &context, const ItemStackRequestAction &action);
    bool craftChemistry(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action);
    bool combineLabTable(RequestContext &context, std::vector<TouchedSlot> &touched);
    bool craftRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched);
    bool isBoundArmor(PlayerInventory &inventory, RequestContext &context, const FullContainerName &name, int slot);
    bool isLocked(PlayerInventory &inventory, RequestContext &context, const FullContainerName &name, int slot);
    bool rejectedByLock(PlayerInventory &inventory, RequestContext &context, const FullContainerName &source,
                        int sourceSlot, const FullContainerName &destination);
    bool rejectedByOffhand(PlayerInventory &inventory, RequestContext &context, const FullContainerName &destination,
                           const FullContainerName &source, int sourceSlot);
    bool rejectedByPendingCraft(const RequestContext &context, const ItemStackRequestAction &action);
    bool payBeacon(RequestContext &context, const ItemStackRequestAction &action);
}
