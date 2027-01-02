#pragma once

#include "Core/Math/Vector3i.h"
#include "World/Inventory/CartographyRecipes.h"
#include "World/Inventory/Container.h"
#include "World/Inventory/VirtualContainer.h"
#include "Protocol/Types/ContainerType.h"
#include "Protocol/Types/ItemStack.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <cstdint>
#include <array>
#include <utility>
#include <vector>

class NetworkIdentifier;
class PacketSender;
class ServerPlayer;
class ServerNetworkHandler;
class BlockActorStore;
class FurnaceBlockActor;
class Level;
class ContainerBlockActor;
class ServerActor;
class UpdateTradePacket;
enum class FurnaceKind : uint8_t;
enum class VirtualContainerCloseCause : uint8_t;

class InventoryManager {
public:
    enum class InventoryId : int {
        Inventory = 0,
        Offhand = 1,
        Armor = 2,
        Cursor = 3,
        CraftingInput = 4,
        CraftingTableInput = 5,
        FurnaceInput = 6
    };

    static const int CONTAINER_ID_NONE = -1;
    static const int CONTAINER_ID_INVENTORY = 0;
    static const int CONTAINER_ID_FIRST = 1;
    static const int CONTAINER_ID_LAST = 100;
    static const int CONTAINER_ID_OFFHAND = 119;
    static const int CONTAINER_ID_ARMOR = 120;
    static const int CONTAINER_ID_UI = 124;
    static constexpr int CONTAINER_ID_REGISTRY = 125;

    static const int UI_SLOT_CURSOR = 0;

    // the one open screen: the game shows a single window at a time, the virtual container runs its own protocol
    enum class WindowKind : int {
        None,
        MainInventory,
        CraftingTable,
        Anvil,
        BlockContainer,
        Trade,
        Furnace
    };

    // item stack requests one player runs in a tick: each one works on a copy of the inventory and of the open
    // container, far more than a client sends even after a stall
    static constexpr int MAX_REQUESTS_PER_TICK = 32;

    InventoryManager();

    void attach(ServerPlayer *player, ServerNetworkHandler *owner);

    void syncAll();

    void syncContents(InventoryId inventory);

    void syncSlot(InventoryId inventory, int slot);

    void syncBundle(const ItemStack &bundle, int32_t bundleId, const std::vector<ItemStack> &contents);

    void syncBundles();

    void syncSelectedHotbarSlot();

    void onClientSelectHotbarSlot(int slot);

    void onClientOpenMainInventory();

    bool onClientOpenCraftingTable(const Vector3i &position);

    bool onClientOpenFurnace(const Vector3i &position, FurnaceKind kind, ContainerType type);

    bool onClientOpenAnvil(const Vector3i &position);

    bool isAnvilOpen() const;

    bool onClientOpenCartography(const Vector3i &position);

    bool isCartographyOpen() const;

    bool onClientOpenGrindstone(const Vector3i &position);
    bool isGrindstoneOpen() const;
    bool isGrindstoneOpenIn(const Level &level) const;
    void syncGrindstoneInputs();

    bool onClientOpenLoom(const Vector3i &position);
    bool isLoomOpen() const;
    bool isLoomOpenIn(const Level &level) const;
    void syncLoomInputs();

    // the compound creator, element constructor or material reducer screen; the lab table holds its items in its
    // block and opens as a container
    bool onClientOpenChemistryTable(ContainerType type, const Vector3i &position);
    bool isChemistryTableOpen() const;
    // ContainerType::None while no such screen is open
    ContainerType getOpenChemistryTable() const;

    bool onClientOpenSmithing(const Vector3i &position);
    bool isSmithingOpen() const;
    void syncSmithingInputs();

    bool onClientOpenStonecutter(const Vector3i &position);

    bool isStonecutterOpen() const;

    int getStonecutterWindowId() const {
        return isStonecutterOpen() ? mWindowId : CONTAINER_ID_NONE;
    }

    // index into StonecutterRecipes::validRecipes of the input
    int32_t getStonecutterSelectedRecipe() const {
        return mStonecutterSelectedRecipe;
    }

