#include "World/Inventory/InventoryManager.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/Actor/EnderChestBlockActor.h"
#include "World/Level/Block/Actor/FurnaceBlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "Scripting/ScriptEngine.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/FenceBlock.h"
#include "World/Level/Block/FenceGateBlock.h"
#include "World/Level/Block/FurnaceBlock.h"
#include "World/Level/Block/SlabBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Inventory/FurnaceInventory.h"
#include "World/Inventory/BundleInventory.h"
#include "World/Inventory/TemporaryContainer.h"
#include "World/Inventory/StonecutterRecipes.h"
#include "World/Item/BucketItem.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/EnchantmentHelper.h"
#include "World/Item/FishingRodItem.h"
#include "World/Item/FurnaceExperience.h"
#include "World/Item/ItemData.h"
#include "World/Inventory/CraftingManager.h"
#include "World/Level/Level.h"
#include "World/Level/Block/Inventory/CraftingTableInventory.h"
#include "Network/PacketSender.h"
#include "Network/ServerNetworkHandler.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/BlockStateHasher.h"
#include "Server/PlayerAccess.h"
#include "Protocol/Packets/BlockActorDataPacket.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/BlockEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/ClientboundStonecutterSetRecipePacket.h"
#include "Protocol/Packets/ContainerOpenPacket.h"
#include "Protocol/Packets/UpdateEquipPacket.h"
#include "Protocol/Packets/UpdateTradePacket.h"
#include "Protocol/Packets/VirtualContainerClosePacket.h"
#include "Protocol/Packets/VirtualContainerOpenPacket.h"
#include "World/Actor/Mob/MobActor.h"
#include "Protocol/Packets/ContainerSetDataPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/InventorySlotPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Types/ContainerSlotType.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Core/Event/EventBus.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <random>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
    const int32_t CHEST_ANIMATION_EVENT_TYPE = 1;
    // the ender chest opens like a chest: the client keeps the lid up while the value is above zero
    const int32_t ENDER_CHEST_OPEN_DATA = 1;

    const ItemStack &itemAt(const PlayerInventory &inventory, InventoryManager::InventoryId id, int slot) {
        switch (id) {
            case InventoryManager::InventoryId::Inventory:
                return inventory.getItem(slot);
            case InventoryManager::InventoryId::Offhand:
                return inventory.getOffhand();
            case InventoryManager::InventoryId::Armor:
                return inventory.getArmor(slot);
            case InventoryManager::InventoryId::Cursor:
                return inventory.getCursor();
            case InventoryManager::InventoryId::CraftingInput:
                return inventory.getCraftingItem(slot);
            case InventoryManager::InventoryId::CraftingTableInput:
                return inventory.getCraftingTableItem(slot);
            case InventoryManager::InventoryId::FurnaceInput:
                return inventory.getFurnaceItem(slot);
        }
        return PlayerInventory::getEmptyItem();
    }

    class PlayerInventoryView final : public Container {
    public:
        PlayerInventoryView(const PlayerInventory &inventory, InventoryManager::InventoryId id, int size)
                : mInventory(inventory), mId(id), mSize(size) {}

        int getContainerSize() const override {
            return mSize;
        }

        const ItemStack &getContainerItem(int slot) const override {
            return itemAt(mInventory, mId, slot);
        }

        void _setContainerItem(int slot, ItemStack item) override {
            (void) slot;
            (void) item;
        }

    private:
        const PlayerInventory &mInventory;
        InventoryManager::InventoryId mId;
        int mSize;
    };

    bool furnaceItemsEqual(const ItemStack &left, const ItemStack &right) {
        return left.mDefinition == right.mDefinition && left.mBlockDefinition == right.mBlockDefinition
               && left.mCount == right.mCount && left.mDamage == right.mDamage && left.mTag == right.mTag;
    }

    Tag slotItemTag(const std::string &name) {
        const int16_t ANY_AUX = 32767;
        Tag item = Tag::ofCompound();
        item.putString("Name", name.find(':') == std::string::npos ? "minecraft:" + name : name);
        item.putShort("Aux", ANY_AUX);
        return item;
    }

    // the slots the client draws beside the mount, with the ghost item of each and what it takes
    Tag mountSlotsTag(const MobActor &mount) {
        Tag slots = Tag::ofList(Tag::Type::Compound);
        const json::Value *equippable = mount.getComponent("minecraft:equippable");
        const json::Value *definitions = equippable == nullptr ? nullptr : equippable->get("slots");
        if (definitions != nullptr && definitions->isArray()) {
            for (const auto &definition: definitions->mArray) {
                Tag accepted = Tag::ofList(Tag::Type::Compound);
                const json::Value *names = definition->get("accepted_items");
                if (names != nullptr && names->isArray()) {
                    for (const auto &name: names->mArray) {
                        Tag entry = Tag::ofCompound();
                        entry.put("slotItem", slotItemTag(name->string()));
                        accepted.addToList(std::move(entry));
                    }
                }
                Tag slot = Tag::ofCompound();
                slot.put("acceptedItems", std::move(accepted));
                if (const json::Value *item = definition->get("item"))
                    slot.put("item", slotItemTag(item->string()));
                const json::Value *number = definition->get("slot");
                slot.putInt("slotNumber", number == nullptr ? 0 : (int32_t) number->integer(0));
                slots.addToList(std::move(slot));
            }
        }
        Tag tag = Tag::ofCompound();
        tag.put("slots", std::move(slots));
        return tag;
    }
}

InventoryManager::InventoryManager()
        : mPlayer(nullptr), mSender(nullptr), mLastInventoryNetworkId(CONTAINER_ID_FIRST),
          mCurrentWindowType(ContainerType::Container), mWindowId(CONTAINER_ID_NONE),
          mWindowKind(WindowKind::None), mCraftingTablePosition(0, 0, 0),
          mFurnacePosition(0, 0, 0), mFurnaceKind(FurnaceKind::Furnace),
          mFurnaceContainerType(ContainerType::Furnace), mFurnaceBurnTime(0), mFurnaceMaxBurnTime(0),
          mFurnaceCookTime(0), mClientSelectedHotbarSlot(-1), mHasPendingCloseWindow(false),
          mPendingCloseWindowId(CONTAINER_ID_NONE), mHasPendingOpenMainInventory(false) {}

void InventoryManager::attach(ServerPlayer *player, ServerNetworkHandler *owner) {
    mPlayer = player;
    mOwner = owner;
    mSender = owner;
    mLastInventoryNetworkId = CONTAINER_ID_FIRST;
    mCurrentWindowType = ContainerType::Container;
    mWindowId = CONTAINER_ID_NONE;
    mWindowKind = WindowKind::None;
    mCraftingTablePosition = Vector3i(0, 0, 0);
    mCraftingTableLevel = nullptr;
    mAnvilPosition = Vector3i(0, 0, 0);
    mFurnacePosition = Vector3i(0, 0, 0);
    mFurnaceLevel = nullptr;
    mFurnaceKind = FurnaceKind::Furnace;
    mFurnaceContainerType = ContainerType::Furnace;
    mFurnaceBurnTime = 0;
    mFurnaceMaxBurnTime = 0;
    mFurnaceCookTime = 0;
    for (ItemStack &item: mFurnaceObservedItems)
        item = ItemStack::air();
    mClientSelectedHotbarSlot = -1;
    mHasPendingCloseWindow = false;
    mPendingCloseWindowId = CONTAINER_ID_NONE;
    mHasPendingOpenMainInventory = false;
    mBlockWindow.reset();
    mBlockScreens.clear();
    rerollEnchantSeed();
}

int InventoryManager::_getNewWindowId() {
    int next = (mLastInventoryNetworkId + 1) % CONTAINER_ID_LAST;
    if (next < CONTAINER_ID_FIRST) {
        next = CONTAINER_ID_FIRST;
    }

    mLastInventoryNetworkId = next;
    return mLastInventoryNetworkId;
}

int InventoryManager::_getWindowId(InventoryId inventory) const {
    switch (inventory) {
        case InventoryId::Inventory:
            return CONTAINER_ID_INVENTORY;
        case InventoryId::Offhand:
            return CONTAINER_ID_OFFHAND;
        case InventoryId::Armor:
            return CONTAINER_ID_ARMOR;
        case InventoryId::Cursor:
            return CONTAINER_ID_UI;
        case InventoryId::CraftingInput:
            return CONTAINER_ID_UI;
        case InventoryId::CraftingTableInput:
            return CONTAINER_ID_UI;
        case InventoryId::FurnaceInput:
            return mWindowKind == WindowKind::Furnace ? mWindowId : CONTAINER_ID_NONE;
    }
    return CONTAINER_ID_NONE;
}

int InventoryManager::_getSize(InventoryId inventory) const {
    switch (inventory) {
        case InventoryId::Inventory:
            return PlayerInventory::CONTAINER_SIZE;
        case InventoryId::Armor:
            return PlayerInventory::ARMOR_SIZE;
        case InventoryId::Offhand:
        case InventoryId::Cursor:
            return 1;
        case InventoryId::CraftingInput:
            return PlayerInventory::CRAFTING_SIZE;
        case InventoryId::CraftingTableInput:
            return CraftingTableInventory::SIZE;
        case InventoryId::FurnaceInput:
            return FurnaceInventory::SIZE;
    }
    return 0;
}

void InventoryManager::_sendContentPackets(int containerId, const Container &container) {
    const int size = container.getContainerSize();

    InventoryContentPacket content;
    content.mContainerId = containerId;
    content.mContents.reserve((size_t) size);
    for (int slot = 0; slot < size; slot++) {
        content.mContents.push_back(container.getContainerItem(slot));
    }
    content.mContainerNameData.mContainer = ContainerSlotType::AnvilInput;
    content.mStorageItem = ItemStack::air();
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), content);
    if (mWindowKind == WindowKind::BlockContainer && containerId == mWindowId) {
        mSyncedContainer = &container;
        mSyncedRevision = container.getRevision();
    }
}

void InventoryManager::_sendContentPackets(int containerId, InventoryId inventory) {
    _sendContentPackets(containerId, PlayerInventoryView(mPlayer->getInventory(), inventory, _getSize(inventory)));
}

void InventoryManager::_sendSlotPackets(int containerId, int netSlot, InventoryId inventory, int slot) {
    InventorySlotPacket packet;
    packet.mContainerId = containerId;
    packet.mSlot = netSlot;
    packet.mItem = itemAt(mPlayer->getInventory(), inventory, slot);
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
}

