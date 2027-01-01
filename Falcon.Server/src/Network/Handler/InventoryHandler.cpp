#include "Network/Handler/InventoryHandler.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Event/EventBus.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Item/ItemProperties.h"
#include "World/Item/SpearItem.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/TridentItem.h"
#include "World/Item/VanillaItems.h"
#include "World/Inventory/CraftingManager.h"
#include "World/Level/Block/Inventory/CraftingTableInventory.h"
#include "World/Level/Block/Inventory/FurnaceInventory.h"
#include "World/Inventory/BundleInventory.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Inventory/TemporaryContainer.h"
#include "World/Item/ItemData.h"
#include "World/Item/MapItem.h"
#include "World/Item/PackShooter.h"
#include "World/Level/Block/Actor/BeaconBlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/AnvilBlock.h"
#include "World/Level/Block/CartographyTableBlock.h"
#include "World/Level/Block/CraftingTableBlock.h"
#include "World/Level/Block/ChemistryTableBlock.h"
#include "World/Level/Block/StonecutterBlock.h"
#include "World/Level/Block/SmithingTableBlock.h"
#include "World/Level/Block/GrindstoneBlock.h"
#include "World/Level/Block/LoomBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Item/EnchantmentHelper.h"
#include "Protocol/Packets/PlayerEnchantOptionsPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Network/Handler/BadPacketHandler.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InteractionSight.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/PlayerAccess.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/CraftingEventPacket.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/ItemStackResponsePacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/MobArmorEquipmentPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/PlayerHotbarPacket.h"
#include "Protocol/Types/ContainerSlotType.h"
#include "Protocol/Types/InventoryActionData.h"
#include "Protocol/Types/InventorySource.h"

#include <algorithm>
#include <random>
#include <string>
#include <utility>

namespace {
    void returnToInventory(ServerPlayer &player, ItemStack &item) {
        std::vector<int> touchedSlots;
        item.mCount = player.getInventory().addItemPartial(item, touchedSlots);
        if (item.mCount <= 0)
            item = ItemStack::air();

        for (int slot: touchedSlots)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
    }

    // what no longer fits is thrown, as when any other station is closed: nothing shows it once the screen is gone
    void returnOrThrow(ServerNetworkHandler &owner, ServerPlayer &player, ItemStack item) {
        returnToInventory(player, item);
        if (!item.isAir())
            owner._throwItem(player, item);
    }

    // ServerPlayer::attackActor bounds a hit the same way
    const float ENTITY_INTERACT_REACH = 8.0f;

    // LecternHandler's widest reach, as a safety bound: reach is checked when a window opens, and a player
    // who then leaves must not keep the container
    const float OPEN_CONTAINER_REACH = 14.0f;

    bool withinContainerReach(const ServerPlayer &player, const Vector3f &center) {
        const Vector3f &from = player.getPosition();
        const float dx = from.x - center.x, dy = from.y - center.y, dz = from.z - center.z;
        return dx * dx + dy * dy + dz * dz <= OPEN_CONTAINER_REACH * OPEN_CONTAINER_REACH;
    }

    // the block of the workstation a player opened, air once its chunk left memory: a read would load it back
    const BlockState &workstationBlock(Level &level, const Vector3i &position) {
        static const BlockState unloaded;
        const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
        return state != nullptr ? *state : unloaded;
    }

    // the same bound as opening the window: a mount walks off with it open
    bool hasLeftOpenMount(ServerNetworkHandler &owner, ServerPlayer &player) {
        InventoryManager &manager = player.getInventoryManager();
        if (!manager.isContainerOpen() || manager.getPluginWindow(manager.getCurrentWindowId()) != nullptr)
            return false;
        const auto *mount = dynamic_cast<const MobActor *>(owner.getActor(manager.getContainerActorId()));
        return mount != nullptr
               && (!mount->sharesLevelWith(player)
                   || mount->distanceSquaredTo(player) > ENTITY_INTERACT_REACH * ENTITY_INTERACT_REACH);
    }

    bool hasLeftOpenContainer(ServerNetworkHandler &owner, ServerPlayer &player) {
        InventoryManager &manager = player.getInventoryManager();
        if (!manager.isContainerOpen())
            return false;

        // the same position in another world is another block
        if (!manager.isContainerOpenIn(owner.getLevelFor(player)))
            return true;

        if (manager.getContainerActorId() != -1) {
            const ServerActor *actor = owner.getActor(manager.getContainerActorId());
            return actor != nullptr
                   && (!actor->sharesLevelWith(player) || !withinContainerReach(player, actor->getPosition()));
        }

        const Vector3i &position = manager.getContainerPosition();
        return !withinContainerReach(
                player, Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f));
    }

    bool isEnchantingSlot(ContainerSlotType type) {
        return type == ContainerSlotType::EnchantingInput || type == ContainerSlotType::EnchantingMaterial;
    }

    bool isEnchantCraft(const ItemStackRequestAction &action) {
        return (action.mType == ItemStackRequestActionType::CraftRecipe
                || action.mType == ItemStackRequestActionType::CraftRecipeAuto)
               && action.mRecipeNetworkId >= EnchantmentHelper::RECIPE_ID_BASE;
    }

    bool usesEnchantingTable(const ItemStackRequestAction &action) {
        if (isEnchantingSlot(action.mSource.mContainerName.mContainer)
            || isEnchantingSlot(action.mDestination.mContainerName.mContainer))
            return true;

        return isEnchantCraft(action);
    }

    bool craftsEnchant(const ItemStackRequest &request) {
        for (const ItemStackRequestAction &action: request.mActions) {
            if (isEnchantCraft(action))
                return true;
        }
        return false;
    }

    // an option belongs to the player it was sent to and to the item then in the table: not another player's
    // net id, nor an item swapped in by an earlier action of the same request
    bool takesForeignEnchant(const InventoryManager &manager, const PlayerInventory &inventory,
                             const ItemStackRequest &request) {
        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::EnchantingInput, 0);
        bool inputMoved = false;
        for (const ItemStackRequestAction &action: request.mActions) {
            if (isEnchantCraft(action)
                && (inputMoved || input == nullptr || !manager.offersEnchant(action.mRecipeNetworkId, *input)))
                return true;

            if (action.mSource.mContainerName.mContainer == ContainerSlotType::EnchantingInput
                || action.mDestination.mContainerName.mContainer == ContainerSlotType::EnchantingInput)
                inputMoved = true;
        }
        return false;
    }

    // the enchanting table's two slots and the beacon's payment live in the player inventory: nothing else gives
    // them back
    bool returnScreenItems(ServerNetworkHandler &owner, ServerPlayer &player) {
        bool returned = false;
        const std::pair<ContainerSlotType, int> slots[] = {
                {ContainerSlotType::EnchantingInput, 0},
                {ContainerSlotType::EnchantingMaterial, 0},
                {ContainerSlotType::BeaconPayment, PlayerInventory::BEACON_PAYMENT_NETWORK_SLOT}};
        for (const auto &[type, index]: slots) {
            ItemStack *slot = player.getInventory().resolveSlot(type, index);
            if (slot == nullptr || slot->isAir())
                continue;

            ItemStack item = *slot;
            *slot = ItemStack::air();
            returnOrThrow(owner, player, std::move(item));
            returned = true;
        }
        return returned;
    }

    bool allowRequest(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStackRequest &request) {
        EventSignal<InventoryRequestBeforeEvent> &requested = owner.getEventBus().before().mInventoryRequest;
        if (!requested.hasSubscribers())
            return true;

        InventoryRequestBeforeEvent event(player, request);
        requested.emit(event);
        return !event.isCancelled();
    }

    void playBundleSounds(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStackRequest &request,
                          bool succeeded) {
        bool inserted = false;
        bool removed = false;

        for (const ItemStackRequestAction &action: request.mActions) {
            if (action.mDestination.mContainerName.mContainer == ContainerSlotType::DynamicContainer)
                inserted = true;
            if (action.mSource.mContainerName.mContainer == ContainerSlotType::DynamicContainer)
                removed = true;
        }

        if (!inserted && !removed)
            return;

        Level &level = owner.getLevelFor(player);
        if (!succeeded) {
            if (inserted)
                owner.playLevelSound(level, LevelSoundEvent::BUNDLE_INSERT_FAIL, player.getPosition(),
                                     "minecraft:player");
            return;
        }

        if (inserted)
            owner.playLevelSound(level, LevelSoundEvent::BUNDLE_INSERT, player.getPosition(), "minecraft:player");
        else
            owner.playLevelSound(level, LevelSoundEvent::BUNDLE_REMOVE_ONE, player.getPosition(), "minecraft:player");
    }
}

