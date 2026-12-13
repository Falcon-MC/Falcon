#pragma once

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
#include <unordered_map>
#include <vector>

class MerchantOffers;
class CraftingDataPacket;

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

class ItemStackRequestHandler {
public:
    static const int RESULT_OK = 0;
    static const int RESULT_ERROR = 1;

    static ItemStackResponseEntry
    execute(PlayerInventory &inventory, const ItemStackRequest &request,
            const std::vector<CreativeItemData> &creativeItems, const std::vector<ItemStack> &recipeOutputs,
            const std::vector<uint32_t> &recipeSourceIndices, bool craftingTableOpen, bool furnaceOpen,
            Container *openContainer = nullptr, std::vector<ItemStack> *outDroppedItems = nullptr,
            const PacketCodecContext *codecContext = nullptr, std::vector<BundleSyncData> *outBundles = nullptr,
            int32_t playerXpLevel = 0, bool creativeMode = false, int32_t *outEnchantLevelsConsumed = nullptr,
            bool anvilOpen = false, int32_t *outAnvilLevelsConsumed = nullptr, bool *outAnvilUsed = nullptr,
            const CartographyRecipes::Maps *cartographyMaps = nullptr, CartographyLock *outCartographyLock = nullptr,
            const std::unordered_map<int32_t, uint32_t> *stonecutterRecipes = nullptr,
            ItemStack *outCraftedRecipeItem = nullptr, const MerchantOffers *tradeOffers = nullptr,
            TradeCraft *outTrade = nullptr, const CraftingDataPacket *smithingRecipes = nullptr,
            int32_t clientProtocol = 0, bool grindstoneOpen = false, int32_t *outGrindstoneXpCost = nullptr,
            int32_t beaconLevels = -1, BeaconChoice *outBeacon = nullptr, bool loomOpen = false,
            const CartographyRecipes::Maps *craftingMaps = nullptr,
            CartographyExpansion *outCartographyExpansion = nullptr, ServerPlayer *eventPlayer = nullptr,
            EventBus *eventBus = nullptr, ContainerType chemistryTable = ContainerType::None,
            LabTableCombine *outLabTableCombine = nullptr, bool offhandParity = false);
};