void InventoryManager::syncContents(InventoryId inventory) {
    if (mPlayer == nullptr || mSender == nullptr) {
        return;
    }

    if (inventory == InventoryId::Cursor) {
        _sendSlotPackets(CONTAINER_ID_UI, UI_SLOT_CURSOR, inventory, 0);
        return;
    }

    if (inventory == InventoryId::CraftingInput) {
        for (int slot = 0; slot < PlayerInventory::CRAFTING_SIZE; slot++) {
            _sendSlotPackets(CONTAINER_ID_UI, PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST + slot, inventory, slot);
        }
        return;
    }

    if (inventory == InventoryId::CraftingTableInput) {
        if (!isCraftingTableOpen()) {
            return;
        }
        for (int slot = 0; slot < CraftingTableInventory::SIZE; slot++) {
            _sendSlotPackets(CONTAINER_ID_UI, CraftingTableInventory::NETWORK_SLOT_FIRST + slot, inventory, slot);
        }
        return;
    }

    if (inventory == InventoryId::FurnaceInput) {
        if (!isFurnaceOpen()) {
            return;
        }
        _sendContentPackets(mWindowId, inventory);
        return;
    }

    _sendContentPackets(_getWindowId(inventory), inventory);
}

void InventoryManager::syncSlot(InventoryId inventory, int slot) {
    if (mPlayer == nullptr || mSender == nullptr) {
        return;
    }

    if (inventory == InventoryId::Cursor) {
        _sendSlotPackets(CONTAINER_ID_UI, UI_SLOT_CURSOR, inventory, 0);
        return;
    }

    if (inventory == InventoryId::CraftingInput) {
        if (slot < 0 || slot >= PlayerInventory::CRAFTING_SIZE) {
            return;
        }
        _sendSlotPackets(CONTAINER_ID_UI, PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST + slot, inventory, slot);
        return;
    }

    if (inventory == InventoryId::CraftingTableInput) {
        if (!isCraftingTableOpen() || slot < 0 || slot >= CraftingTableInventory::SIZE) {
            return;
        }
        _sendSlotPackets(CONTAINER_ID_UI, CraftingTableInventory::NETWORK_SLOT_FIRST + slot, inventory, slot);
        return;
    }

    if (inventory == InventoryId::FurnaceInput) {
        if (!isFurnaceOpen() || slot < 0 || slot >= FurnaceInventory::SIZE) {
            return;
        }
        _sendSlotPackets(mWindowId, slot, inventory, slot);
        return;
    }

    if (inventory == InventoryId::Offhand) {
        _sendContentPackets(CONTAINER_ID_OFFHAND, inventory);
        return;
    }

    _sendSlotPackets(_getWindowId(inventory), slot, inventory, slot);
}

void InventoryManager::syncBundle(const ItemStack &bundle, int32_t bundleId, const std::vector<ItemStack> &contents) {
    if (mPlayer == nullptr || mSender == nullptr || bundleId < 0) {
        return;
    }

    InventoryContentPacket content;
    content.mContainerId = CONTAINER_ID_REGISTRY;
    content.mContents = contents;
    content.mContainerNameData.mContainer = ContainerSlotType::DynamicContainer;
    content.mContainerNameData.mHasDynamicId = true;
    content.mContainerNameData.mDynamicId = bundleId;
    content.mStorageItem = bundle;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), content);
}

void InventoryManager::syncBundles() {
    if (mPlayer == nullptr || mSender == nullptr || mOwner == nullptr) {
        return;
    }

    const PlayerInventory &inventory = mPlayer->getInventory();
    for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot) {
        const ItemStack &item = inventory.getItem(slot);
        if (!BundleInventory::isBundle(item)) {
            continue;
        }
        syncBundle(item, BundleInventory::getBundleId(item),
                   BundleInventory::readContents(item, mOwner->getCodecContext()));
    }

    const ItemStack &offhand = inventory.getOffhand();
    if (BundleInventory::isBundle(offhand)) {
        syncBundle(offhand, BundleInventory::getBundleId(offhand),
                   BundleInventory::readContents(offhand, mOwner->getCodecContext()));
    }

    const ItemStack &cursor = inventory.getCursor();
    if (BundleInventory::isBundle(cursor)) {
        syncBundle(cursor, BundleInventory::getBundleId(cursor),
                   BundleInventory::readContents(cursor, mOwner->getCodecContext()));
    }

    Container *container = getContainer();
    if (container == nullptr) {
        return;
    }

    const int containerSize = container->getContainerSize();
    for (int slot = 0; slot < containerSize; ++slot) {
        const ItemStack &item = container->getContainerItem(slot);
        if (!BundleInventory::isBundle(item)) {
            continue;
        }
        syncBundle(item, BundleInventory::getBundleId(item),
                   BundleInventory::readContents(item, mOwner->getCodecContext()));
    }
}

void InventoryManager::syncAll() {
    if (mPlayer == nullptr || mSender == nullptr) {
        return;
    }

    syncContents(InventoryId::Inventory);
    syncContents(InventoryId::Offhand);
    syncContents(InventoryId::Armor);
    syncContents(InventoryId::CraftingInput);
    syncContents(InventoryId::Cursor);
    syncBundles();
    if (isFurnaceOpen()) {
        syncContents(InventoryId::FurnaceInput);
    }
}

BlockActorStore *InventoryManager::_blockActors() const {
    if (mOwner == nullptr || mPlayer == nullptr)
        return nullptr;

    return &mOwner->getLevelFor(*mPlayer).getBlockActors();
}

FurnaceBlockActor *InventoryManager::getOpenFurnace() const {
    if (mPlayer == nullptr || mOwner == nullptr || !isFurnaceOpen())
        return nullptr;

    Level &level = mOwner->getLevelFor(*mPlayer);
    return mFurnaceLevel == &level ? level.getBlockActors().find<FurnaceBlockActor>(mFurnacePosition) : nullptr;
}

void InventoryManager::_storeFurnaceState(bool clearLocal) {
    if (mPlayer == nullptr || !isFurnaceOpen()) {
        return;
    }

    // found, never created: by now the position may hold another block's actor, which creating one would replace
    FurnaceBlockActor *state = getOpenFurnace();
    for (int slot = 0; slot < FurnaceInventory::SIZE; ++slot) {
        const ItemStack &local = mPlayer->getInventory().getFurnaceItem(slot);
        const ItemStack &observed = mFurnaceObservedItems[(size_t) slot];
        if (state != nullptr && !furnaceItemsEqual(local, observed)) {
            touchColumn(mFurnacePosition);
            state->mInventory.mItems[(size_t) slot] = local;
            if (slot == FurnaceInventory::SLOT_OUTPUT && !observed.isAir()
                && (local.isAir() || local.mCount < observed.mCount))
                _releaseFurnaceExperience(*mOwner, *state);
        }
        mFurnaceObservedItems[(size_t) slot] = local;
        if (clearLocal) {
            mPlayer->getInventory().setFurnaceItem(slot, ItemStack::air());
            mFurnaceObservedItems[(size_t) slot] = ItemStack::air();
        }
    }
}

void InventoryManager::_releaseFurnaceExperience(ServerNetworkHandler &owner, FurnaceBlockActor &furnace) {
    Level *level = furnace.getLevel();
    const int32_t experience = furnace.takeStoredExperience();
    if (level == nullptr || experience <= 0)
        return;

    const Vector3i &position = furnace.getPosition();
    owner.spawnExperienceOrbs(*level,
                              Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f),
                              experience);
}

namespace {
    bool isWoodLike(const std::string &id) {
        return id == "minecraft:wood"
               || id.find("oak_") != std::string::npos || id.find("spruce_") != std::string::npos
               || id.find("birch_") != std::string::npos || id.find("jungle_") != std::string::npos
               || id.find("acacia_") != std::string::npos || id.find("dark_oak_") != std::string::npos
               || id.find("mangrove_") != std::string::npos || id.find("cherry_") != std::string::npos
               || id.find("bamboo_") != std::string::npos || id.find("pale_oak_") != std::string::npos
               || id.find("poplar_") != std::string::npos;
    }