void InventoryHandler::sendInventory(ServerNetworkHandler &owner, ServerPlayer &player) {
    std::vector<int> preparedSlots;
    BundleInventory::prepareBundleIds(player.getInventory(), preparedSlots);

    player.getInventoryManager().syncAll();
    if (player.getInventoryManager().isCraftingTableOpen()) {
        player.getInventoryManager().syncCraftingTableState(owner.getRecipeOutputs(), owner.getRecipeSourceIndices());
    } else {
        player.getInventoryManager().syncCraftingPreview(owner.getRecipeOutputs(), owner.getRecipeSourceIndices());
    }
    player.getInventoryManager().syncSelectedHotbarSlot();
    sendArmorContent(owner, player);
    sendOffhandContent(owner, player);
    sendHeldItem(owner, player);
}

namespace {
    // hidden armor reappears this long after a hit
    const int64_t ARMOR_REVEAL_TICKS = 100;

    bool isArmorShown(ServerNetworkHandler &owner, const ServerPlayer &player) {
        return !player.isArmorHidden() || player.getArmorRevealEndTick() != 0
               || !owner.getWorldFor(player).getOverworld().getGameRules().getBool("invisiblearmor");
    }

    // elytra, heads and carved pumpkins give no armor points: they stay visible
    ItemStack shownArmorPiece(const ItemStack &item, bool armorShown) {
        if (armorShown || item.isAir() || item.mDefinition == nullptr)
            return item;
        const ItemData *data = ItemDataTable::find(item.mDefinition->getIdentifier());
        return data != nullptr && data->mArmorPoints > 0 ? ItemStack::air() : item;
    }
}

void InventoryHandler::fillArmorEquipment(ServerNetworkHandler &owner, ServerPlayer &player,
                                          MobArmorEquipmentPacket &packet) {
    const PlayerInventory &inventory = player.getInventory();
    const bool shown = isArmorShown(owner, player);

    packet.mRuntimeActorId = (int64_t) player.getRuntimeId();
    packet.mHelmet = shownArmorPiece(inventory.getArmor(PlayerInventory::ARMOR_HEAD), shown);
    packet.mChestplate = shownArmorPiece(inventory.getArmor(PlayerInventory::ARMOR_TORSO), shown);
    packet.mLeggings = shownArmorPiece(inventory.getArmor(PlayerInventory::ARMOR_LEGS), shown);
    packet.mBoots = shownArmorPiece(inventory.getArmor(PlayerInventory::ARMOR_FEET), shown);
    packet.mBody = inventory.getBodyArmor();
}

void InventoryHandler::setArmorHidden(ServerNetworkHandler &owner, ServerPlayer &player, bool hidden) {
    if (player.isArmorHidden() == hidden)
        return;

    player.setArmorHidden(hidden);
    player.setArmorRevealEndTick(0);
    sendArmorContent(owner, player);
}

void InventoryHandler::revealHiddenArmor(ServerNetworkHandler &owner, ServerPlayer &player) {
    const bool wasShown = isArmorShown(owner, player);
    if (!player.isArmorHidden())
        return;

    player.setArmorRevealEndTick(owner.getCurrentTick() + ARMOR_REVEAL_TICKS);
    if (!wasShown)
        sendArmorContent(owner, player);
}

void InventoryHandler::tickHiddenArmor(ServerNetworkHandler &owner, ServerPlayer &player) {
    const int64_t end = player.getArmorRevealEndTick();
    if (end == 0 || owner.getCurrentTick() < end)
        return;

    player.setArmorRevealEndTick(0);
    sendArmorContent(owner, player);
}

void InventoryHandler::sendArmorContent(ServerNetworkHandler &owner, ServerPlayer &player) {
    MobArmorEquipmentPacket equipment;
    fillArmorEquipment(owner, player, equipment);

    owner.sendToPlayerViewers(player, equipment, false);
}

ActiveHandScope::ActiveHandScope(ServerNetworkHandler &owner, ServerPlayer &player, HandSlot hand, bool sync) :
    mOwner(owner), mPlayer(player), mOffhand(hand == HandSlot::OffHand), mSync(sync) {
    if (mOffhand)
        mPlayer.getInventory().setOffhandActive(true);
}

ActiveHandScope::~ActiveHandScope() {
    if (!mOffhand)
        return;
    mPlayer.getInventory().setOffhandActive(false);
    if (!mSync)
        return;
    mPlayer.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
    InventoryHandler::sendOffhandContent(mOwner, mPlayer);
}

bool InventoryHandler::hasOffhandParity(ServerNetworkHandler &owner, const ServerPlayer &player) {
    return player.getCodec() != nullptr && player.getCodec()->getCapabilities().mTransactionHandOnEveryUse
           && owner.getLevelFor(player).hasExperiment("offhand_parity");
}

void InventoryHandler::swapOffhand(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.isSpawned() || player.isDead() || player.isSpectator())
        return;

    PlayerInventory &inventory = player.getInventory();
    const bool locked = ItemProperties::getLockMode(inventory.getItemInHand()) == ItemLockMode::LockInSlot
                        || ItemProperties::getLockMode(inventory.getOffhand()) == ItemLockMode::LockInSlot;
    if (!locked && (hasOffhandParity(owner, player) || ItemProperties::allowsOffhand(inventory.getItemInHand())))
        inventory.swapOffhand();
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
    sendHeldItem(owner, player);
    sendOffhandContent(owner, player);
}

void InventoryHandler::sendOffhandContent(ServerNetworkHandler &owner, ServerPlayer &player) {
    const ItemStack &offhand = player.getInventory().getOffhand();

    MobEquipmentPacket equipment;
    equipment.mRuntimeActorId = (int64_t) player.getRuntimeId();
    equipment.mItem = offhand;
    equipment.mInventorySlot = PlayerInventory::OFFHAND_NETWORK_SLOT;
    equipment.mHotbarSlot = PlayerInventory::OFFHAND_NETWORK_SLOT;
    equipment.mContainerId = PlayerInventory::CONTAINER_ID_OFFHAND;

    owner.sendToPlayerViewers(player, equipment, true);
}

namespace {
    void broadcastHeldItem(ServerNetworkHandler &owner, ServerPlayer &player) {
        const PlayerInventory &inventory = player.getInventory();
        const int selected = inventory.getSelectedSlot();

        MobEquipmentPacket equipment;
        equipment.mRuntimeActorId = (int64_t) player.getRuntimeId();
        equipment.mItem = inventory.getItemInHand();
        equipment.mInventorySlot = selected;
        equipment.mHotbarSlot = selected;
        equipment.mContainerId = PlayerInventory::CONTAINER_ID_INVENTORY;

        owner.sendToPlayerViewers(player, equipment, false);
    }
}

void InventoryHandler::sendHeldItem(ServerNetworkHandler &owner, ServerPlayer &player) {
    player.getInventoryManager().syncSelectedHotbarSlot();
    broadcastHeldItem(owner, player);
}

void InventoryHandler::tickHeldItem(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (player.takeHeldItemChanged())
        broadcastHeldItem(owner, player);
}

void InventoryHandler::handleMobEquipment(ServerNetworkHandler &owner, ServerPlayer &player,
                                          const MobEquipmentPacket &packet) {
    if (packet.mContainerId == PlayerInventory::CONTAINER_ID_INVENTORY)
        selectHotbarSlot(owner, player, packet.mHotbarSlot, true);
}