    // the server's choice: the client is told
    void setStonecutterSelectedRecipe(int32_t index);

    void onClientSelectStonecutterRecipe(int containerId, int32_t index);

    void syncStonecutterInput();

    // the copy id a MapCreateLockedCopyPacket asked for, kept until the table locks a map
    void setClientMapLock(const CartographyLock &lock) {
        mClientMapLock = lock;
    }

    const CartographyLock &getClientMapLock() const {
        return mClientMapLock;
    }

    const Vector3i &getAnvilPosition() const;

    bool isWorkbenchOpenIn(const Level &level) const;

    bool openContainer(ContainerType type, const Vector3i &position);

    bool isCraftingTableOpen() const {
        return mWindowKind == WindowKind::CraftingTable;
    }

    bool isCraftingTableOpenIn(const Level &level) const {
        return isCraftingTableOpen() && mCraftingTableLevel == &level;
    }

    const Vector3i &getCraftingTablePosition() const {
        return mCraftingTablePosition;
    }

    bool isFurnaceOpen() const {
        return mWindowKind == WindowKind::Furnace;
    }

    int getCraftingTableWindowId() const {
        return mWindowKind == WindowKind::CraftingTable ? mWindowId : CONTAINER_ID_NONE;
    }

    int getFurnaceWindowId() const {
        return mWindowKind == WindowKind::Furnace ? mWindowId : CONTAINER_ID_NONE;
    }

    const Vector3i &getFurnacePosition() const {
        return mFurnacePosition;
    }

    FurnaceKind getFurnaceKind() const {
        return mFurnaceKind;
    }

    ContainerType getFurnaceContainerType() const {
        return mFurnaceContainerType;
    }

    void tickFurnace(ServerNetworkHandler &owner);

    // closes the screen of a container that is no longer there
    void tickContainer(ServerNetworkHandler &owner);

    // the furnace of the open window; nullptr once it is gone or the player left its world
    FurnaceBlockActor *getOpenFurnace() const;

    void loadFurnaceView();

    void storeFurnaceView(ServerNetworkHandler &owner);

    static void tickStoredFurnace(ServerNetworkHandler &owner, FurnaceBlockActor &furnace);

    static int getFuelTime(const ItemStack &item);