    int fuelTime(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr) {
            return 0;
        }
        const std::string id = item.mDefinition->getIdentifier();
        if (const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(id))
            return custom->mHasFuel ? (int) std::lround(custom->mFuelDuration * 20.0f) : 0;
        if (const auto *fuel = ItemDataTable::getComponents(id).get<FuelItemComponent>())
            return fuel->getBurnTimeTicks();
        struct FuelDefinition {
            const char *mIdentifier;
            int mTicks;
        };
        static const FuelDefinition fuels[] = {
                {"minecraft:scaffolding", 50}, {"minecraft:ladder", 300},
                {"minecraft:mangrove_propagule", 100}, {"minecraft:azalea", 100},
                {"minecraft:flowering_azalea", 100}, {"minecraft:deadbush", 100},
                {"minecraft:leaf_litter", 100}, {"minecraft:short_dry_grass", 100},
                {"minecraft:tall_dry_grass", 100}, {"minecraft:crossbow", 200},
                {BlockNames::BAMBOO_BLOCK, 300}, {BlockNames::STRIPPED_BAMBOO_BLOCK, 300},
                {BlockNames::MANGROVE_ROOTS, 300}, {BlockNames::CHISELED_BOOKSHELF, 300},
                {BlockNames::COMPOSTER, 300}, {BlockNames::LECTERN, 300}, {BlockNames::LOOM, 300}};
        for (const FuelDefinition &fuel: fuels) {
            if (id == fuel.mIdentifier)
                return fuel.mTicks;
        }
        if (id == "minecraft:lava_bucket")
            return 20000;
        if (id == "minecraft:coal_block")
            return 16000;
        if (id == "minecraft:coal" || id == "minecraft:charcoal")
            return 1600;
        if (id == "minecraft:blaze_rod")
            return 2400;
        if (id == "minecraft:dried_kelp_block")
            return 4000;
        if (id == "minecraft:bamboo")
            return 50;
        if (id == "minecraft:stick")
            return 100;
        if (id == "minecraft:bowl" || id == "minecraft:bow" || FishingRodItem::matches(id))
            return 200;
        const auto &tags = CraftingRecipeTable::getItemTags(id);
        if (std::find(tags.begin(), tags.end(), "minecraft:boat") != tags.end())
            return 1200;
        if (id == "minecraft:wooden_sword" || id == "minecraft:wooden_pickaxe" || id == "minecraft:wooden_axe"
            || id == "minecraft:wooden_shovel" || id == "minecraft:wooden_hoe")
            return 200;
        if (isWoodLike(id) && VanillaBlocks::getAs<SlabBlock>(id) != nullptr)
            return 300;
        if (isWoodLike(id)
            && (id.find("_planks") != std::string::npos || id.find("_log") != std::string::npos
                || id.find("_wood") != std::string::npos || id.find("_stem") != std::string::npos
                || id.find("_hyphae") != std::string::npos || id.find("_mosaic") != std::string::npos
                || id == "minecraft:wood"))
            return 300;
        if (std::find(tags.begin(), tags.end(), "minecraft:hanging_sign") != tags.end())
            return isWoodLike(id) ? 800 : 0;
        if (isWoodLike(id) && id.find("_sign") != std::string::npos)
            return 200;
        if (isWoodLike(id) && id.find("_door") != std::string::npos)
            return 200;
        if (isWoodLike(id) && id.find("_button") != std::string::npos)
            return 100;
        if (isWoodLike(id)
            && (id.find("_trapdoor") != std::string::npos || VanillaBlocks::getAs<FenceBlock>(id) != nullptr
                || VanillaBlocks::getAs<FenceGateBlock>(id) != nullptr
                || id.find("_pressure_plate") != std::string::npos || id.find("_stairs") != std::string::npos
                || id.ends_with("_shelf")))
            return 300;
        if (id.find("wooden_") != std::string::npos)
            return 200;
        if (id.find("_sapling") != std::string::npos)
            return 100;
        if (id == "minecraft:bookshelf" || id == "minecraft:crafting_table" || id == "minecraft:cartography_table"
            || id == "minecraft:fletching_table" || id == "minecraft:smithing_table" || id == "minecraft:chest"
            || id == "minecraft:trapped_chest" || id == "minecraft:barrel" || id == "minecraft:jukebox"
            || id == "minecraft:noteblock" || id == "minecraft:daylight_detector" || id == "minecraft:banner"
            || id.find("_banner") != std::string::npos)
            return 300;
        return 0;
    }

    bool stackMatches(const ItemStack &left, const ItemStack &right) {
        return !left.isAir() && !right.isAir() && PlayerInventory::canStack(left, right);
    }

    std::string litIdentifier(const std::string &identifier, bool lit) {
        if (identifier == "minecraft:furnace" || identifier == "minecraft:lit_furnace") {
            return lit ? "minecraft:lit_furnace" : "minecraft:furnace";
        }
        if (identifier == "minecraft:blast_furnace" || identifier == "minecraft:lit_blast_furnace") {
            return lit ? "minecraft:lit_blast_furnace" : "minecraft:blast_furnace";
        }
        if (identifier == "minecraft:smoker" || identifier == "minecraft:lit_smoker") {
            return lit ? "minecraft:lit_smoker" : "minecraft:smoker";
        }
        return identifier;
    }

    void updateLitState(ServerNetworkHandler &owner, Level &level, const Vector3i &position, bool lit) {
        const BlockState state = level.getBlockState(position.x, position.y, position.z);
        const std::string identifier = litIdentifier(state.mName, lit);
        if (identifier == state.mName) {
            return;
        }
        const BlockState updated(identifier, state.mStates);
        level.setBlockState(position.x, position.y, position.z, updated);
        UpdateBlockPacket packet;
        packet.mBlockPosition = position;
        packet.mRuntimeId = (uint32_t) BlockStateHasher::hash(updated.mName, updated.mStates);
        packet.mFlags = UpdateBlockPacket::Flag::All;
        packet.mDataLayer = 0;
        BlockActionHandler::broadcastToViewers(
                owner, level, Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f),
                packet);
    }

    const char *furnaceRecipeBlock(FurnaceKind kind) {
        switch (kind) {
            case FurnaceKind::BlastFurnace:
                return "blast_furnace";
            case FurnaceKind::Smoker:
                return "smoker";
            default:
                return "furnace";
        }
    }

    const FurnaceRecipeData *findFurnaceRecipe(const ItemStack &input, FurnaceKind kind) {
        if (input.isAir() || input.mDefinition == nullptr) {
            return nullptr;
        }

        // by input item, in table order: a furnace asks every tick, and the table holds all smelting recipes
        static const std::unordered_map<std::string, std::vector<const FurnaceRecipeData *>> byInput = [] {
            std::unordered_map<std::string, std::vector<const FurnaceRecipeData *>> index;
            const FurnaceRecipeData *recipes = CraftingRecipeTable::getFurnaceRecipes();
            const size_t recipeCount = CraftingRecipeTable::getFurnaceRecipeCount();
            for (size_t position = 0; position < recipeCount; ++position) {
                if (recipes[position].mInputItemId != nullptr)
                    index[recipes[position].mInputItemId].push_back(&recipes[position]);
            }
            return index;
        }();

        const auto found = byInput.find(input.mDefinition->getIdentifier());
        if (found == byInput.end())
            return nullptr;

        for (const FurnaceRecipeData *candidate: found->second) {
            if (std::string(candidate->mBlockName) != furnaceRecipeBlock(kind)
                || (candidate->mInputAuxValue >= 0 && input.mDamage != candidate->mInputAuxValue)
                || input.mCount < candidate->mInputCount)
                continue;
            return candidate;
        }
        return nullptr;
    }

    bool sameFurnaceItem(const ItemStack &left, const ItemStack &right) {
        return furnaceItemsEqual(left, right);
    }

    // everyone with the furnace open as the kelp block catches
    void awardKelpFuel(ServerNetworkHandler &owner, const Level &level, const Vector3i &position) {
        for (auto &entry: owner.getPlayers()) {
            const InventoryManager &manager = entry.second.getInventoryManager();
            if (manager.isFurnaceOpen() && manager.getFurnacePosition() == position && entry.second.isIn(level))
                PlayerAchievements::award(owner, entry.second, AchievementId::AlternativeFuel);
        }
    }

    bool tickFurnaceState(ServerNetworkHandler &owner, const Vector3i &position, FurnaceBlockActor &state) {
        Level *level = state.getLevel();
        if (level == nullptr || !FurnaceBlock::matches(level->getBlockState(position.x, position.y, position.z))) {
            state.mBurnTime = 0;
            state.mCookTime = 0;
            state.mMaxBurnTime = 0;
            return false;
        }

        const FurnaceRecipeData *recipe =
                findFurnaceRecipe(state.mInventory.mItems[FurnaceInventory::SLOT_INPUT], state.mKind);
        ItemStack result = ItemStack::air();
        if (recipe != nullptr) {
            result.mDefinition = owner.getItemDefinitions().getDefinition(recipe->mOutputItemId);
            result.mBlockDefinition = owner.getBlockDefinitions().getDefinition(recipe->mOutputItemId);
            result.mDamage = 0;
            result.mCount = recipe->mOutputCount;
        }

        const ItemStack &input = state.mInventory.mItems[FurnaceInventory::SLOT_INPUT];
        const ItemStack &currentOutput = state.mInventory.mItems[FurnaceInventory::SLOT_OUTPUT];
        const bool canSmelt = recipe != nullptr && !result.isAir()
                              && (currentOutput.isAir()
                                  || (stackMatches(currentOutput, result)
                                      && currentOutput.mCount + result.mCount
                                                 <= PlayerInventory::getMaxStackSize(currentOutput)));
        const int previousBurn = state.mBurnTime;
        const int previousCook = state.mCookTime;
        const int previousMaxBurn = state.mMaxBurnTime;
        const std::array<ItemStack, FurnaceInventory::SIZE> previousItems = state.mInventory.mItems;

        if (state.mBurnTime <= 0 && canSmelt) {
            ItemStack fuel = state.mInventory.mItems[FurnaceInventory::SLOT_FUEL];
            int duration = fuelTime(fuel);
            // smokers and blast furnaces burn fuel twice as fast as a regular furnace
            if (duration > 0 && state.mKind != FurnaceKind::Furnace)
                duration = std::max(1, duration / 2);
            if (duration > 0 && fuel.mCount > 0) {
                EventSignal<FurnaceBurnBeforeEvent> &burn = owner.getEventBus().before().mFurnaceBurn;
                if (burn.hasSubscribers()) {
                    FurnaceBurnBeforeEvent burnEvent(*level, position, fuel, duration);
                    burn.emit(burnEvent);
                    duration = burnEvent.isCancelled() ? 0 : burnEvent.mBurnTime;
                }
            }
            if (duration > 0 && fuel.mCount > 0) {
                state.mBurnTime = duration;
                state.mMaxBurnTime = duration;
                if (fuel.mDefinition != nullptr && fuel.mDefinition->getIdentifier() == "minecraft:dried_kelp_block")
                    awardKelpFuel(owner, *level, position);
                --fuel.mCount;
                if (fuel.mCount <= 0) {
                    if (fuel.mDefinition != nullptr && fuel.mDefinition->getIdentifier() == "minecraft:lava_bucket") {
                        fuel = ItemStack::air();
                        fuel.mDefinition = owner.getItemDefinitions().getDefinition("minecraft:bucket");
                        fuel.mBlockDefinition = owner.getBlockDefinitions().getDefinition("minecraft:bucket");
                        fuel.mCount = fuel.mDefinition == nullptr ? 0 : 1;
                    } else {
                        fuel = ItemStack::air();
                    }
                }
                state.mInventory.mItems[FurnaceInventory::SLOT_FUEL] = std::move(fuel);
            }
        }

        if (state.mBurnTime > 0) {
            --state.mBurnTime;
            if (canSmelt) {
                ++state.mCookTime;
                const int duration = FurnaceInventory::cookDuration(state.mKind);
                if (state.mCookTime >= duration) {
                    ItemStack smelted = result;
                    bool allowed = true;
                    EventSignal<FurnaceSmeltBeforeEvent> &smelt = owner.getEventBus().before().mFurnaceSmelt;
                    if (smelt.hasSubscribers()) {
                        FurnaceSmeltBeforeEvent smeltEvent(*level, position, input, smelted);
                        smelt.emit(smeltEvent);
                        allowed = !smeltEvent.isCancelled() && !smelted.isAir()
                                  && (currentOutput.isAir() || stackMatches(currentOutput, smelted));
                    }

                    if (allowed) {
                        state.mStoredExperience += FurnaceExperience::get(*recipe);

                        ItemStack produced = smelted;
                        if (!currentOutput.isAir())
                            produced.mCount += currentOutput.mCount;
                        state.mInventory.mItems[FurnaceInventory::SLOT_OUTPUT] = std::move(produced);

                        ItemStack &bucket = state.mInventory.mItems[FurnaceInventory::SLOT_FUEL];
                        if (input.mDefinition != nullptr && input.mDefinition->getIdentifier() == BlockNames::WET_SPONGE
                            && bucket.mCount == 1 && BucketItem::getContent(bucket) == BucketItem::Content::Empty)
                            bucket = owner.createItemStack("minecraft:water_bucket", 1);

                        ItemStack consumed = input;
                        consumed.mCount -= recipe->mInputCount;
                        if (consumed.mCount <= 0)
                            consumed = ItemStack::air();
                        state.mInventory.mItems[FurnaceInventory::SLOT_INPUT] = std::move(consumed);
                    }
                    state.mCookTime -= duration;
                }
            } else if (state.mBurnTime <= 0) {
                state.mBurnTime = 0;
                state.mCookTime = 0;
                state.mMaxBurnTime = 0;
            } else {
                state.mCookTime = 0;
            }
        } else {
            state.mBurnTime = 0;
            state.mCookTime = 0;
            state.mMaxBurnTime = 0;
        }

        const std::string currentIdentifier = level->getBlockState(position.x, position.y, position.z).mName;
        const bool isLit = currentIdentifier == "minecraft:lit_furnace"
                           || currentIdentifier == "minecraft:lit_blast_furnace"
                           || currentIdentifier == "minecraft:lit_smoker";
        if (state.mBurnTime > 0 && (previousBurn == 0 || !isLit))
            updateLitState(owner, *level, position, true);
        // one lit by a command or a script, with no fuel, stays lit
        else if (state.mBurnTime == 0 && previousBurn > 0 && isLit)
            updateLitState(owner, *level, position, false);

        if (previousBurn == state.mBurnTime && previousCook == state.mCookTime
            && previousMaxBurn == state.mMaxBurnTime) {
            for (int slot = 0; slot < FurnaceInventory::SIZE; ++slot) {
                if (!sameFurnaceItem(previousItems[(size_t) slot], state.mInventory.mItems[(size_t) slot]))
                    return true;
            }
            return false;
        }
        return true;
    }
}