void InventoryHandler::selectHotbarSlot(ServerNetworkHandler &owner, ServerPlayer &player, int32_t slot,
                                        bool fromClient) {
    PlayerInventory &inventory = player.getInventory();

    if (slot != inventory.getSelectedSlot() && slot >= 0 && slot < PlayerInventory::HOTBAR_SIZE) {
        EventSignal<PlayerItemHeldBeforeEvent> &held = owner.getEventBus().before().mPlayerItemHeld;
        if (held.hasSubscribers()) {
            const ItemStack nextItem = inventory.getItem(slot);
            PlayerItemHeldBeforeEvent heldEvent(player, inventory.getSelectedSlot(), slot, nextItem);
            held.emit(heldEvent);
            if (heldEvent.isCancelled()) {
                if (fromClient) {
                    player.getInventoryManager().onClientSelectHotbarSlot(slot);
                    sendHeldItem(owner, player);
                }
                return;
            }
        }
    }

    if (fromClient)
        player.getInventoryManager().onClientSelectHotbarSlot(slot);
    const int previousSlot = inventory.getSelectedSlot();
    inventory.setSelectedSlot(slot);

    const int selectedSlot = inventory.getSelectedSlot();
    auto &changed = owner.getEventBus().after().mPlayerHotbarSelectedSlotChange;
    if (previousSlot != selectedSlot && changed.hasSubscribers()) {
        const ItemStack &held = inventory.getItem(selectedSlot);
        PlayerHotbarSelectedSlotChangeAfterEvent event(
                player, selectedSlot, previousSlot, held.isAir() ? "minecraft:air" : held.mDefinition->getIdentifier());
        changed.emit(event);
    }

    // the client also reports a new item in the same slot
    if (fromClient)
        player.markHeldItemChanged();
    else
        sendHeldItem(owner, player);
}

void InventoryHandler::handlePlayerHotbar(ServerNetworkHandler &owner, ServerPlayer &player,
                                          const PlayerHotbarPacket &packet) {
    if (packet.mContainerId != PlayerInventory::CONTAINER_ID_INVENTORY || !packet.mSelectHotbarSlot)
        return;

    if (packet.mSelectedHotbarSlot < 0 || packet.mSelectedHotbarSlot >= PlayerInventory::HOTBAR_SIZE) {
        sendHeldItem(owner, player);
        return;
    }

    selectHotbarSlot(owner, player, packet.mSelectedHotbarSlot, true);
}

void InventoryHandler::handleOpenInventory(ServerNetworkHandler &owner, ServerPlayer &player) {
    player.getInventoryManager().onClientOpenMainInventory();
    player.getInventoryManager().syncContents(InventoryManager::InventoryId::CraftingInput);
    player.getInventoryManager().syncCraftingPreview(owner.getRecipeOutputs(), owner.getRecipeSourceIndices());
}

namespace {
    bool sameStack(const ItemStack &left, const ItemStack &right) {
        return left.mDefinition == right.mDefinition && left.mCount == right.mCount
               && left.mDamage == right.mDamage && left.mTag == right.mTag;
    }

    struct VirtualSlotChange {
        std::shared_ptr<VirtualContainer> mContainer;
        int mSlot;
        ItemStack mBefore;
        ItemStack mAfter;
    };
}