    static void onFurnaceBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position);

    bool onClientOpenChest(const Vector3i &position);

    bool onClientOpenBlockContainer(const Vector3i &position, ContainerType type);

    // a ContainerOpenPacket naming the actor; false while another window is open or it has no container
    bool openEntityContainer(ServerActor &actor, ContainerType type);

    // a plugin's container, drawn from a block or an actor the client knows: no block actor holds it. The window id,
    // CONTAINER_ID_NONE while another window is open; onClosed runs once it closes
    int openPluginWindow(std::shared_ptr<Container> container, ContainerType type, const Vector3i &position,
                         int64_t actorId, std::function<void(int)> onClosed);

    // a chest style screen onto a virtual container, refused as the game refuses it; title replaces the container's
    // own; onClosed runs once the screen is gone, after the client closed it unless the player left
    VirtualContainerOpenResult openVirtualContainer(std::shared_ptr<VirtualContainer> container,
                                                   std::function<void(VirtualContainerCloseReason)> onClosed,
                                                   const std::optional<std::string> &title = std::nullopt);

    // asks the client to close the virtual container screen; false without one, or while it is already closing
    bool closeVirtualContainer(VirtualContainerCloseReason reason);

    // the client closed the screen of that session, by itself or as the server asked
    bool hasVirtualSession(uint64_t sessionId) const {
        return mVirtualContainer != nullptr && mVirtualSessionId == sessionId;
    }

    void onClientCloseVirtualContainer(uint64_t sessionId, VirtualContainerCloseCause cause);

    // the virtual container whose screen is open or closing, null without one
    VirtualContainer *getVirtualContainer() const {
        return mVirtualContainer.get();
    }

    // the open screen's container, kept alive while a request runs through it; null while it closes
    std::shared_ptr<VirtualContainer> getOpenVirtualContainer() const {
        return mVirtualClosing ? nullptr : mVirtualContainer;
    }

    // the screen shows the contents again after something other than this player changed them
    void refreshVirtualContainer();

    // the plugin window with that id, nullptr once it closed
    Container *getPluginWindow(int windowId);

    // resends the plugin window after the plugin changed a slot
    void refreshPluginWindow();

    // the trade screen opens from UpdateTradePacket alone, no ContainerOpenPacket
    bool openTrade(int64_t traderId, UpdateTradePacket &packet);

    bool isTradeOpen() const {
        return mWindowKind == WindowKind::Trade;
    }

    // the trader of the open trade screen, -1 for none
    int64_t getTradeActorId() const {
        return isTradeOpen() ? mTradeActorId : -1;
    }

    // the actor whose container is open, -1 for a block container or none
    int64_t getContainerActorId() const {
        return mContainerActorId;
    }

    bool isContainerOpen() const {
        return mWindowKind == WindowKind::BlockContainer;
    }

    // a plugin window belongs to no world
    bool isContainerOpenIn(const Level &level) const {
        return isContainerOpen() && (mPluginWindow != nullptr || mContainerLevel == &level);
    }

    int getContainerWindowId() const {
        return mWindowKind == WindowKind::BlockContainer ? mWindowId : CONTAINER_ID_NONE;
    }

    const Vector3i &getContainerPosition() const {
        return mContainerPosition;
    }

    ContainerType getCurrentWindowType() const {
        return mCurrentWindowType;
    }

    // containers and pickups linked to this inventory since the last save
    const std::vector<std::pair<const Level *, int64_t>> &getTouchedColumns() const {
        return mTouchedColumns;
    }

    void clearTouchedColumns() {
        mTouchedColumns.clear();
    }

    void touchColumn(const Vector3i &position);

    // false once this tick's requests are spent
    bool takeRequestBudget(int64_t tick);

    bool refreshEnchantInput(const ItemStack &current);

    // the options last sent to this player: the only ones it may take, and the earlier ones are dropped
    void setEnchantOptions(std::vector<int32_t> enchantNetIds);

    // false for another player's option, and once the item the options were rolled for left the table
    bool offersEnchant(int32_t enchantNetId, const ItemStack &input) const;

    void clearEnchantOptions();

    void syncRepairInputs();

    // kept until the player enchants: taking the item out and back offers the same options
    int32_t getEnchantSeed() const {
        return mEnchantSeed;
    }

    void rerollEnchantSeed();

    Container *getContainer();

    // the open window's content, when the container changed since this player was last told
    void flushOpenContainer();

    // the open window's content, changed or not: the client may show what the server refused
    void sendOpenContainer();

    // whether this player was told of everything the open container holds
    bool isOpenContainerSynced();

    void markOpenContainerSynced();

    void syncCraftingTableState(const std::vector<ItemStack> &recipeOutputs,
                                const std::vector<uint32_t> &recipeSourceIndices);

    void syncCraftingPreview(const std::vector<ItemStack> &recipeOutputs,
                             const std::vector<uint32_t> &recipeSourceIndices);

    void onCurrentWindowRemove();

    void onClientRemoveWindow(int windowId);

    // the player left: every open window closes now, no ContainerClose will come
    void closeAllWindows();

    int getCurrentWindowId() const {
        return mWindowId != CONTAINER_ID_NONE ? mWindowId : mLastInventoryNetworkId;
    }