int InventoryManager::getFuelTime(const ItemStack &item) {
    return fuelTime(item);
}

void InventoryManager::tickContainer(ServerNetworkHandler &owner) {
    if (mPlayer == nullptr || mPluginWindow != nullptr || mContainerActorId != -1
        || !isContainerOpenIn(owner.getLevelFor(*mPlayer)))
        return;

    // whatever took the block away, a command or a script too
    BlockActorStore *blockActors = _blockActors();
    if (blockActors != nullptr && blockActors->find(mContainerPosition) == nullptr)
        onCurrentWindowRemove();
}

void InventoryManager::tickFurnace(ServerNetworkHandler &owner) {
    if (mPlayer == nullptr || !isFurnaceOpen()) {
        return;
    }

    Level &level = owner.getLevelFor(*mPlayer);
    FurnaceBlockActor *furnace = getOpenFurnace();
    if (furnace == nullptr
        || !FurnaceBlock::matches(level.getBlockState(mFurnacePosition.x, mFurnacePosition.y, mFurnacePosition.z))) {
        onCurrentWindowRemove();
        return;
    }

    FurnaceBlockActor &state = *furnace;
    PlayerInventory &inventory = mPlayer->getInventory();
    const int previousBurn = mFurnaceBurnTime;
    const int previousMaxBurn = mFurnaceMaxBurnTime;
    const int previousCook = mFurnaceCookTime;
    const std::array<ItemStack, FurnaceInventory::SIZE> previousItems = {
            inventory.getFurnaceItem(FurnaceInventory::SLOT_INPUT),
            inventory.getFurnaceItem(FurnaceInventory::SLOT_FUEL),
            inventory.getFurnaceItem(FurnaceInventory::SLOT_OUTPUT)};
    mFurnaceBurnTime = state.mBurnTime;
    mFurnaceMaxBurnTime = state.mMaxBurnTime;
    mFurnaceCookTime = state.mCookTime;
    for (int slot = 0; slot < FurnaceInventory::SIZE; ++slot) {
        if (!sameFurnaceItem(previousItems[(size_t) slot], state.mInventory.mItems[(size_t) slot]))
            inventory.setFurnaceItem(slot, state.mInventory.mItems[(size_t) slot]);
        mFurnaceObservedItems[(size_t) slot] = inventory.getFurnaceItem(slot);
    }
    if (!sameFurnaceItem(previousItems[FurnaceInventory::SLOT_INPUT],
                         inventory.getFurnaceItem(FurnaceInventory::SLOT_INPUT))) {
        syncSlot(InventoryId::FurnaceInput, FurnaceInventory::SLOT_INPUT);
    }
    if (!sameFurnaceItem(previousItems[FurnaceInventory::SLOT_FUEL],
                         inventory.getFurnaceItem(FurnaceInventory::SLOT_FUEL))) {
        syncSlot(InventoryId::FurnaceInput, FurnaceInventory::SLOT_FUEL);
    }
    if (!sameFurnaceItem(previousItems[FurnaceInventory::SLOT_OUTPUT],
                         inventory.getFurnaceItem(FurnaceInventory::SLOT_OUTPUT))) {
        syncSlot(InventoryId::FurnaceInput, FurnaceInventory::SLOT_OUTPUT);
    }
    if (previousCook != mFurnaceCookTime) {
        ContainerSetDataPacket packet;
        packet.mWindowId = (int8_t) mWindowId;
        packet.mProperty = 0;
        packet.mValue = mFurnaceCookTime;
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
    if (previousBurn != mFurnaceBurnTime) {
        ContainerSetDataPacket packet;
        packet.mWindowId = (int8_t) mWindowId;
        packet.mProperty = 1;
        packet.mValue = mFurnaceBurnTime;
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
    if (previousMaxBurn != mFurnaceMaxBurnTime) {
        ContainerSetDataPacket packet;
        packet.mWindowId = (int8_t) mWindowId;
        packet.mProperty = 2;
        packet.mValue = mFurnaceMaxBurnTime;
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
}

void InventoryManager::loadFurnaceView() {
    const FurnaceBlockActor *state = getOpenFurnace();
    if (state == nullptr)
        return;

    for (int slot = 0; slot < FurnaceInventory::SIZE; ++slot) {
        mPlayer->getInventory().setFurnaceItem(slot, state->mInventory.mItems[(size_t) slot]);
        mFurnaceObservedItems[(size_t) slot] = state->mInventory.mItems[(size_t) slot];
    }
}

void InventoryManager::storeFurnaceView(ServerNetworkHandler &owner) {
    if (mPlayer == nullptr || !isFurnaceOpen())
        return;

    _storeFurnaceState(false);

    Level &level = owner.getLevelFor(*mPlayer);
    for (auto &entry: owner.getPlayers()) {
        InventoryManager &manager = entry.second.getInventoryManager();
        if (&manager != this && manager.isFurnaceOpen() && manager.getFurnacePosition() == mFurnacePosition
            && &owner.getLevelFor(entry.second) == &level)
            manager.tickFurnace(owner);
    }
}

void InventoryManager::tickStoredFurnace(ServerNetworkHandler &owner, FurnaceBlockActor &furnace) {
    tickFurnaceState(owner, furnace.getPosition(), furnace);
}

void InventoryManager::onFurnaceBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
    for (auto &entry: owner.getPlayers()) {
        InventoryManager &manager = entry.second.getInventoryManager();
        if (manager.isFurnaceOpen() && manager.getFurnacePosition() == position
            && &owner.getLevelFor(entry.second) == &level)
            manager.onCurrentWindowRemove();
    }

    FurnaceBlockActor *furnace = level.getBlockActors().find<FurnaceBlockActor>(position);
    if (furnace == nullptr)
        return;

    const Vector3f dropPosition((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
    for (const ItemStack &item: furnace->mInventory.mItems) {
        if (!item.isAir() && item.mCount > 0)
            owner.dropItem(level, dropPosition, item, Vector3f(0.0f, 0.2f, 0.0f), ItemActor::DEFAULT_PICKUP_DELAY);
    }
    _releaseFurnaceExperience(owner, *furnace);
    level.getBlockActors().remove(position);
}

void InventoryManager::_sendOutputPacket(const ItemStack &item) {
    InventorySlotPacket packet;
    packet.mContainerId = CONTAINER_ID_UI;
    packet.mSlot = CraftingTableInventory::CREATED_OUTPUT_NETWORK_SLOT;
    packet.mItem = item;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
}

void InventoryManager::syncCraftingTableState(const std::vector<ItemStack> &recipeOutputs,
                                              const std::vector<uint32_t> &recipeSourceIndices) {
    if (mPlayer == nullptr || mSender == nullptr || !isCraftingTableOpen()) {
        return;
    }

    syncContents(InventoryId::CraftingTableInput);
    const ItemStack result = CraftingManager::findResult(mPlayer->getInventory().getCraftingTableContents(), 3,
                                                         recipeOutputs, recipeSourceIndices);
    _sendOutputPacket(result);
}

void InventoryManager::syncCraftingPreview(const std::vector<ItemStack> &recipeOutputs,
                                           const std::vector<uint32_t> &recipeSourceIndices) {
    if (mPlayer == nullptr || mSender == nullptr) {
        return;
    }

    const std::vector<ItemStack> &contents = isCraftingTableOpen() ? mPlayer->getInventory().getCraftingTableContents()
                                                                   : mPlayer->getInventory().getCraftingContents();
    const int gridWidth = isCraftingTableOpen() ? 3 : 2;
    const ItemStack result = CraftingManager::findResult(contents, gridWidth, recipeOutputs, recipeSourceIndices);
    _sendOutputPacket(result);
}

void InventoryManager::onClientSelectHotbarSlot(int slot) {
    mClientSelectedHotbarSlot = slot;
}

void InventoryManager::syncSelectedHotbarSlot() {
    if (mPlayer == nullptr || mSender == nullptr) {
        return;
    }

    const PlayerInventory &inventory = mPlayer->getInventory();
    const int selected = inventory.getSelectedSlot();
    if (selected == mClientSelectedHotbarSlot) {
        return;
    }

    MobEquipmentPacket equipment;
    equipment.mRuntimeActorId = (int64_t) mPlayer->getRuntimeId();
    equipment.mItem = inventory.getItemInHand();
    equipment.mInventorySlot = selected;
    equipment.mHotbarSlot = selected;
    equipment.mContainerId = CONTAINER_ID_INVENTORY;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), equipment);

    mClientSelectedHotbarSlot = selected;
}

void InventoryManager::onCurrentWindowRemove() {
    if (mPlayer == nullptr || mSender == nullptr || mClosingWindow || mHasPendingCloseWindow) {
        return;
    }

    const int currentWindowId = mWindowId;
    if (currentWindowId == CONTAINER_ID_NONE) {
        return;
    }

    ContainerClosePacket close;
    close.mWindowId = (int8_t) currentWindowId;
    close.mType = mCurrentWindowType;
    close.mServerInitiated = true;
    mPendingCloseWindowId = currentWindowId;
    mHasPendingCloseWindow = true;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), close);
    if (mWindowId != currentWindowId)
        return;
    if (const auto closed = _closeCurrentWindow(true))
        _notifyBlockWindowClosed(*closed);
}