void InventoryHandler::handleItemStackRequest(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                              ServerPlayer &player, const ItemStackRequestPacket &packet) {
    PlayerInventory &inventory = player.getInventory();
    const ItemStack offhandBefore = inventory.getOffhand();
    const ItemStack armorBefore[PlayerInventory::ARMOR_SIZE] = {inventory.getArmor(0), inventory.getArmor(1),
                                                                inventory.getArmor(2), inventory.getArmor(3)};

    ItemStackResponsePacket response;
    bool needsResync = false;

    std::vector<ItemStack> droppedItems;
    std::vector<BundleSyncData> bundles;

    std::vector<int> preparedSlots;
    bool preparedBundles = BundleInventory::prepareBundleIds(inventory, preparedSlots);

    Container *openContainer = player.getInventoryManager().getContainer();
    if (openContainer != nullptr && BundleInventory::prepareBundleIds(*openContainer))
        preparedBundles = true;
    std::vector<VirtualSlotChange> virtualChanges;

    if (preparedBundles) {
        for (int slot: preparedSlots)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        player.getInventoryManager().syncBundles();
    }

    // the client named its bundles by the ids it knew: its requests wait for the new ones
    const bool renumberedBundles = BundleInventory::separateBundleIds(inventory, openContainer);

    InventoryManager &manager = player.getInventoryManager();
    Level &level = owner.getLevelFor(player);
    const Vector3i anvilPosition = manager.getAnvilPosition();

    // a furnace broken, left behind or in the world the player came from closes: its slots are a view of the block
    const Vector3i furnacePosition = manager.getFurnacePosition();
    const bool leftFurnace = manager.isFurnaceOpen() && (manager.getOpenFurnace() == nullptr || !withinContainerReach(
            player, Vector3f((float) furnacePosition.x + 0.5f, (float) furnacePosition.y + 0.5f,
                             (float) furnacePosition.z + 0.5f)));
    if (leftFurnace)
        manager.onCurrentWindowRemove();
    else
        manager.loadFurnaceView();

    const Vector3i tablePosition = manager.getCraftingTablePosition();
    const bool leftCraftingTable = manager.isCraftingTableOpen() && (!manager.isCraftingTableOpenIn(level)
            || !withinContainerReach(player, Vector3f((float) tablePosition.x + 0.5f, (float) tablePosition.y + 0.5f,
                                                      (float) tablePosition.z + 0.5f))
            || VanillaBlocks::getAs<CraftingTableBlock>(workstationBlock(level, tablePosition).mName) == nullptr);
    if (leftCraftingTable)
        manager.onCurrentWindowRemove();

    Level &mapLevel = MapItem::getMapLevel(owner, player);
    CartographyRecipes::Maps cartographyMaps;
    cartographyMaps.mGetMap = [&mapLevel](int64_t mapId) { return mapLevel.getMapData(mapId); };
    cartographyMaps.mExpand = [&mapLevel](int64_t mapId, bool scaled) {
        return mapLevel.getMaps().expandMap(mapLevel.getMapStorage(), mapId, scaled);
    };
    // the client's copy id from MapCreateLockedCopyPacket is ignored: it could claim an id the counter hands a
    // later map, and creating that map would replace the copy
    cartographyMaps.mAllocateLockId = [&owner, &mapLevel](int64_t) {
        int64_t copyId = owner.allocateActorUniqueId();
        while (mapLevel.getMapData(copyId) != nullptr)
            copyId = owner.allocateActorUniqueId();
        return copyId;
    };

    const bool grindstoneOpen = manager.isGrindstoneOpenIn(level) && VanillaBlocks::getAs<GrindstoneBlock>(
            workstationBlock(level, anvilPosition).mName) != nullptr;
    const bool leftGrindstone = manager.isGrindstoneOpen() && (!grindstoneOpen || !withinContainerReach(
            player, Vector3f((float) anvilPosition.x + 0.5f, (float) anvilPosition.y + 0.5f,
                             (float) anvilPosition.z + 0.5f)));
    if (leftGrindstone)
        manager.onCurrentWindowRemove();

    const bool loomOpen = manager.isLoomOpenIn(level) && VanillaBlocks::getAs<LoomBlock>(
            workstationBlock(level, anvilPosition).mName) != nullptr;
    const bool leftLoom = manager.isLoomOpen() && (!loomOpen || !withinContainerReach(
            player, Vector3f((float) anvilPosition.x + 0.5f, (float) anvilPosition.y + 0.5f,
                             (float) anvilPosition.z + 0.5f)));
    if (leftLoom)
        manager.onCurrentWindowRemove();

    const bool leftSmithing = manager.isSmithingOpen() && (!manager.isWorkbenchOpenIn(level) || !withinContainerReach(
            player, Vector3f((float) anvilPosition.x + 0.5f, (float) anvilPosition.y + 0.5f,
                             (float) anvilPosition.z + 0.5f)));

    const bool leftWorkbench =
            (manager.isAnvilOpen() || manager.isCartographyOpen() || manager.isStonecutterOpen())
            && (!manager.isWorkbenchOpenIn(level) || !withinContainerReach(
                    player, Vector3f((float) anvilPosition.x + 0.5f, (float) anvilPosition.y + 0.5f,
                                     (float) anvilPosition.z + 0.5f)));
    if (leftWorkbench)
        manager.onCurrentWindowRemove();

    // the mount window fills the saddle and armor slots without an interaction: their events run after
    const int64_t containerActorId = manager.getContainerActorId();
    MobActor *mount = dynamic_cast<MobActor *>(containerActorId == -1 ? nullptr : owner.getActor(containerActorId));
    const std::vector<ItemStack> mountEquipment = mount == nullptr ? std::vector<ItemStack>()
                                                                   : mount->getEquippableItems();

    MobActor *trader = manager.isTradeOpen() ? dynamic_cast<MobActor *>(owner.getActor(manager.getTradeActorId()))
                                             : nullptr;
    if (trader != nullptr && trader->getEconomy().getTradingPlayer() != player.getUniqueId())
        trader = nullptr;

    // the same bound as opening the screen: a trader left behind or in another world closes it
    const bool leftTrade = trader != nullptr
                           && (!trader->sharesLevelWith(player)
                               || trader->distanceSquaredTo(player) > ENTITY_INTERACT_REACH * ENTITY_INTERACT_REACH);
    if (leftTrade) {
        manager.onCurrentWindowRemove();
        trader = nullptr;
    }

    const bool leftMount = hasLeftOpenMount(owner, player);
    if (leftMount)
        manager.onCurrentWindowRemove();

    const bool leftContainer = leftFurnace || leftCraftingTable || leftGrindstone || leftLoom || leftSmithing
                               || leftWorkbench || leftTrade || leftMount || hasLeftOpenContainer(owner, player);

    // the enchanting table's block actor has slots of its own that no screen shows: the request never sees them
    const bool enchantingOpen = manager.isContainerOpen() && manager.getCurrentWindowType() == ContainerType::Enchantment
                                && manager.getContainer() != nullptr;

    BeaconBlockActor *beacon = nullptr;
    if (manager.isContainerOpen() && manager.getCurrentWindowType() == ContainerType::Beacon
        && containerActorId == -1)
        beacon = level.getBlockActors().find<BeaconBlockActor>(manager.getContainerPosition());

    bool windowChanged = false;
    for (const ItemStackRequest &request: packet.mRequests) {
        // nothing to run: the same answer as a request run on a copy of the inventory, without the copy
        if (request.mActions.empty() && !renumberedBundles && !leftContainer && !windowChanged) {
            ItemStackResponseEntry done;
            done.mRequestId = request.mRequestId;
            done.mResult = ItemStackRequestHandler::RESULT_OK;
            response.mEntries.push_back(std::move(done));
            continue;
        }

        const bool overBudget = !manager.takeRequestBudget(owner.getCurrentTick());

        const bool anvilOpen = manager.isAnvilOpen() && AnvilBlock::matches(workstationBlock(level, anvilPosition));
        const int32_t gameType = player.getGameType();
        const bool creativeMode = gameType == (int32_t) GameType::Creative || gameType == (int32_t) GameType::Spectator;
        int32_t enchantLevelsConsumed = 0;
        int32_t anvilLevelsConsumed = 0;
        bool anvilUsed = false;
        bool enchantResultChanged = false;
        bool resultKeepsData = false;
        int32_t grindstoneXpCost = -1;
        BeaconChoice beaconChoice;
        CartographyLock cartographyLock;
        CartographyExpansion cartographyExpansion;
        const bool cartographyOpen = manager.isCartographyOpen()
                                     && workstationBlock(level, anvilPosition).mName
                                                == CartographyTableBlock::IDENTIFIER;
        const bool stonecutterOpen = manager.isStonecutterOpen()
                                     && StonecutterBlock::matches(workstationBlock(level, anvilPosition).mName);

        const bool smithingOpen = manager.isSmithingOpen() && VanillaBlocks::getAs<SmithingTableBlock>(
                workstationBlock(level, anvilPosition).mName) != nullptr;

        // creative only: the spectator shares the creative flag below but has no creative inventory
        bool creativeCraft = false;
        for (const ItemStackRequestAction &action: request.mActions)
            creativeCraft = creativeCraft || action.mType == ItemStackRequestActionType::CraftCreative;

        // a dead player or a spectator throws nothing into the world
        bool forbiddenDrop = false;
        if (player.isDead() || player.isSpectator()) {
            for (const ItemStackRequestAction &action: request.mActions)
                forbiddenDrop = forbiddenDrop || action.mType == ItemStackRequestActionType::Drop;
        }

        // the enchanting slots exist only while the table's window is open and the table stands
        bool strayEnchanting = false;
        if (!enchantingOpen) {
            for (const ItemStackRequestAction &action: request.mActions)
                strayEnchanting = strayEnchanting || usesEnchantingTable(action);
        }

        // with doLimitedCrafting a locked recipe does not craft
        bool lockedRecipe = false;
        for (const ItemStackRequestAction &action: request.mActions) {
            if (action.mType == ItemStackRequestActionType::CraftRecipe
                || action.mType == ItemStackRequestActionType::CraftRecipeAuto)
                lockedRecipe = lockedRecipe || !RecipeUnlockSystem::mayCraft(owner, player, action.mRecipeNetworkId);
        }

        if (overBudget || leftContainer || windowChanged || renumberedBundles || strayEnchanting || lockedRecipe || forbiddenDrop
            || takesForeignEnchant(manager, inventory, request)
            || (creativeCraft && gameType != (int32_t) GameType::Creative)
            || !allowRequest(owner, player, request)) {
            ItemStackResponseEntry rejected;
            rejected.mRequestId = request.mRequestId;
            rejected.mResult = ItemStackRequestHandler::RESULT_ERROR;
            needsResync = true;
            response.mEntries.push_back(std::move(rejected));
            continue;
        }

        // the chemistry screens of a world with Education Edition features; the lab table opens as a container
        ContainerType chemistryTable = level.isEducationFeaturesEnabled() ? manager.getOpenChemistryTable()
                                                                           : ContainerType::None;
        if (level.isEducationFeaturesEnabled() && manager.isContainerOpen()
            && manager.getCurrentWindowType() == ContainerType::LabTable)
            chemistryTable = ContainerType::LabTable;
        LabTableCombine labTableCombine;

        ItemStack craftedRecipeItem = ItemStack::air();
        int craftedGridWidth = 0;
        TradeCraft trade;
        MerchantOffers *tradeOffers = trader == nullptr ? nullptr : trader->getEconomy().getOffers(owner, *trader);
        if (tradeOffers != nullptr)
            tradeOffers->mUnlockedTier = trader->getEconomy().getTier();
        ItemStackRequestContext requestContext;
        requestContext.mInventory = &inventory;
        requestContext.mCreativeItems = &owner.getCreativeItems();
        requestContext.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext.mCraftingTableOpen = manager.isCraftingTableOpen();
        requestContext.mFurnaceOpen = manager.isFurnaceOpen();
        requestContext.mOpenContainer = enchantingOpen ? nullptr : manager.getContainer();
        requestContext.mOutDroppedItems = &droppedItems;
        requestContext.mCodecContext = &owner.getCodecContext();
        requestContext.mOutBundles = &bundles;
        requestContext.mPlayerXpLevel = player.getExperience().getXpLevel();
        requestContext.mCreativeMode = creativeMode;
        requestContext.mOutEnchantLevelsConsumed = &enchantLevelsConsumed;
        requestContext.mOutEnchantResultChanged = &enchantResultChanged;
        requestContext.mOutResultKeepsData = &resultKeepsData;
        requestContext.mAnvilOpen = anvilOpen;
        requestContext.mAnvilLevel = &level;
        requestContext.mAnvilPosition = anvilPosition;
        requestContext.mOutAnvilLevelsConsumed = &anvilLevelsConsumed;
        requestContext.mOutAnvilUsed = &anvilUsed;
        requestContext.mCartographyMaps = cartographyOpen ? &cartographyMaps : nullptr;
        requestContext.mOutCartographyLock = &cartographyLock;
        requestContext.mStonecutterRecipes = stonecutterOpen ? &owner.getStonecutterRecipeIndices() : nullptr;
        requestContext.mOutCraftedRecipeItem = &craftedRecipeItem;
        requestContext.mOutCraftGridWidth = &craftedGridWidth;
        requestContext.mTradeOffers = tradeOffers;
        requestContext.mOutTrade = &trade;
        requestContext.mSmithingRecipes = smithingOpen ? &owner.getCachedCraftingData() : nullptr;
        requestContext.mClientProtocol = player.getCodec() ? player.getCodec()->getProtocolVersion() : 0;
        requestContext.mGrindstoneOpen = grindstoneOpen && !leftGrindstone && gameType != (int32_t) GameType::Spectator;
        requestContext.mOutGrindstoneXpCost = &grindstoneXpCost;
        requestContext.mBeaconLevels = beacon == nullptr ? -1 : beacon->getLevels();
        requestContext.mOutBeacon = &beaconChoice;
        requestContext.mLoomOpen = loomOpen && !leftLoom && gameType != (int32_t) GameType::Spectator;
        requestContext.mCraftingMaps = cartographyOpen ? nullptr : &cartographyMaps;
        requestContext.mOutCartographyExpansion = &cartographyExpansion;
        requestContext.mEventPlayer = &player;
        requestContext.mEventBus = &owner.getEventBus();
        requestContext.mChemistryTable = chemistryTable;
        requestContext.mOutLabTableCombine = &labTableCombine;
        requestContext.mOffhandParity = hasOffhandParity(owner, player);
        const int windowId = manager.getCurrentWindowId();
        const ContainerType windowType = manager.getCurrentWindowType();
        if (owner.getEventBus().before().mCraftItem.hasSubscribers()
            || owner.getEventBus().before().mItemEnchant.hasSubscribers()
            || owner.getEventBus().before().mAnvilUse.hasSubscribers()) {
            const BlockState anvilState = anvilOpen ? workstationBlock(level, anvilPosition) : BlockState();
            requestContext.mCanCommitAfterEvent = [&, anvilState] {
                windowChanged = !player.isSpawned() || &owner.getLevelFor(player) != &level
                                || manager.getCurrentWindowId() != windowId
                                || manager.getCurrentWindowType() != windowType
                                || hasLeftOpenContainer(owner, player)
                                || (requestContext.mOpenContainer != nullptr
                                    && manager.getContainer() != requestContext.mOpenContainer);
                if (windowChanged)
                    return false;
                if (anvilOpen && (!manager.isWorkbenchOpenIn(level) || manager.getAnvilPosition() != anvilPosition
                                 || workstationBlock(level, anvilPosition) != anvilState
                                 || !withinContainerReach(player, Vector3f((float) anvilPosition.x + 0.5f,
                                         (float) anvilPosition.y + 0.5f, (float) anvilPosition.z + 0.5f)))) {
                    windowChanged = true;
                    return false;
                }
                if (requestContext.mCraftingTableOpen
                    && (!manager.isCraftingTableOpenIn(level) || manager.getCraftingTablePosition() != tablePosition
                        || !withinContainerReach(player, Vector3f((float) tablePosition.x + 0.5f,
                                (float) tablePosition.y + 0.5f, (float) tablePosition.z + 0.5f))
                        || VanillaBlocks::getAs<CraftingTableBlock>(workstationBlock(level, tablePosition).mName)
                                   == nullptr)) {
                    windowChanged = true;
                    return false;
                }
                return !enchantingOpen || (manager.getContainer() != nullptr
                                           && !takesForeignEnchant(manager, inventory, request));
            };
        }
        const bool synced = manager.isOpenContainerSynced();
        const std::shared_ptr<VirtualContainer> virtualContainer = manager.getOpenVirtualContainer();
        std::vector<ItemStack> virtualBefore;
        if (virtualContainer != nullptr && requestContext.mOpenContainer == virtualContainer.get()) {
            virtualBefore.reserve((size_t) virtualContainer->getContainerSize());
            for (int slot = 0; slot < virtualContainer->getContainerSize(); ++slot)
                virtualBefore.push_back(virtualContainer->getContainerItem(slot));
        }
        ItemStackResponseEntry entry = ItemStackRequestHandler::execute(requestContext, request);
        if (entry.mResult == ItemStackRequestHandler::RESULT_OK) {
            for (size_t slot = 0; slot < virtualBefore.size(); ++slot) {
                const ItemStack &after = virtualContainer->getContainerItem((int) slot);
                if (!sameStack(virtualBefore[slot], after))
                    virtualChanges.push_back({virtualContainer, (int) slot, std::move(virtualBefore[slot]), after});
            }
        }
        // the response tells this player what their request changed: only the other viewers get the content again
        if (synced && entry.mResult == ItemStackRequestHandler::RESULT_OK)
            manager.markOpenContainerSynced();

        if (entry.mResult == ItemStackRequestHandler::RESULT_OK) {
            if (craftsEnchant(request)) {
                manager.clearEnchantOptions();
                manager.rerollEnchantSeed();
            }

            const int32_t levelsConsumed = enchantLevelsConsumed + anvilLevelsConsumed;
            if (levelsConsumed > 0)
                player.getExperience().subtractXpLevels(levelsConsumed);
            if (levelsConsumed > 0 || anvilUsed)
                player.syncExperience();
            if (anvilUsed)
                AnvilBlock::onUsed(owner, level, anvilPosition, gameType == (int32_t) GameType::Creative);
            if (levelsConsumed > 0 || anvilUsed)
                owner._sendAttributes(player);

            // the response carries counts and network ids; the client still predicts the original item and tag
            needsResync |= enchantResultChanged || resultKeepsData;
        }

        if (entry.mResult == ItemStackRequestHandler::RESULT_OK && labTableCombine.mCombined)
            ChemistryTableBlock::react(owner, level, manager.getContainerPosition(), labTableCombine.mReaction);

        if (entry.mResult == ItemStackRequestHandler::RESULT_OK)
            CartographyRecipes::applyExpansion(cartographyExpansion, cartographyMaps);

        if (entry.mResult == ItemStackRequestHandler::RESULT_OK && beacon != nullptr && beaconChoice.mPaid) {
            beacon->applyPayment(beaconChoice.mPrimary, beaconChoice.mSecondary);
            BlockActionHandler::broadcastBlockActorData(owner, level, *beacon);
        }

        if (entry.mResult == ItemStackRequestHandler::RESULT_OK && grindstoneXpCost >= 0) {
            const Vector3f at((float) anvilPosition.x + 0.5f, (float) anvilPosition.y + 0.5f,
                              (float) anvilPosition.z + 0.5f);
            owner.playLevelSound(level, "block.grindstone.use", at);
            if (grindstoneXpCost > 0) {
                const int32_t minimum = (grindstoneXpCost + 1) / 2;
                static thread_local std::mt19937 random(std::random_device{}());
                const int32_t xp = minimum + std::uniform_int_distribution<int32_t>(0, minimum - 1)(random);
                owner.spawnExperienceOrbs(level, at, xp);
            }
        }

        if (entry.mResult == ItemStackRequestHandler::RESULT_OK && trader != nullptr && trade.mOfferIndex >= 0)
            trader->getEconomy().onTrade(owner, *trader, trade.mOfferIndex, trade.mCrafts);

        // the copy waits for the request to hold: a rejected one would leave an orphan map behind
        if (entry.mResult == ItemStackRequestHandler::RESULT_OK
            && cartographyLock.mCopyId != MapItemSavedData::INVALID_ID
            && mapLevel.getMaps().copyAndLockMap(mapLevel.getMapStorage(), cartographyLock.mOriginalId,
                                                 cartographyLock.mCopyId)
                       != nullptr) {
            // the client's item still names the id it drew: the response carries no tag
            if (manager.getClientMapLock().mCopyId != cartographyLock.mCopyId)
                needsResync = true;
            manager.setClientMapLock(CartographyLock());
        }

        if (entry.mResult != ItemStackRequestHandler::RESULT_OK) {
            needsResync = true;
            playBundleSounds(owner, player, request, false);
        } else {
            playBundleSounds(owner, player, request, true);
            if (!craftedRecipeItem.isAir()) {
                const Vector3i craftPosition = smithingOpen ? anvilPosition : tablePosition;
                if (smithingOpen)
                    owner.playLevelSound(level, "smithing_table.use", Vector3f((float) craftPosition.x + 0.5f,
                                         (float) craftPosition.y + 0.5f, (float) craftPosition.z + 0.5f));
                owner.getScriptEngine().onPlayerCraftRecipe(
                        player, craftedRecipeItem,
                        smithingOpen || craftedGridWidth == CraftingGrid::TABLE_WIDTH ? &craftPosition : nullptr);
            }
        }

        response.mEntries.push_back(std::move(entry));
    }

    player.getInventoryManager().storeFurnaceView(owner);
    PlayerAchievements::onArmorChanged(owner, player);
    EventSignal<PlayerArmorChangeAfterEvent> &armorChange = owner.getEventBus().after().mPlayerArmorChange;
    if (armorChange.hasSubscribers()) {
        PlayerArmorChangeAfterEvent armorEvent(player, armorBefore);
        armorChange.emit(armorEvent);
    }

    for (const BundleSyncData &bundle: bundles) {
        const ItemStack *owned = inventory.resolveSlot(bundle.mOwnerContainer, bundle.mOwnerSlot);
        if (owned == nullptr)
            continue;

        player.getInventoryManager().syncBundle(*owned, bundle.mBundleId, bundle.mContents);

        if (bundle.mOwnerContainer == ContainerSlotType::Inventory)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, bundle.mOwnerSlot);
        else if (bundle.mOwnerContainer == ContainerSlotType::Cursor)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Cursor, 0);
        else if (bundle.mOwnerContainer == ContainerSlotType::Offhand)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
    }

    EventSignal<PlayerDropItemBeforeEvent> &drop = owner.getEventBus().before().mPlayerDropItem;
    for (const ItemStack &dropped: droppedItems) {
        bool cancelled = false;
        if (drop.hasSubscribers()) {
            PlayerDropItemBeforeEvent dropEvent(player, dropped);
            drop.emit(dropEvent);
            cancelled = dropEvent.isCancelled();
        }

        if (!cancelled) {
            owner.stopItemUse(player);
            owner._throwItem(player, dropped);
            continue;
        }

        std::vector<int> touched;
        const int remaining = inventory.addItemPartial(dropped, touched);
        needsResync = true;
        if (remaining <= 0)
            continue;

        ItemStack rest = dropped;
        rest.mCount = remaining;
        owner._throwItem(player, rest);
    }

    player.getInventoryManager().syncCraftingPreview(owner.getRecipeOutputs(), owner.getRecipeSourceIndices());
    if (player.getInventoryManager().isFurnaceOpen()) {
        player.getInventoryManager().syncContents(InventoryManager::InventoryId::FurnaceInput);
    }

    _updateEnchantOptions(owner, player);

    const ItemStack &offhandAfter = inventory.getOffhand();
    if (offhandAfter.mDefinition != offhandBefore.mDefinition || offhandAfter.mCount != offhandBefore.mCount
        || offhandAfter.mDamage != offhandBefore.mDamage || !(offhandAfter.mTag == offhandBefore.mTag))
        sendOffhandContent(owner, player);

    if (mount != nullptr)
        mount->onEquippableItemsChanged(owner, mountEquipment, &player);

    if (response.mEntries.empty())
        return;

    owner.getNetworkHandler().send(id, response, owner.getCodecContext());

    if (needsResync) {
        owner._sendInventory(player);
        manager.syncRepairInputs();
        manager.syncSmithingInputs();
        manager.syncGrindstoneInputs();
        manager.syncLoomInputs();
    }
    if (!leftContainer && (needsResync || renumberedBundles))
        manager.sendOpenContainer();
    if (renumberedBundles)
        manager.syncBundles();

    for (const VirtualSlotChange &change: virtualChanges) {
        if (!Actor::exists(&player))
            break;
        owner.getScriptEngine().onVirtualContainerItemChange(player, change.mContainer, change.mSlot,
                                                             change.mBefore, change.mAfter);
    }
}