private:
    struct BlockWindow {
        Level *mLevel;
        Vector3i mPosition;
    };

    struct BlockScreen {
        BlockWindow mBlock;
        int mWindowId;
        ContainerType mType;
    };

    void _finishVirtualContainer(VirtualContainerCloseReason reason);

    int _getNewWindowId();

    bool _allowPluginOpen(const Vector3i &position);

    int _beginBlockWindow(WindowKind kind, ContainerType type, const Vector3i &position);

    std::optional<BlockWindow> _closeCurrentWindow(bool serverInitiated);

    void _notifyBlockWindowClosed(const BlockWindow &window);

    // one window at a time, and none while the client still has to confirm a close
    bool _hasOpenWindow() const;

    // the crafting table keeps nothing: what its grid held goes back to the player
    void _returnCraftingTableItems();


    int _getWindowId(InventoryId inventory) const;

    int _getSize(InventoryId inventory) const;

    void _animateBlockContainer(const Vector3i &position, bool open, const char *openSound, const char *closeSound,
                                int32_t openData = 2);

    void _animateBarrel(const Vector3i &position, bool open);

    void _closeBlockContainer();

    void _closeAnvil();

    void _closeTrade();

    void _returnToInventory(ItemStack item);

    bool _openWorkbench(ContainerType type, const Vector3i &position);

    void _sendContentPackets(int containerId, const Container &container);

    void _closeContainerWindow();

    void _sendContentPackets(int containerId, InventoryId inventory);

    void _sendSlotPackets(int containerId, int netSlot, InventoryId inventory, int slot);

    void _sendOutputPacket(const ItemStack &item);

    void _storeFurnaceState(bool clearLocal);

    static void _releaseFurnaceExperience(ServerNetworkHandler &owner, FurnaceBlockActor &furnace);

    // the player's level: any container they open lives there
    BlockActorStore *_blockActors() const;

    ServerPlayer *mPlayer;
    PacketSender *mSender;
    ServerNetworkHandler *mOwner = nullptr;
    int mLastInventoryNetworkId;
    ContainerType mCurrentWindowType;
    int mWindowId = CONTAINER_ID_NONE;
    WindowKind mWindowKind = WindowKind::None;
    Vector3i mCraftingTablePosition;
    const Level *mCraftingTableLevel = nullptr;
    ContainerType mAnvilWindowType = ContainerType::Anvil;
    Vector3i mAnvilPosition;
    // the world the workbench window was opened in
    const Level *mWorkbenchLevel = nullptr;
    CartographyLock mClientMapLock;
    int32_t mStonecutterSelectedRecipe = 0;
    Vector3i mContainerPosition;
    // the world a block container was opened in: the same position in another one is another block
    const Level *mContainerLevel = nullptr;
    // the container this player was last sent, and its revision then; only compared, never read through
    const Container *mSyncedContainer = nullptr;
    uint64_t mSyncedRevision = 0;
    int64_t mContainerActorId = -1;
    std::shared_ptr<Container> mPluginWindow;
    std::function<void(int)> mPluginWindowClosed;
    int64_t mTradeActorId = -1;
    std::vector<std::pair<const Level *, int64_t>> mTouchedColumns;
    std::string mEnchantInputId;
    int32_t mEnchantInputCount = 0;
    int32_t mEnchantInputDamage = 0;
    Tag mEnchantInputTag;
    int32_t mEnchantSeed = 0;
    std::vector<int32_t> mEnchantOptionIds;
    Vector3i mFurnacePosition;
    const Level *mFurnaceLevel = nullptr;
    FurnaceKind mFurnaceKind;
    ContainerType mFurnaceContainerType;
    int mFurnaceBurnTime;
    int mFurnaceMaxBurnTime;
    int mFurnaceCookTime;
    std::array<ItemStack, 3> mFurnaceObservedItems;
    int mClientSelectedHotbarSlot;
    bool mHasPendingCloseWindow;
    int mPendingCloseWindowId;
    bool mHasPendingOpenMainInventory;
    bool mOpeningBlockWindow = false;
    bool mClosingWindow = false;
    bool mClosingAllWindows = false;
    std::optional<BlockWindow> mBlockWindow;
    std::vector<BlockScreen> mBlockScreens;
    std::shared_ptr<VirtualContainer> mVirtualContainer;
    std::function<void(VirtualContainerCloseReason)> mVirtualClosed;
    int mVirtualWindowId = CONTAINER_ID_NONE;
    // the game numbers the screens it opens for a player from 1
    uint64_t mVirtualSessionId = 0;
    bool mVirtualClosing = false;
    VirtualContainerCloseReason mVirtualCloseReason = VirtualContainerCloseReason::ServerClosed;
    int64_t mRequestBudgetTick = -1;
    int mRequestsThisTick = 0;
};