std::optional<InventoryManager::BlockWindow> InventoryManager::_closeCurrentWindow(bool serverInitiated) {
    mClosingWindow = true;
    struct Reset {
        bool &mClosing;
        ~Reset() { mClosing = false; }
    } reset{mClosingWindow};

    switch (mWindowKind) {
        case WindowKind::Trade:
            _closeTrade();
            break;
        case WindowKind::CraftingTable:
            mCraftingTableLevel = nullptr;
            if (serverInitiated)
                _returnCraftingTableItems();
            break;
        case WindowKind::Anvil:
            _closeAnvil();
            break;
        case WindowKind::Furnace:
            _storeFurnaceState(true);
            mFurnaceLevel = nullptr;
            if (mOwner != nullptr && mPlayer != nullptr)
                mOwner->getScriptEngine().onBlockContainerClosed(mOwner->getLevelFor(*mPlayer), mFurnacePosition,
                                                                 *mPlayer);
            mFurnaceBurnTime = 0;
            mFurnaceMaxBurnTime = 0;
            mFurnaceCookTime = 0;
            for (ItemStack &item: mFurnaceObservedItems)
                item = ItemStack::air();
            break;
        case WindowKind::BlockContainer:
            _closeContainerWindow();
            mContainerLevel = nullptr;
            break;
        case WindowKind::MainInventory:
        case WindowKind::None:
            break;
    }
    mWindowId = CONTAINER_ID_NONE;
    mWindowKind = WindowKind::None;
    return std::exchange(mBlockWindow, std::nullopt);
}

bool InventoryManager::_hasOpenWindow() const {
    return mWindowKind != WindowKind::None || mHasPendingCloseWindow || mVirtualContainer != nullptr
           || mOpeningBlockWindow || mClosingWindow || mClosingAllWindows;
}

void InventoryManager::_returnCraftingTableItems() {
    if (mPlayer == nullptr || mOwner == nullptr)
        return;

    PlayerInventory &inventory = mPlayer->getInventory();
    for (int slot = 0; slot < PlayerInventory::CRAFTING_TABLE_SIZE; ++slot) {
        ItemStack item = inventory.getCraftingTableItem(slot);
        if (item.isAir())
            continue;
        inventory.setCraftingTableItem(slot, ItemStack::air());
        _returnToInventory(std::move(item));
    }
}

bool InventoryManager::_allowPluginOpen(const Vector3i &position) {
    if (mOwner == nullptr || mPlayer == nullptr)
        return true;

    EventSignal<BlockContainerOpenBeforeEvent> &open = mOwner->getEventBus().before().mBlockContainerOpen;
    if (!open.hasSubscribers())
        return true;

    Level &level = mOwner->getLevelFor(*mPlayer);
    BlockContainerOpenBeforeEvent event(*mPlayer, level, position);
    {
        mOpeningBlockWindow = true;
        struct Reset {
            bool &mOpening;
            ~Reset() { mOpening = false; }
        } reset{mOpeningBlockWindow};
        open.emit(event);
    }
    return !event.isCancelled() && &mOwner->getLevelFor(*mPlayer) == &level;
}

int InventoryManager::_beginBlockWindow(WindowKind kind, ContainerType type, const Vector3i &position) {
    mWindowId = _getNewWindowId();
    mWindowKind = kind;
    mCurrentWindowType = type;
    if (mOwner != nullptr)
        mBlockWindow = BlockWindow{&mOwner->getLevelFor(*mPlayer), position};
    return mWindowId;
}

void InventoryManager::closeAllWindows() {
    if (mClosingWindow || mClosingAllWindows)
        return;
    mClosingAllWindows = true;
    struct Reset {
        bool &mClosing;
        ~Reset() { mClosing = false; }
    } reset{mClosingAllWindows};

    if (mVirtualContainer != nullptr)
        _finishVirtualContainer(VirtualContainerCloseReason::PlayerLeft);
    mHasPendingOpenMainInventory = false;
    mHasPendingCloseWindow = false;
    mPendingCloseWindowId = CONTAINER_ID_NONE;
    const auto blockScreens = std::exchange(mBlockScreens, {});
    if (mWindowKind != WindowKind::None)
        onClientRemoveWindow(mWindowId);
    for (const BlockScreen &screen: blockScreens)
        _notifyBlockWindowClosed(screen.mBlock);
}

void InventoryManager::_notifyBlockWindowClosed(const BlockWindow &window) {
    if (mOwner == nullptr || mPlayer == nullptr)
        return;

    EventSignal<BlockContainerCloseAfterEvent> &close = mOwner->getEventBus().after().mBlockContainerClose;
    if (!close.hasSubscribers() || !Level::exists(window.mLevel))
        return;

    BlockContainerCloseAfterEvent closeEvent(*mPlayer, *window.mLevel, window.mPosition);
    close.emit(closeEvent);
}

bool InventoryManager::onClientOpenCraftingTable(const Vector3i &position) {
    if (mPlayer == nullptr || mSender == nullptr) {
        return false;
    }

    if (mWindowKind == WindowKind::CraftingTable) {
        return mCraftingTablePosition == position;
    }

    if (_hasOpenWindow()) {
        return false;
    }

    if (!_allowPluginOpen(position))
        return false;

    const int windowId = _beginBlockWindow(WindowKind::CraftingTable, ContainerType::Workbench, position);
    mCraftingTablePosition = position;
    mCraftingTableLevel = mOwner == nullptr ? nullptr : &mOwner->getLevelFor(*mPlayer);

    ContainerOpenPacket open;
    open.mWindowId = (int8_t) windowId;
    open.mType = ContainerType::Workbench;
    open.mBlockPosition = position;
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    return true;
}

bool InventoryManager::onClientOpenAnvil(const Vector3i &position) {
    return _openWorkbench(ContainerType::Anvil, position);
}

bool InventoryManager::onClientOpenCartography(const Vector3i &position) {
    return _openWorkbench(ContainerType::Cartography, position);
}

bool InventoryManager::onClientOpenGrindstone(const Vector3i &position) {
    if (mPlayer == nullptr || mOwner == nullptr)
        return false;
    const Level &level = mOwner->getLevelFor(*mPlayer);
    if (isGrindstoneOpen() && !isGrindstoneOpenIn(level)) {
        onCurrentWindowRemove();
        return false;
    }
    return _openWorkbench(ContainerType::Grindstone, position);
}

bool InventoryManager::isGrindstoneOpen() const {
    return mWindowKind == WindowKind::Anvil && mAnvilWindowType == ContainerType::Grindstone;
}

bool InventoryManager::isGrindstoneOpenIn(const Level &level) const {
    return isGrindstoneOpen() && mWorkbenchLevel == &level;
}