void InventoryHandler::_updateEnchantOptions(ServerNetworkHandler &owner, ServerPlayer &player) {
    InventoryManager &manager = player.getInventoryManager();
    if (manager.getCurrentWindowType() != ContainerType::Enchantment || !manager.isContainerOpen())
        return;

    const ItemStack *input = player.getInventory().resolveSlot(ContainerSlotType::EnchantingInput, 0);
    const ItemStack empty;
    const ItemStack &current = input == nullptr ? empty : *input;

    if (!manager.refreshEnchantInput(current))
        return;

    PlayerEnchantOptionsPacket packet;
    if (!current.isAir())
        packet.mOptions = EnchantmentHelper::getEnchantOptions(
                owner.getLevelFor(player), manager.getContainerPosition(), current, manager.getEnchantSeed());

    EventSignal<EnchantingOptionsBeforeEvent> &options = owner.getEventBus().before().mEnchantingOptions;
    if (options.hasSubscribers()) {
        const ItemStack *material = player.getInventory().resolveSlot(ContainerSlotType::EnchantingMaterial, 0);
        EnchantingOptionsBeforeEvent event(player, owner.getLevelFor(player), manager.getContainerPosition(), current,
                                           material == nullptr ? empty : *material, packet.mOptions);
        options.emit(event);

        if (event.isCancelled() || event.mReplaced) {
            std::vector<int32_t> obsolete;
            for (const auto &option: packet.mOptions)
                obsolete.push_back(option.mEnchantNetId);
            EnchantmentHelper::discardOptions(obsolete);
            packet.mOptions = event.isCancelled() ? std::vector<EnchantOptionData>() : std::move(event.mReplacement);
            EnchantmentHelper::registerOptions(packet.mOptions);
        }
    }

    std::vector<int32_t> offered;
    for (const EnchantOptionData &option: packet.mOptions)
        offered.push_back(option.mEnchantNetId);
    manager.setEnchantOptions(std::move(offered));

    owner.getNetworkHandler().send(player.getNetworkIdentifier(), packet, owner.getCodecContext());
}

