#pragma once

#include "Core/Math/Vector3i.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Inventory/CartographyRecipes.h"
#include "World/Inventory/ChemistryRecipes.h"
#include "World/Inventory/CraftingManager.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/CreativeContentPacket.h"
#include "Protocol/Packets/ItemStackResponsePacket.h"
#include "Protocol/Types/ContainerType.h"
#include "Protocol/Types/ItemStackRequest.h"

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

class MerchantOffers;
class CraftingDataPacket;
class Level;

// the offer a request traded for and how many times
struct TradeCraft {
    int32_t mOfferIndex = -1;
    int32_t mCrafts = 0;
};

// what the open lab table's combine made of the items it held
struct LabTableCombine {
    bool mCombined = false;
    ChemistryRecipes::Reaction mReaction;
};

// what a paid beacon screen chose
struct BeaconChoice {
    bool mPaid = false;
    int32_t mPrimary = 0;
    int32_t mSecondary = 0;
};

class BundleSyncData {
public:
    int32_t mBundleId = 0;
    ContainerSlotType mOwnerContainer = ContainerSlotType::Unknown;
    int mOwnerSlot = 0;
    std::vector<ItemStack> mContents;
};

// one request applied atomically; the response lists the slots the client must resync;
// beaconLevels: the open beacon's pyramid, -1 while no beacon screen is open
class EventBus;
class ServerPlayer;

// every input one ItemStackRequest needs, built by the caller before execute
struct ItemStackRequestContext {
    PlayerInventory *mInventory = nullptr;
    const std::vector<CreativeItemData> *mCreativeItems = nullptr;
    const std::vector<ItemStack> *mRecipeOutputs = nullptr;
    const std::vector<uint32_t> *mRecipeSourceIndices = nullptr;
    bool mCraftingTableOpen = false;
    bool mFurnaceOpen = false;
    Container *mOpenContainer = nullptr;
    std::vector<ItemStack> *mOutDroppedItems = nullptr;
    const PacketCodecContext *mCodecContext = nullptr;
    std::vector<BundleSyncData> *mOutBundles = nullptr;
    int32_t mPlayerXpLevel = 0;
    bool mCreativeMode = false;
    int32_t *mOutEnchantLevelsConsumed = nullptr;
    bool mAnvilOpen = false;
    int32_t *mOutAnvilLevelsConsumed = nullptr;
    bool *mOutAnvilUsed = nullptr;
    const CartographyRecipes::Maps *mCartographyMaps = nullptr;
    CartographyLock *mOutCartographyLock = nullptr;
    const std::unordered_map<int32_t, uint32_t> *mStonecutterRecipes = nullptr;
    ItemStack *mOutCraftedRecipeItem = nullptr;
    int *mOutCraftGridWidth = nullptr;
    const MerchantOffers *mTradeOffers = nullptr;
    TradeCraft *mOutTrade = nullptr;
    const CraftingDataPacket *mSmithingRecipes = nullptr;
    int32_t mClientProtocol = 0;
    bool mGrindstoneOpen = false;
    int32_t *mOutGrindstoneXpCost = nullptr;
    int32_t mBeaconLevels = -1;
    BeaconChoice *mOutBeacon = nullptr;
    bool mLoomOpen = false;
    const CartographyRecipes::Maps *mCraftingMaps = nullptr;
    CartographyExpansion *mOutCartographyExpansion = nullptr;
    ServerPlayer *mEventPlayer = nullptr;
    EventBus *mEventBus = nullptr;
    ContainerType mChemistryTable = ContainerType::None;
    LabTableCombine *mOutLabTableCombine = nullptr;
    bool mOffhandParity = false;
    bool *mOutEnchantResultChanged = nullptr;
    // the result carries data the client could not predict from the recipe
    bool *mOutResultKeepsData = nullptr;
    Level *mAnvilLevel = nullptr;
    Vector3i mAnvilPosition;
    std::function<bool()> mCanCommitAfterEvent;
};

class ItemStackRequestHandler {
public:
    static const int RESULT_OK = 0;
    static const int RESULT_ERROR = 1;

    static ItemStackResponseEntry execute(ItemStackRequestContext &context, const ItemStackRequest &request);
};