void InventoryManager::syncGrindstoneInputs() {
    if (mPlayer == nullptr || mSender == nullptr || !isGrindstoneOpen())
        return;
    for (int index = 0; index < PlayerInventory::GRINDSTONE_SIZE; ++index) {
        InventorySlotPacket packet;
        packet.mContainerId = CONTAINER_ID_UI;
        packet.mSlot = PlayerInventory::GRINDSTONE_FIRST_SLOT + index;
        packet.mItem = mPlayer->getInventory().getGrindstoneItem(index);
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
}

bool InventoryManager::onClientOpenLoom(const Vector3i &position) {
    if (mPlayer == nullptr || mOwner == nullptr)
        return false;
    const Level &level = mOwner->getLevelFor(*mPlayer);
    if (isLoomOpen() && !isLoomOpenIn(level)) {
        onCurrentWindowRemove();
        return false;
    }
    return _openWorkbench(ContainerType::Loom, position);
}

bool InventoryManager::isLoomOpen() const {
    return mWindowKind == WindowKind::Anvil && mAnvilWindowType == ContainerType::Loom;
}

bool InventoryManager::isLoomOpenIn(const Level &level) const {
    return isLoomOpen() && mWorkbenchLevel == &level;
}

void InventoryManager::syncLoomInputs() {
    if (mPlayer == nullptr || mSender == nullptr || !isLoomOpen())
        return;
    for (int index = 0; index < PlayerInventory::LOOM_SIZE; ++index) {
        InventorySlotPacket packet;
        packet.mContainerId = CONTAINER_ID_UI;
        packet.mSlot = PlayerInventory::LOOM_FIRST_SLOT + index;
        packet.mItem = mPlayer->getInventory().getLoomItem(index);
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
}

bool InventoryManager::onClientOpenChemistryTable(ContainerType type, const Vector3i &position) {
    return _openWorkbench(type, position);
}

bool InventoryManager::isChemistryTableOpen() const {
    return getOpenChemistryTable() != ContainerType::None;
}

ContainerType InventoryManager::getOpenChemistryTable() const {
    if (mWindowKind != WindowKind::Anvil)
        return ContainerType::None;
    switch (mAnvilWindowType) {
        case ContainerType::CompoundCreator:
        case ContainerType::ElementConstructor:
        case ContainerType::MaterialReducer:
            return mAnvilWindowType;
        default:
            return ContainerType::None;
    }
}

bool InventoryManager::onClientOpenSmithing(const Vector3i &position) {
    return _openWorkbench(ContainerType::SmithingTable, position);
}

bool InventoryManager::isSmithingOpen() const {
    return mWindowKind == WindowKind::Anvil && mAnvilWindowType == ContainerType::SmithingTable;
}

void InventoryManager::syncSmithingInputs() {
    if (mPlayer == nullptr || mSender == nullptr || !isSmithingOpen())
        return;
    for (int index = 0; index < PlayerInventory::SMITHING_SIZE; ++index) {
        InventorySlotPacket packet;
        packet.mContainerId = CONTAINER_ID_UI;
        packet.mSlot = PlayerInventory::SMITHING_FIRST_SLOT + index;
        packet.mItem = mPlayer->getInventory().getSmithingItem(index);
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
}

bool InventoryManager::onClientOpenStonecutter(const Vector3i &position) {
    return _openWorkbench(ContainerType::Stonecutter, position);
}

// temporary workbenches share one window and return their inputs when closed
bool InventoryManager::_openWorkbench(ContainerType type, const Vector3i &position) {
    if (mPlayer == nullptr || mSender == nullptr)
        return false;

    const Level *level = mOwner == nullptr ? nullptr : &mOwner->getLevelFor(*mPlayer);
    if (mWindowKind == WindowKind::Anvil)
        return mAnvilWindowType == type && mAnvilPosition == position && mWorkbenchLevel == level;

    if (_hasOpenWindow())
        return false;

    if (!_allowPluginOpen(position))
        return false;

    const int windowId = _beginBlockWindow(WindowKind::Anvil, type, position);
    mAnvilWindowType = type;
    mAnvilPosition = position;
    mWorkbenchLevel = level;
    mStonecutterSelectedRecipe = 0;

    ContainerOpenPacket open;
    open.mWindowId = (int8_t) windowId;
    open.mType = type;
    open.mBlockPosition = position;
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    return true;
}

bool InventoryManager::isWorkbenchOpenIn(const Level &level) const {
    return mWindowKind == WindowKind::Anvil && mWorkbenchLevel == &level;
}

bool InventoryManager::isAnvilOpen() const {
    return mWindowKind == WindowKind::Anvil && mAnvilWindowType == ContainerType::Anvil;
}

bool InventoryManager::isCartographyOpen() const {
    return mWindowKind == WindowKind::Anvil && mAnvilWindowType == ContainerType::Cartography;
}

bool InventoryManager::isStonecutterOpen() const {
    return mWindowKind == WindowKind::Anvil && mAnvilWindowType == ContainerType::Stonecutter;
}

void InventoryManager::setStonecutterSelectedRecipe(int32_t index) {
    if (mPlayer == nullptr || mSender == nullptr || !isStonecutterOpen())
        return;

    mStonecutterSelectedRecipe = index;
    ClientboundStonecutterSetRecipePacket packet;
    packet.mPlayerUniqueId = mPlayer->getUniqueId();
    packet.mContainerId = (uint8_t) mWindowId;
    packet.mRecipeIndex = index;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
}

// kept only when the input has that many recipes
void InventoryManager::onClientSelectStonecutterRecipe(int containerId, int32_t index) {
    if (mPlayer == nullptr || !isStonecutterOpen() || containerId != mWindowId || index < 0)
        return;

    if ((size_t) index < StonecutterRecipes::validRecipes(mPlayer->getInventory().getStonecutterInput()).size())
        mStonecutterSelectedRecipe = index;
}

void InventoryManager::syncStonecutterInput() {
    if (mPlayer == nullptr || mSender == nullptr)
        return;

    InventorySlotPacket packet;
    packet.mContainerId = CONTAINER_ID_UI;
    packet.mSlot = PlayerInventory::STONECUTTER_INPUT_NETWORK_SLOT;
    packet.mItem = mPlayer->getInventory().getStonecutterInput();
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
}

const Vector3i &InventoryManager::getAnvilPosition() const {
    return mAnvilPosition;
}

// the anvil keeps nothing: closing it hands input and material back, dropping what the inventory can't hold
void InventoryManager::_closeAnvil() {
    if (mPlayer == nullptr || mOwner == nullptr)
        return;

    mClientMapLock = CartographyLock();
    mWorkbenchLevel = nullptr;
    PlayerInventory &inventory = mPlayer->getInventory();
    for (ItemStack &item: TemporaryContainer::take(inventory, mAnvilWindowType))
        _returnToInventory(std::move(item));
}

bool InventoryManager::openTrade(int64_t traderId, UpdateTradePacket &packet) {
    if (mPlayer == nullptr || mSender == nullptr)
        return false;

    if (_hasOpenWindow())
        return false;

    mWindowId = _getNewWindowId();
    mWindowKind = WindowKind::Trade;
    mTradeActorId = traderId;
    mCurrentWindowType = ContainerType::Trade;
    packet.mContainerId = (int8_t) mWindowId;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    return true;
}

// the wanted items go back to the player; the trader is free for the next one
void InventoryManager::_closeTrade() {
    if (mPlayer == nullptr || mOwner == nullptr)
        return;

    PlayerInventory &inventory = mPlayer->getInventory();
    for (ItemStack &item: TemporaryContainer::take(inventory, ContainerType::Trade))
        _returnToInventory(std::move(item));

    MobActor *trader = dynamic_cast<MobActor *>(mOwner->getActor(mTradeActorId));
    if (trader != nullptr && trader->getEconomy().getTradingPlayer() == mPlayer->getUniqueId())
        trader->getEconomy().stopTrading(*mOwner, *trader);
    mTradeActorId = -1;
}

void InventoryManager::_returnToInventory(ItemStack item) {
    std::vector<int> touched;
    item.mCount = mPlayer->getInventory().addItemPartial(item, touched);
    for (int touchedSlot: touched)
        syncSlot(InventoryId::Inventory, touchedSlot);

    if (item.mCount > 0)
        mOwner->_throwItem(*mPlayer, item);
}

bool InventoryManager::openContainer(ContainerType type, const Vector3i &position) {
    if (mPlayer == nullptr || mSender == nullptr || mOpeningBlockWindow || mClosingWindow || mClosingAllWindows) {
        return false;
    }

    if (!_allowPluginOpen(position))
        return false;

    ContainerOpenPacket open;
    const int windowId = _getNewWindowId();
    if (mOwner != nullptr) {
        const BlockScreen screen{{&mOwner->getLevelFor(*mPlayer), position}, windowId, type};
        const auto previous = std::find_if(mBlockScreens.begin(), mBlockScreens.end(),
                                           [windowId](const BlockScreen &entry) { return entry.mWindowId == windowId; });
        if (previous == mBlockScreens.end())
            mBlockScreens.push_back(screen);
        else
            *previous = screen;
    }
    open.mWindowId = (int8_t) windowId;
    open.mType = type;
    open.mBlockPosition = position;
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    return true;
}

bool InventoryManager::refreshEnchantInput(const ItemStack &current) {
    const std::string identifier = current.isAir() || current.mDefinition == nullptr
                                           ? std::string()
                                           : current.mDefinition->getIdentifier();

    // the tag too: an enchanted item of the same kind is another item, with no options of its own
    if (identifier == mEnchantInputId && current.mCount == mEnchantInputCount
        && current.mDamage == mEnchantInputDamage && current.mTag == mEnchantInputTag)
        return false;

    mEnchantInputId = identifier;
    mEnchantInputCount = current.mCount;
    mEnchantInputDamage = current.mDamage;
    mEnchantInputTag = current.mTag;
    return true;
}

void InventoryManager::rerollEnchantSeed() {
    mEnchantSeed = (int32_t) std::random_device{}();
}

void InventoryManager::setEnchantOptions(std::vector<int32_t> enchantNetIds) {
    EnchantmentHelper::discardOptions(mEnchantOptionIds);
    mEnchantOptionIds = std::move(enchantNetIds);
}

bool InventoryManager::offersEnchant(int32_t enchantNetId, const ItemStack &input) const {
    if (std::find(mEnchantOptionIds.begin(), mEnchantOptionIds.end(), enchantNetId) == mEnchantOptionIds.end())
        return false;

    return !input.isAir() && input.mDefinition != nullptr && input.mDefinition->getIdentifier() == mEnchantInputId
           && input.mCount == mEnchantInputCount && input.mDamage == mEnchantInputDamage
           && input.mTag == mEnchantInputTag;
}

void InventoryManager::clearEnchantOptions() {
    setEnchantOptions({});
    // the next item put in the table is a new one, even the same kind: its options are rolled again
    mEnchantInputId.clear();
    mEnchantInputCount = 0;
    mEnchantInputDamage = 0;
    mEnchantInputTag = Tag();
}

void InventoryManager::flushOpenContainer() {
    if ((mVirtualContainer != nullptr || mWindowKind == WindowKind::BlockContainer) && !isOpenContainerSynced())
        sendOpenContainer();
}

void InventoryManager::syncRepairInputs() {
    if (mPlayer == nullptr || mSender == nullptr)
        return;

    const bool anvil = isAnvilOpen();
    if (!anvil && (!isContainerOpen() || mCurrentWindowType != ContainerType::Enchantment))
        return;

    const PlayerInventory &inventory = mPlayer->getInventory();
    const ContainerSlotType types[] = {
            anvil ? ContainerSlotType::AnvilInput : ContainerSlotType::EnchantingInput,
            anvil ? ContainerSlotType::AnvilMaterial : ContainerSlotType::EnchantingMaterial};
    const int firstSlot = anvil ? 1 : 14;
    for (int index = 0; index < 2; ++index) {
        InventorySlotPacket packet;
        packet.mContainerId = CONTAINER_ID_UI;
        packet.mSlot = firstSlot + index;
        packet.mItem = *inventory.resolveSlot(types[index], packet.mSlot);
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), packet);
    }
}

void InventoryManager::sendOpenContainer() {
    if (mPlayer == nullptr || mSender == nullptr)
        return;

    if (mVirtualContainer != nullptr) {
        refreshVirtualContainer();
        return;
    }

    // the block window, the plugin window and the entity window alike
    if (mWindowKind != WindowKind::BlockContainer)
        return;
    if (const Container *container = getContainer())
        _sendContentPackets(mWindowId, *container);
}

bool InventoryManager::isOpenContainerSynced() {
    const Container *container = getContainer();
    return container == nullptr
           || (container == mSyncedContainer && container->getRevision() == mSyncedRevision);
}

void InventoryManager::markOpenContainerSynced() {
    mSyncedContainer = getContainer();
    mSyncedRevision = mSyncedContainer == nullptr ? 0 : mSyncedContainer->getRevision();
}

Container *InventoryManager::getContainer() {
    if (mVirtualContainer != nullptr)
        return mVirtualClosing ? nullptr : mVirtualContainer.get();
    if (mPluginWindow != nullptr)
        return isContainerOpen() ? mPluginWindow.get() : nullptr;
    // the window names a position or an actor of the world it was opened in
    BlockActorStore *blockActors = _blockActors();
    if (blockActors == nullptr || !isContainerOpenIn(mOwner->getLevelFor(*mPlayer)))
        return nullptr;
    // the same screen may stay open across several saves
    touchColumn(mContainerPosition);
    if (mContainerActorId != -1) {
        ServerActor *actor = mOwner->getActor(mContainerActorId);
        return actor == nullptr ? nullptr : actor->getEntityContainer();
    }

    BlockActor *blockActor = blockActors->find(mContainerPosition);
    if (blockActor == nullptr)
        return nullptr;

    EnderChestBlockActor *enderChest = dynamic_cast<EnderChestBlockActor *>(blockActor);
    if (enderChest != nullptr)
        return mPlayer == nullptr ? nullptr : enderChest->getContainerFor(mPlayer->getUniqueId());

    if (auto *chest = dynamic_cast<ChestBlockActor *>(blockActor)) {
        if (ChestBlockActor *pair = chest->getPair())
            touchColumn(pair->getPosition());
    }
    return blockActor->getContainer();
}

void InventoryManager::touchColumn(const Vector3i &position) {
    if (mOwner == nullptr || mPlayer == nullptr)
        return;

    const std::pair<const Level *, int64_t> column(&mOwner->getLevelFor(*mPlayer),
                                                   ((int64_t) (position.x >> 4) << 32) | (uint32_t) (position.z >> 4));
    if (std::find(mTouchedColumns.begin(), mTouchedColumns.end(), column) == mTouchedColumns.end())
        mTouchedColumns.push_back(column);
}

bool InventoryManager::takeRequestBudget(int64_t tick) {
    if (tick != mRequestBudgetTick) {
        mRequestBudgetTick = tick;
        mRequestsThisTick = 0;
    }
    return mRequestsThisTick++ < MAX_REQUESTS_PER_TICK;
}

bool InventoryManager::onClientOpenBlockContainer(const Vector3i &position, ContainerType type) {
    if (mPlayer == nullptr || mSender == nullptr)
        return false;

    if (mWindowKind == WindowKind::BlockContainer)
        return mContainerActorId == -1 && mContainerPosition == position;

    if (_hasOpenWindow())
        return false;

    BlockActorStore *blockActors = _blockActors();
    if (blockActors == nullptr || blockActors->find(position) == nullptr || !_allowPluginOpen(position))
        return false;
    BlockActor *blockActor = blockActors->find(position);
    if (blockActor == nullptr)
        return false;

    const int windowId = _beginBlockWindow(WindowKind::BlockContainer, type, position);
    mContainerPosition = position;
    mContainerLevel = &mOwner->getLevelFor(*mPlayer);
    touchColumn(position);

    BlockActorDataPacket blockActorData;
    blockActorData.mBlockPosition = position;
    blockActorData.mData = blockActor->getSpawnCompound();
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), blockActorData);

    ContainerOpenPacket open;
    open.mWindowId = (int8_t) windowId;
    open.mType = type;
    open.mBlockPosition = position;
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);

    Container *container = getContainer();
    if (container != nullptr)
        _sendContentPackets(windowId, *container);

    BarrelBlockActor *barrel = dynamic_cast<BarrelBlockActor *>(blockActor);
    if (barrel != nullptr) {
        barrel->addViewer();
        if (barrel->getViewerCount() == 1)
            _animateBarrel(position, true);
    } else if (ShulkerBoxBlockActor *shulkerBox = dynamic_cast<ShulkerBoxBlockActor *>(blockActor)) {
        shulkerBox->addViewer();
        if (shulkerBox->getViewerCount() == 1)
            _animateBlockContainer(position, true, LevelSoundEvent::SHULKER_BOX_OPEN,
                                   LevelSoundEvent::SHULKER_BOX_CLOSED);
    } else if (EnderChestBlockActor *enderChest = dynamic_cast<EnderChestBlockActor *>(blockActor)) {
        enderChest->addViewer();
        if (enderChest->getViewerCount() == 1)
            _animateBlockContainer(position, true, LevelSoundEvent::ENDER_CHEST_OPEN,
                                   LevelSoundEvent::ENDER_CHEST_CLOSED, ENDER_CHEST_OPEN_DATA);
    }

    RedstoneSystem::queueRedstoneNotification(mOwner->getLevelFor(*mPlayer), position);
    mOwner->getScriptEngine().onBlockContainerOpened(mOwner->getLevelFor(*mPlayer), position, *mPlayer);
    return true;
}