bool InventoryHandler::interactWithEntity(ServerNetworkHandler &owner, ServerPlayer &player, uint64_t runtimeId,
                                          const Vector3f &clickPosition, const Vector3f &clientPosition) {
    ServerActor *target = owner.getActorByRuntimeId(runtimeId);
    // the click was predicted: the actor may be gone since
    if (target == nullptr) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                              player.getInventory().getSelectedSlot());
        return false;
    }

    // the id alone names any actor of the server: same level and within reach only
    const Vector3f delta(target->getPosition().x - player.getPosition().x,
                         target->getPosition().y - player.getPosition().y,
                         target->getPosition().z - player.getPosition().z);
    if (!target->sharesLevelWith(player)
        || !(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z
             <= ENTITY_INTERACT_REACH * ENTITY_INTERACT_REACH))
        return false;

    // a minecart, a boat or a mount that opens a container answers only a player who can point at it, as a block does
    const bool opens = target->getEntityContainer() != nullptr
                       && (dynamic_cast<MobActor *>(target) == nullptr || player.getFlags().get(ActorFlag::Sneaking));
    if (!player.isSimulated() && opens
        && (!player.mayLookForContainer(owner.getCurrentTick())
            || !InteractionSight::seesActor(owner.getLevelFor(player), player, *target, clientPosition,
                                            clickPosition)))
        return false;

    if (owner.getScriptEngine().beforePlayerInteractWithEntity(player, *target))
        return false;
    target = owner.getActorByRuntimeId(runtimeId);
    if (target == nullptr)
        return false;

    EventSignal<PlayerInteractEntityBeforeEvent> &interact = owner.getEventBus().before().mPlayerInteractEntity;
    if (interact.hasSubscribers()) {
        PlayerInteractEntityBeforeEvent event(player, *target);
        interact.emit(event);
        if (event.isCancelled())
            return false;
    }

    target = owner.getActorByRuntimeId(runtimeId);
    // a sneaking click opens a tamed mount's inventory instead of riding it
    if (target != nullptr && dynamic_cast<MobActor *>(target) != nullptr && player.getFlags().get(ActorFlag::Sneaking)
        && target->getEntityContainer() != nullptr
        && player.getInventoryManager().openEntityContainer(*target, ContainerType::Horse))
        return true;
    if (target == nullptr)
        return false;
    const ItemStack before = player.getInventory().getItemInHand();
    if (!target->onInteractAt(owner, player, clickPosition)) {
        // a spear can start charging even when the actor under the crosshair ignores the click
        if (!player.isSimulated() && !before.isAir() && before.mDefinition != nullptr
            && !player.getFlags().get(ActorFlag::UsingItem)
            && player.getInventory().getItemInHand().mDefinition == before.mDefinition
            && dynamic_cast<const SpearItem *>(VanillaItems::fromIdentifier(before.mDefinition->getIdentifier()))) {
            owner._useHeldItem(player);
            return player.getFlags().get(ActorFlag::UsingItem);
        }
        return false;
    }
    target = owner.getActorByRuntimeId(runtimeId);
    if (target != nullptr)
        owner.getScriptEngine().onPlayerInteractWithEntity(player, *target, before);
    return true;
}

namespace {
    void finishReleasedItem(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &released,
                            ItemReleaseResult result, int32_t elapsedTicks, int32_t ticksLeft) {
        owner._endItemUseFromClient(player);
        owner.getScriptEngine().onItemStopUse(player, released, ticksLeft, true);
        if (result == ItemReleaseResult::Completed) {
            owner.completeItemUse(player, released, elapsedTicks, ticksLeft);
            owner.emitItemUse(player, released);
        }
    }

    const TridentItem *riptideTrident(const ItemStack &held) {
        if (held.isAir() || held.mDefinition == nullptr || ItemEnchantments::getLevel(held, EnchantmentIds::RIPTIDE) <= 0)
            return nullptr;
        return dynamic_cast<const TridentItem *>(VanillaItems::fromIdentifier(held.mDefinition->getIdentifier()));
    }
}

// A standalone start has no use transaction. Only begin a Riptide draw, through the usual item-use checks.
void InventoryHandler::startRiptideUse(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.getFlags().get(ActorFlag::UsingItem) && riptideTrident(player.getInventory().getItemInHand()))
        owner._useHeldItem(player);
}

// The spin input can arrive before an item release. Only finish an active, charged Riptide use once.
void InventoryHandler::releaseRiptide(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.getFlags().get(ActorFlag::UsingItem) || player.isDead() || player.isSpectator()
        || player.isAwaitingDimensionAck())
        return;
    const ActiveHandScope hand(owner, player, player.isItemUseOffhand() ? HandSlot::OffHand : HandSlot::MainHand);
    if (!owner._keepItemUse(player))
        return;
    const ItemStack held = player.getInventory().getItemInHand();
    const auto *trident = riptideTrident(held);
    if (trident == nullptr)
        return;
    const int32_t elapsed = (int32_t) (owner.getCurrentTick() - player.getItemUseStartTick());
    const int32_t left = owner.getItemUseTicksLeft(player);
    const ItemReleaseResult result = trident->onStopUsing(owner, player, held, elapsed);
    if (result == ItemReleaseResult::Completed)
        finishReleasedItem(owner, player, held, result, elapsed, left);
}

void InventoryHandler::useItemAsAttack(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (player.isDead() || player.isSpectator() || PlayerAccess::isVisitor(owner, player))
        return;

    const ItemStack held = player.getInventory().getItemInHand();
    const Item *itemType = held.isAir() || held.mDefinition == nullptr
                                   ? nullptr
                                   : VanillaItems::fromIdentifier(held.mDefinition->getIdentifier());
    if (itemType == nullptr || !itemType->onUseAsAttack(owner, player, held)
        || !player.claimArmSwing(owner.getCurrentTick()))
        return;

    ActorEventPacket swing;
    swing.mRuntimeActorId = player.getRuntimeId();
    swing.mEventId = (uint8_t) EntityEventType::ArmSwing;
    swing.mEventData = 0;
    swing.mHasFirePosition = false;
    owner.sendToActorViewers(player, swing, false);
}

void InventoryHandler::handleTransaction(ServerNetworkHandler &owner, ServerPlayer &player,
                                         const InventoryTransactionPacket &packet) {
    if (player.isDead() || player.isSpectator()) {
        owner.stopItemUse(player);
        // a drop already left the client's inventory: give it back
        if (packet.mTransactionType == InventoryTransactionType::Normal)
            owner._sendInventory(player);
        return;
    }
    if (packet.mHand == HandSlot::OffHand && !hasOffhandParity(owner, player)) {
        owner._sendInventory(player);
        return;
    }
    const ActiveHandScope hand(owner, player, packet.mHand);
    if (packet.mTransactionType == InventoryTransactionType::ItemUseOnEntity) {
        if (packet.mHotbarSlot != player.getInventory().getSelectedSlot()) {
            owner._sendInventory(player);
            return;
        }

        if (packet.mActionType == 1 || packet.mActionType == 2) {
            player.attackActor(owner, (uint64_t) packet.mRuntimeActorId);
            return;
        }

        if (packet.mActionType == 0)
            interactWithEntity(owner, player, (uint64_t) packet.mRuntimeActorId, packet.mClickPosition,
                               packet.mPlayerPosition);
        return;
    }

    if (packet.mTransactionType == InventoryTransactionType::ItemUse) {
        if (packet.mActionType == 0) {
            ItemUseTransaction transaction;
            transaction.mLegacyRequestId = packet.mLegacyRequestId;
            transaction.mActionType = packet.mActionType;
            transaction.mBlockPosition = packet.mBlockPosition;
            transaction.mBlockFace = packet.mBlockFace;
            transaction.mHotbarSlot = packet.mHotbarSlot;
            transaction.mItemInHand = packet.mItemInHand;
            transaction.mPlayerPosition = packet.mPlayerPosition;
            transaction.mClickPosition = packet.mClickPosition;
            transaction.mBlockDefinition = packet.mBlockDefinition;
            transaction.mClientInteractPrediction = packet.mClientInteractPrediction;
            transaction.mTriggerType = packet.mTriggerType;
            transaction.mClientCooldownState = packet.mClientCooldownState;
            transaction.mHand = packet.mHand;
            BlockActionHandler::placeBlock(owner, player, transaction);
        } else if (packet.mActionType == 1) {
            owner._useHeldItem(player, packet.mTriggerType == ItemUseTriggerType::SimulationTick);
        } else if (packet.mActionType == 2) {
            BlockActionHandler::completeBreakingBlock(owner, player, packet.mBlockPosition);
        } else if (packet.mActionType == 3) {
            useItemAsAttack(owner, player);
        }
        return;
    }

    if (packet.mTransactionType == InventoryTransactionType::ItemRelease) {
        owner._keepItemUse(player);
        const bool wasUsing = player.getFlags().get(ActorFlag::UsingItem);

        const ItemStack &releasedItem = player.getInventory().getItemInHand();
        if (wasUsing && !releasedItem.isAir() && releasedItem.mDefinition != nullptr) {
            const Item *itemType = VanillaItems::fromIdentifier(releasedItem.mDefinition->getIdentifier());
            const int32_t elapsedTicks = (int32_t) (owner.getCurrentTick() - player.getItemUseStartTick());
            const ItemStack released = releasedItem;
            const int32_t ticksLeft = owner.getItemUseTicksLeft(player);
            const CustomItemDefinition *pack =
                    releasedItem.mDefinition->isComponentBased()
                            ? CustomContentRegistry::getInstance().findItem(releasedItem.mDefinition->getIdentifier())
                            : nullptr;
            ItemReleaseResult result = itemType == nullptr ? ItemReleaseResult::Unhandled
                                                            : itemType->onStopUsing(owner, player, released, elapsedTicks);
            if (result == ItemReleaseResult::Unhandled && pack != nullptr)
                result = PackShooter::release(owner, player, *pack, elapsedTicks);
            if (result != ItemReleaseResult::Unhandled) {
                finishReleasedItem(owner, player, released, result, elapsedTicks, ticksLeft);
                return;
            }
        }

        // 0 lets go of the use button, 1 reports a use the client counted to its end
        const bool letGo = packet.mActionType == 0;
        owner._consumeHeldItem(player, !letGo);

        if (letGo) {
            player.clearAwaitingConsumableRelease();

            if (wasUsing && player.getFlags().get(ActorFlag::UsingItem)) {
                owner._endItemUseFromClient(player);
                owner.getScriptEngine().onItemStopUse(player, player.getInventory().getItemInHand(),
                                                      owner.getItemUseTicksLeft(player), true);
            }
        }
        return;
    }

    if (packet.mTransactionType != InventoryTransactionType::Normal
        && packet.mTransactionType != InventoryTransactionType::Mismatch)
        return;

    PlayerInventory &inventory = player.getInventory();

    int32_t sourceSlot = -1;
    int32_t droppedCount = -1;

    for (const InventoryActionData &action: packet.mActions) {
        if (action.mSource.mType == InventorySourceType::WorldInteraction && action.mSlot == 0) {
            droppedCount = action.mToItem.mCount;
            continue;
        }

        if (action.mSource.mType == InventorySourceType::Container
            && action.mSource.mContainerId == PlayerInventory::CONTAINER_ID_INVENTORY) {
            sourceSlot = action.mSlot;
        }
    }

    if (sourceSlot < 0 || droppedCount <= 0)
        return;

    ItemStack *item = inventory.resolveSlot(ContainerSlotType::Inventory, sourceSlot);
    if (item == nullptr || item->isAir() || droppedCount > item->mCount)
        return;

    // the item stack request path refuses to drop a locked item: this older path must too
    if (ItemProperties::getLockMode(*item) != ItemLockMode::None) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, sourceSlot);
        return;
    }

    ItemStack thrown = *item;
    thrown.mCount = droppedCount;
    thrown.mUsingNetId = false;
    thrown.mNetId = 0;

    EventSignal<PlayerDropItemBeforeEvent> &drop = owner.getEventBus().before().mPlayerDropItem;
    if (drop.hasSubscribers()) {
        PlayerDropItemBeforeEvent dropEvent(player, thrown);
        drop.emit(dropEvent);
        if (dropEvent.isCancelled()) {
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, sourceSlot);
            return;
        }

        // a hook may have swapped or shrunk the slot: re-resolve it, dropping the stale stack would dupe
        item = inventory.resolveSlot(ContainerSlotType::Inventory, sourceSlot);
        if (item == nullptr || item->isAir() || item->mDefinition != thrown.mDefinition
            || item->mCount < droppedCount) {
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, sourceSlot);
            return;
        }
    }

    // a drop interrupts the meal or the draw, whatever is dropped
    owner.stopItemUse(player);
    ItemStack remaining = *item;
    remaining.mCount -= droppedCount;
    inventory.setItem(sourceSlot, std::move(remaining));
    owner._throwItem(player, thrown);

    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, sourceSlot);
}