bool InventoryManager::openEntityContainer(ServerActor &actor, ContainerType type) {
    if (mPlayer == nullptr || mSender == nullptr || mOwner == nullptr || PlayerAccess::isVisitor(*mOwner, *mPlayer))
        return false;
    // the command block screen of a command block minecart has no slots
    Container *container = actor.getEntityContainer();
    if (container == nullptr && type != ContainerType::CommandBlock)
        return false;
    if (mWindowKind == WindowKind::BlockContainer)
        return mContainerActorId == actor.getUniqueId();
    if (_hasOpenWindow())
        return false;

    const int windowId = _getNewWindowId();
    mWindowId = windowId;
    mWindowKind = WindowKind::BlockContainer;
    mContainerLevel = &mOwner->getLevelFor(*mPlayer);
    mContainerActorId = actor.getUniqueId();
    const Vector3f &position = actor.getPosition();
    mContainerPosition = Vector3i((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                                  (int32_t) std::floor(position.z));
    mCurrentWindowType = type;
    touchColumn(mContainerPosition);

    const auto *mount = type == ContainerType::Horse ? dynamic_cast<const MobActor *>(&actor) : nullptr;
    if (mount != nullptr) {
        // opens the window by itself; a ContainerOpenPacket shows the mount without its saddle and armor slots
        UpdateEquipPacket equip;
        equip.mWindowId = windowId;
        equip.mWindowType = containerTypeToId(type);
        equip.mUniqueActorId = actor.getUniqueId();
        equip.mTag = mountSlotsTag(*mount);
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), equip);
    } else {
        ContainerOpenPacket open;
        open.mWindowId = (int8_t) windowId;
        open.mType = type;
        open.mBlockPosition = mContainerPosition;
        open.mUniqueActorId = actor.getUniqueId();
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    }
    if (container != nullptr)
        _sendContentPackets(windowId, *container);

    mOwner->getScriptEngine().onEntityContainerOpened(actor, *mPlayer);
    return true;
}

int InventoryManager::openPluginWindow(std::shared_ptr<Container> container, ContainerType type,
                                      const Vector3i &position, int64_t actorId, std::function<void(int)> onClosed) {
    if (container == nullptr || mPlayer == nullptr || mSender == nullptr || mOwner == nullptr)
        return CONTAINER_ID_NONE;
    if (_hasOpenWindow())
        return CONTAINER_ID_NONE;

    const int windowId = _getNewWindowId();
    mWindowId = windowId;
    mWindowKind = WindowKind::BlockContainer;
    mContainerActorId = actorId;
    mContainerPosition = position;
    mContainerLevel = nullptr;
    mCurrentWindowType = type;
    mPluginWindow = std::move(container);
    mPluginWindowClosed = std::move(onClosed);

    ContainerOpenPacket open;
    open.mWindowId = (int8_t) windowId;
    open.mType = type;
    open.mBlockPosition = position;
    open.mUniqueActorId = actorId;
    const auto opened = mPluginWindow;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    if (mPluginWindow == opened)
        _sendContentPackets(windowId, *opened);
    return windowId;
}

Container *InventoryManager::getPluginWindow(int windowId) {
    if (mPluginWindow == nullptr || windowId == CONTAINER_ID_NONE || windowId != mWindowId
        || mWindowKind != WindowKind::BlockContainer)
        return nullptr;
    return mPluginWindow.get();
}

void InventoryManager::refreshPluginWindow() {
    if (mPluginWindow != nullptr && isContainerOpen())
        _sendContentPackets(mWindowId, *mPluginWindow);
}

VirtualContainerOpenResult InventoryManager::openVirtualContainer(
        std::shared_ptr<VirtualContainer> container, std::function<void(VirtualContainerCloseReason)> onClosed,
        const std::optional<std::string> &title) {
    if (container == nullptr || mPlayer == nullptr || mSender == nullptr
        || mPlayer->getLoginState() != ServerPlayer::LoginState::Spawned || !mPlayer->hasSpawnChunksReady())
        return VirtualContainerOpenResult::PlayerNotReady;
    if (!mPlayer->isAlive() || mPlayer->isDead())
        return VirtualContainerOpenResult::PlayerDead;
    if (mPlayer->isSleeping())
        return VirtualContainerOpenResult::PlayerSleeping;
    if (mPlayer->isSpectator())
        return VirtualContainerOpenResult::PlayerSpectating;
    if (mPlayer->isAwaitingDimensionAck() || (mPlayer->getPortalTicks() > 0 && mPlayer->getPortalCooldown() == 0))
        return VirtualContainerOpenResult::PlayerNotReady;
    if (mVirtualClosing || mHasPendingCloseWindow)
        return VirtualContainerOpenResult::PreviousScreenClosing;
    if (mVirtualContainer != nullptr || _hasOpenWindow())
        return VirtualContainerOpenResult::ContainerScreenOpen;

    mVirtualWindowId = _getNewWindowId();
    ++mVirtualSessionId;
    mVirtualContainer = std::move(container);
    mVirtualClosed = std::move(onClosed);

    // no ContainerOpenPacket; the client refuses items in this one (InvalidContents): they follow
    VirtualContainerOpenPacket open;
    open.mContainerId = (uint8_t) mVirtualWindowId;
    open.mSessionId = mVirtualSessionId;
    open.mTitle = title.value_or(mVirtualContainer->getTitle());
    open.mSlots.assign((size_t) mVirtualContainer->getContainerSize(), ItemStack::air());
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    refreshVirtualContainer();
    return VirtualContainerOpenResult::Opened;
}

// the screen takes no more requests from here on; the close event waits for the client
bool InventoryManager::closeVirtualContainer(VirtualContainerCloseReason reason) {
    if (mVirtualContainer == nullptr || mVirtualClosing || mPlayer == nullptr || mSender == nullptr)
        return false;
    mVirtualClosing = true;
    mVirtualCloseReason = reason;
    // a simulated player has no screen to wait for
    if (mPlayer->isSimulated()) {
        _finishVirtualContainer(reason);
        return true;
    }
    VirtualContainerClosePacket close;
    close.mSessionId = mVirtualSessionId;
    close.mKind = VirtualContainerCloseKind::Request;
    close.mCause = VirtualContainerCloseCause::ServerRequested;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), close);
    return true;
}

// a closure the server asked for keeps its reason; otherwise a busy or unready client is UserBusy
void InventoryManager::onClientCloseVirtualContainer(uint64_t sessionId, VirtualContainerCloseCause cause) {
    if (!hasVirtualSession(sessionId))
        return;
    if (mVirtualClosing)
        _finishVirtualContainer(mVirtualCloseReason);
    else if (cause == VirtualContainerCloseCause::UserBusy || cause == VirtualContainerCloseCause::ClientNotReady)
        _finishVirtualContainer(VirtualContainerCloseReason::UserBusy);
    else
        _finishVirtualContainer(VirtualContainerCloseReason::PlayerClosed);
}

void InventoryManager::refreshVirtualContainer() {
    if (mVirtualContainer == nullptr || mVirtualClosing || mPlayer == nullptr || mSender == nullptr)
        return;
    InventoryContentPacket content;
    content.mContainerId = mVirtualWindowId;
    for (int slot = 0; slot < mVirtualContainer->getContainerSize(); ++slot)
        content.mContents.push_back(mVirtualContainer->getContainerItem(slot));
    content.mContainerNameData.mContainer = ContainerSlotType::VirtualContainer;
    content.mStorageItem = ItemStack::air();
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), content);
    markOpenContainerSynced();
}

void InventoryManager::_finishVirtualContainer(VirtualContainerCloseReason reason) {
    const auto onClosed = std::move(mVirtualClosed);
    mVirtualClosed = nullptr;
    mVirtualContainer.reset();
    mVirtualWindowId = CONTAINER_ID_NONE;
    mVirtualClosing = false;
    if (onClosed)
        onClosed(reason);
}

// the entity container window fires entityContainerClosed, a block one closes its block actor
void InventoryManager::_closeContainerWindow() {
    clearEnchantOptions();
    if (mPluginWindow != nullptr) {
        const int windowId = mWindowId;
        auto onClosed = std::move(mPluginWindowClosed);
        mPluginWindow.reset();
        mPluginWindowClosed = nullptr;
        mContainerActorId = -1;
        if (onClosed)
            onClosed(windowId);
        return;
    }
    if (mContainerActorId == -1) {
        _closeBlockContainer();
        return;
    }
    const int64_t actorId = mContainerActorId;
    mContainerActorId = -1;
    ServerActor *actor = mOwner == nullptr ? nullptr : mOwner->getActor(actorId);
    if (actor != nullptr && mPlayer != nullptr)
        mOwner->getScriptEngine().onEntityContainerClosed(*actor, *mPlayer);
}