void InventoryHandler::handleContainerClose(ServerNetworkHandler &owner, ServerPlayer &player,
                                            const ContainerClosePacket &packet) {
    PlayerInventory &inventory = player.getInventory();
    InventoryManager &manager = player.getInventoryManager();
    int windowId = (int) packet.mWindowId;
    if (windowId == InventoryManager::CONTAINER_ID_NONE) {
        windowId = manager.getCurrentWindowId();
    }
    const bool craftingTable = manager.isCraftingTableOpen() && windowId == manager.getCraftingTableWindowId();
    const bool furnace = manager.isFurnaceOpen() && windowId == manager.getFurnaceWindowId();
    const int gridSize = craftingTable ? CraftingTableInventory::SIZE
                         : furnace     ? FurnaceInventory::SIZE
                                       : PlayerInventory::CRAFTING_SIZE;

    for (int slot = 0; slot < gridSize; slot++) {
        if (furnace) {
            continue;
        }
        ItemStack item = craftingTable ? inventory.getCraftingTableItem(slot)
                         : furnace     ? inventory.getFurnaceItem(slot)
                                       : inventory.getCraftingItem(slot);
        if (item.isAir()) {
            continue;
        }

        if (craftingTable) {
            inventory.setCraftingTableItem(slot, ItemStack::air());
        } else if (furnace) {
            inventory.setFurnaceItem(slot, ItemStack::air());
        } else {
            inventory.setCraftingItem(slot, ItemStack::air());
        }
        returnOrThrow(owner, player, std::move(item));

        manager.syncSlot(craftingTable ? InventoryManager::InventoryId::CraftingTableInput
                         : furnace     ? InventoryManager::InventoryId::FurnaceInput
                                       : InventoryManager::InventoryId::CraftingInput,
                         slot);
    }

    if (!inventory.getCursor().isAir()) {
        ItemStack cursor = inventory.getCursor();
        inventory.setCursor(ItemStack::air());
        returnOrThrow(owner, player, std::move(cursor));
        manager.syncSlot(InventoryManager::InventoryId::Cursor, 0);
    }

    if (returnScreenItems(owner, player))
        manager.syncAll();

    manager.onClientRemoveWindow(windowId);
}

void InventoryHandler::resetInventory(ServerNetworkHandler &owner, ServerPlayer &player) {
    PlayerInventory &inventory = player.getInventory();
    std::vector<ItemStack> returned =
            TemporaryContainer::takeAll(inventory, TemporaryContainer::Scope::PlayerLeft);

    for (ItemStack &item: returned)
        returnOrThrow(owner, player, std::move(item));
}

void InventoryHandler::handleCraftingEvent(ServerNetworkHandler &owner, ServerPlayer &player,
                                           const CraftingEventPacket &packet) {
    InventoryManager &manager = player.getInventoryManager();
    const bool table = packet.mType == CraftingType::Workbench;
    if (table && !manager.isCraftingTableOpen()) {
        return;
    }

    const int gridWidth = table ? 3 : 2;
    const Vector3i tablePosition = manager.getCraftingTablePosition();
    const PlayerInventory &inventory = player.getInventory();
    const std::vector<ItemStack> &grid = table ? inventory.getCraftingTableContents() : inventory.getCraftingContents();
    if (packet.mOutputs.empty()) {
        return;
    }

    CraftingRecipeMatch match;
    ItemStack output = ItemStack::air();
    int32_t recipeNetworkId = 0;
    const std::vector<ItemStack> &recipeOutputs = owner.getRecipeOutputs();
    const std::vector<uint32_t> &recipeSourceIndices = owner.getRecipeSourceIndices();
    if (!CraftingManager::matchResult(grid, gridWidth, packet.mOutputs.front(), recipeOutputs, recipeSourceIndices,
                                      match, output, &recipeNetworkId)) {
        return;
    }
    if (const ItemStack *kept = CraftingManager::findKeptItem(grid, match.mRecipe))
        output.mTag = kept->mTag;

    // the same gates as a crafting item stack request: the locked recipes and the listeners
    if (!RecipeUnlockSystem::mayCraft(owner, player, recipeNetworkId))
        return;

    PlayerInventory working = inventory;
    const std::vector<ItemStack> &workingGrid = table ? working.getCraftingTableContents()
                                                      : working.getCraftingContents();
    if (match.mRequiredBySlot.size() != workingGrid.size()) {
        return;
    }

    for (size_t slot = 0; slot < match.mRequiredBySlot.size(); ++slot) {
        const int required = match.mRequiredBySlot[slot];
        if (required <= 0) {
            continue;
        }
        if (workingGrid[slot].mCount < required) {
            return;
        }

        ItemStack remaining = workingGrid[slot];
        remaining.mCount -= required;
        if (remaining.mCount <= 0) {
            remaining = ItemStack::air();
        }
        if (table) {
            working.setCraftingTableItem((int) slot, std::move(remaining));
        } else {
            working.setCraftingItem((int) slot, std::move(remaining));
        }
    }

    if (!working.addItem(output)) {
        return;
    }

    EventSignal<CraftItemBeforeEvent> &crafting = owner.getEventBus().before().mCraftItem;
    if (crafting.hasSubscribers()) {
        const PlayerInventory original = inventory;
        const int windowId = manager.getCurrentWindowId();
        const ContainerType windowType = manager.getCurrentWindowType();
        const int32_t gameType = player.getGameType();
        const bool wasDead = player.isDead();
        Level &level = owner.getLevelFor(player);
        std::vector<ItemStack> inputs;
        std::vector<std::pair<int32_t, int32_t>> slots;
        for (size_t slot = 0; slot < match.mRequiredBySlot.size() && slot < grid.size(); ++slot) {
            if (match.mRequiredBySlot[slot] <= 0)
                continue;
            slots.emplace_back((int32_t) slot, match.mRequiredBySlot[slot]);
            ItemStack ingredient = grid[slot];
            ingredient.mCount = match.mRequiredBySlot[slot];
            inputs.push_back(std::move(ingredient));
        }
        CraftItemBeforeEvent event(player, output, 1, recipeNetworkId, inputs, gridWidth,
                                   match.mRecipe != nullptr ? match.mRecipe->mWidth : 0, slots);
        crafting.emit(event);
        if (!Actor::exists(&player))
            return;
        if (event.isCancelled() || !inventory.matchesSnapshot(original) || player.getGameType() != gameType
            || player.isDead() != wasDead || &owner.getLevelFor(player) != &level
            || manager.getCurrentWindowId() != windowId
            || manager.getCurrentWindowType() != windowType
            || (table && (manager.getCraftingTablePosition() != tablePosition
                          || VanillaBlocks::getAs<CraftingTableBlock>(workstationBlock(level, tablePosition).mName)
                                     == nullptr))
            || !RecipeUnlockSystem::mayCraft(owner, player, recipeNetworkId)) {
            owner._sendInventory(player);
            return;
        }
    }

    player.getInventory().commitItemChanges(std::move(working));
    manager.syncAll();
    if (table) {
        manager.syncCraftingTableState(recipeOutputs, recipeSourceIndices);
    } else {
        manager.syncCraftingPreview(recipeOutputs, recipeSourceIndices);
    }
    owner.getScriptEngine().onPlayerCraftRecipe(player, output, table ? &tablePosition : nullptr);
}