bool InventoryManager::onClientOpenChest(const Vector3i &position) {
    if (mPlayer == nullptr || mSender == nullptr)
        return false;

    if (mWindowKind == WindowKind::BlockContainer)
        return mContainerActorId == -1 && mContainerPosition == position;

    if (_hasOpenWindow())
        return false;

    BlockActorStore *blockActors = _blockActors();
    if (blockActors == nullptr || blockActors->find<ChestBlockActor>(position) == nullptr || !_allowPluginOpen(position))
        return false;
    ChestBlockActor *chest = blockActors->find<ChestBlockActor>(position);
    if (chest == nullptr)
        return false;

    const int windowId = _beginBlockWindow(WindowKind::BlockContainer, ContainerType::Container, position);
    mContainerPosition = position;
    mContainerLevel = &mOwner->getLevelFor(*mPlayer);
    touchColumn(position);

    BlockActorDataPacket blockActorData;
    blockActorData.mBlockPosition = position;
    blockActorData.mData = chest->getSpawnCompound();
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), blockActorData);

    ContainerOpenPacket open;
    open.mWindowId = (int8_t) windowId;
    open.mType = ContainerType::Container;
    open.mBlockPosition = chest->getPrimary()->getPosition();
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);

    Container *container = getContainer();
    if (container != nullptr)
        _sendContentPackets(windowId, *container);

    chest->addViewer();
    RedstoneSystem::queueRedstoneNotification(mOwner->getLevelFor(*mPlayer), position);

    if (chest->getViewerCount() == 1)
        chest->animateLid(*mOwner, true);

    mOwner->getScriptEngine().onBlockContainerOpened(mOwner->getLevelFor(*mPlayer), position, *mPlayer);
    return true;
}

void InventoryManager::_animateBlockContainer(const Vector3i &position, bool open, const char *openSound,
                                              const char *closeSound, int32_t openData) {
    if (mOwner == nullptr || mPlayer == nullptr)
        return;

    Level &level = mOwner->getLevelFor(*mPlayer);
    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);

    BlockEventPacket event;
    event.mBlockPosition = position;
    event.mEventType = CHEST_ANIMATION_EVENT_TYPE;
    event.mEventData = open ? openData : 0;
    BlockActionHandler::broadcastToViewers(*mOwner, level, center, event);
    mOwner->playLevelSound(level, open ? openSound : closeSound, center);
}

void InventoryManager::_animateBarrel(const Vector3i &position, bool open) {
    if (mOwner == nullptr || mPlayer == nullptr)
        return;

    Level &level = mOwner->getLevelFor(*mPlayer);
    const BlockState state = level.getBlockState(position.x, position.y, position.z);
    if (state.mName != "minecraft:barrel")
        return;

    const Tag *current = state.mStates.get("open_bit");
    const bool currentlyOpen = current != nullptr && current->getType() == Tag::Type::Byte && current->asByte() != 0;
    if (currentlyOpen == open)
        return;

    Tag states = state.mStates;
    states.putByte("open_bit", open ? 1 : 0);
    level.setBlock(position, BlockState(state.mName, states), false);

    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
    mOwner->playLevelSound(level, open ? LevelSoundEvent::BARREL_OPEN : LevelSoundEvent::BARREL_CLOSED, center);
}

void InventoryManager::_closeBlockContainer() {
    BlockActorStore *blockActors = _blockActors();
    // another world: the block at that position there never counted this viewer
    BlockActor *blockActor = blockActors == nullptr || mContainerLevel != &mOwner->getLevelFor(*mPlayer)
                                     ? nullptr : blockActors->find(mContainerPosition);
    if (blockActor == nullptr)
        return;
    if (mOwner != nullptr && mPlayer != nullptr)
        mOwner->getScriptEngine().onBlockContainerClosed(mOwner->getLevelFor(*mPlayer), mContainerPosition, *mPlayer);

    ChestBlockActor *chest = dynamic_cast<ChestBlockActor *>(blockActor);
    if (chest != nullptr) {
        const bool wasLastViewer = chest->getViewerCount() == 1;
        chest->removeViewer();
        RedstoneSystem::queueRedstoneNotification(mOwner->getLevelFor(*mPlayer), mContainerPosition);
        if (wasLastViewer)
            chest->animateLid(*mOwner, false);
        return;
    }

    BarrelBlockActor *barrel = dynamic_cast<BarrelBlockActor *>(blockActor);
    if (barrel != nullptr) {
        const bool wasLastViewer = barrel->getViewerCount() == 1;
        barrel->removeViewer();
        if (wasLastViewer)
            _animateBarrel(mContainerPosition, false);
        return;
    }

    ShulkerBoxBlockActor *shulkerBox = dynamic_cast<ShulkerBoxBlockActor *>(blockActor);
    if (shulkerBox != nullptr) {
        const bool wasLastViewer = shulkerBox->getViewerCount() == 1;
        shulkerBox->removeViewer();
        if (wasLastViewer)
            _animateBlockContainer(mContainerPosition, false, LevelSoundEvent::SHULKER_BOX_OPEN,
                                   LevelSoundEvent::SHULKER_BOX_CLOSED);
        return;
    }

    EnderChestBlockActor *enderChest = dynamic_cast<EnderChestBlockActor *>(blockActor);
    if (enderChest != nullptr) {
        const bool wasLastViewer = enderChest->getViewerCount() == 1;
        enderChest->removeViewer();
        if (wasLastViewer)
            _animateBlockContainer(mContainerPosition, false, LevelSoundEvent::ENDER_CHEST_OPEN,
                                   LevelSoundEvent::ENDER_CHEST_CLOSED, ENDER_CHEST_OPEN_DATA);
    }
}

bool InventoryManager::onClientOpenFurnace(const Vector3i &position, FurnaceKind kind, ContainerType type) {
    if (mPlayer == nullptr || mSender == nullptr) {
        return false;
    }
    if (mWindowKind == WindowKind::Furnace) {
        return mFurnacePosition == position;
    }
    if (_hasOpenWindow()) {
        return false;
    }

    BlockActorStore *blockActors = _blockActors();
    if (blockActors == nullptr || !_allowPluginOpen(position))
        return false;

    const int windowId = _beginBlockWindow(WindowKind::Furnace, type, position);
    mFurnacePosition = position;
    mFurnaceLevel = &mOwner->getLevelFor(*mPlayer);
    touchColumn(position);
    mFurnaceKind = kind;
    mFurnaceContainerType = type;
    mFurnaceBurnTime = 0;
    mFurnaceMaxBurnTime = 0;
    mFurnaceCookTime = 0;
    FurnaceBlockActor &state = blockActors->getOrCreate<FurnaceBlockActor>(position);
    state.mKind = kind;

    BlockActorDataPacket blockActorData;
    blockActorData.mBlockPosition = position;
    blockActorData.mData = state.getSpawnCompound();
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), blockActorData);

    mFurnaceBurnTime = state.mBurnTime;
    mFurnaceMaxBurnTime = state.mMaxBurnTime;
    mFurnaceCookTime = state.mCookTime;
    for (int slot = 0; slot < FurnaceInventory::SIZE; ++slot) {
        mPlayer->getInventory().setFurnaceItem(slot, state.mInventory.mItems[(size_t) slot]);
        mFurnaceObservedItems[(size_t) slot] = state.mInventory.mItems[(size_t) slot];
    }
    ContainerOpenPacket open;
    open.mWindowId = (int8_t) windowId;
    open.mType = type;
    open.mBlockPosition = position;
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
    syncContents(InventoryId::FurnaceInput);
    if (mOwner != nullptr)
        mOwner->getScriptEngine().onBlockContainerOpened(mOwner->getLevelFor(*mPlayer), position, *mPlayer);
    return true;
}

void InventoryManager::onClientOpenMainInventory() {
    if (mOpeningBlockWindow || mClosingWindow || mClosingAllWindows)
        return;

    if (mPlayer == nullptr || mSender == nullptr) {
        return;
    }

    if (mWindowKind != WindowKind::None && mWindowKind != WindowKind::MainInventory) {
        mHasPendingOpenMainInventory = true;
        onCurrentWindowRemove();
        return;
    }

    if (mHasPendingCloseWindow) {
        mHasPendingOpenMainInventory = true;
        // Retry the handshake without closing the container or returning its items twice.
        ContainerClosePacket close;
        close.mWindowId = (int8_t) mPendingCloseWindowId;
        close.mType = mCurrentWindowType;
        close.mServerInitiated = true;
        mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), close);
        return;
    }

    // The client can retry after failing to display our first reply. Reuse the live window.
    if (mWindowKind == WindowKind::None) {
        mWindowId = _getNewWindowId();
        mWindowKind = WindowKind::MainInventory;
        mCurrentWindowType = ContainerType::Inventory;
    }

    ContainerOpenPacket open;
    open.mWindowId = (int8_t) mWindowId;
    open.mType = mCurrentWindowType;
    // no actor, as in the game: the client would look for the window in whatever it knows by that id
    const Vector3f &position = mPlayer->getPosition();
    open.mBlockPosition = Vector3i((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                                   (int32_t) std::floor(position.z));
    open.mUniqueActorId = -1;
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), open);
}

void InventoryManager::onClientRemoveWindow(int windowId) {
    if (mPlayer == nullptr || mSender == nullptr || mClosingWindow) {
        return;
    }

    if (windowId == CONTAINER_ID_NONE) {
        windowId = mLastInventoryNetworkId;
    }

    // a client closing its virtual container screen through ContainerClose: no echo, the virtual close is the reply
    if (mVirtualContainer != nullptr && windowId == mVirtualWindowId) {
        _finishVirtualContainer(mVirtualClosing ? mVirtualCloseReason : VirtualContainerCloseReason::PlayerClosed);
        return;
    }

    ContainerClosePacket close;
    close.mWindowId = (int8_t) windowId;
    close.mType = mCurrentWindowType;
    close.mServerInitiated = false;
    std::optional<BlockWindow> closed;
    if (windowId == mWindowId) {
        closed = _closeCurrentWindow(false);
    } else {
        const auto screen = std::find_if(mBlockScreens.begin(), mBlockScreens.end(),
                                         [windowId](const BlockScreen &entry) { return entry.mWindowId == windowId; });
        if (screen != mBlockScreens.end()) {
            close.mType = screen->mType;
            closed = screen->mBlock;
            mBlockScreens.erase(screen);
        }
    }
    mSender->sendPacketTo(mPlayer->getNetworkIdentifier(), close);

    if (mHasPendingCloseWindow && mPendingCloseWindowId == windowId) {
        mHasPendingCloseWindow = false;
        mPendingCloseWindowId = CONTAINER_ID_NONE;

        if (mHasPendingOpenMainInventory) {
            mHasPendingOpenMainInventory = false;
            onClientOpenMainInventory();
        }
    }
    if (closed)
        _notifyBlockWindowClosed(*closed);
}
