#include "Core/Event/EventBus.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/ContainerOpenPacket.h"
#include "Protocol/Packets/InteractPacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/ItemStackResponsePacket.h"
#include "Protocol/Packets/UpdateEquipPacket.h"
#include "Protocol/Types/ContainerType.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Component/OnEquipmentChangedComponent.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/Component/MobEquipmentChanged.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/HorseActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class EquipmentTransferProbe : public HorseActor {
    public:
        using HorseActor::HorseActor;

        bool mRejectTransfer = false;

        entt::handle entity() const {
            return _entity();
        }

    protected:
        void _copyComponentsTo(entt::handle destination) const override {
            HorseActor::_copyComponentsTo(destination);
            if (mRejectTransfer)
                throw std::runtime_error("equipment transfer refused");
        }
    };

    struct Arena {
        ServerNetworkHandler mOwner{"Mount inventories", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        ContainerOpenPacket mOpened;
        Tag mSlots = Tag::ofCompound();
        int mOpenCount = 0;
        int mCloseCount = 0;
        std::vector<InventoryContentPacket> mContents;
        std::vector<NetworkIdentifier> mContentRecipients;
        std::vector<ItemStackResponseEntry> mResponses;

        Arena() {
            require(mLevel.openStorage(ServerPaths::getRoot().string()), "could not open mount storage");
            for (int x = -1; x <= 1; ++x) {
                for (int z = -1; z <= 1; ++z)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            listen();
        }

        void listen() {
            mOwner.getNetworkHandler().setOutboundFilter([this](const NetworkIdentifier &id, std::string &bytes) {
                ReadOnlyBinaryStream header(bytes);
                unsigned char sender = 0, recipient = 0;
                const auto type = Packet::peekId(header, sender, recipient);
                ReadOnlyBinaryStream body(bytes);
                if (type == MinecraftPacketIds::ContainerOpen) {
                    ++mOpenCount;
                    mOpened.readHeader(body);
                    mOpened.read(body, mOwner.getCodecContext());
                } else if (type == MinecraftPacketIds::UpdateEquip) {
                    UpdateEquipPacket packet;
                    packet.readHeader(body);
                    packet.read(body, mOwner.getCodecContext());
                    ++mOpenCount;
                    mOpened.mWindowId = (int8_t) packet.mWindowId;
                    mOpened.mType = containerTypeFromId(packet.mWindowType);
                    mOpened.mUniqueActorId = packet.mUniqueActorId;
                    mSlots = packet.mTag;
                } else if (type == MinecraftPacketIds::ContainerClose) {
                    ++mCloseCount;
                } else if (type == MinecraftPacketIds::InventoryContent) {
                    InventoryContentPacket packet;
                    packet.readHeader(body);
                    packet.read(body, mOwner.getCodecContext());
                    mContents.push_back(std::move(packet));
                    mContentRecipients.push_back(id);
                } else if (type == MinecraftPacketIds::ItemStackResponse) {
                    ItemStackResponsePacket packet;
                    packet.readHeader(body);
                    packet.read(body, mOwner.getCodecContext());
                    mResponses = std::move(packet.mEntries);
                }
                return false;
            });
        }

        ~Arena() {
            mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        }

        ServerPlayer &player(uint64_t runtimeId) {
            const NetworkIdentifier id(std::to_string(runtimeId), runtimeId);
            auto &player = mOwner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setPosition(Vector3f(1.5f, 100.0f, 0.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &mOwner);
            return player;
        }

        MobActor &spawn(const char *identifier, ServerPlayer &player, const char *event = "minecraft:spawn_adult",
                        bool tame = true) {
            auto *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, Vector3f(0.5f, 100.0f, 0.5f),
                    [event](ServerActor &actor) {
                        static_cast<MobActor &>(actor).setSpawnEvent(event);
                    }));
            require(mob != nullptr, "mount did not spawn");
            mob->startDefinition(mOwner);
            if (!tame)
                return *mob;
            require(mob->getEntityContainer() == nullptr, "wild mount exposed an inventory");
            require(mob->tameTo(mOwner, player, "minecraft:tamemount", false),
                    std::string(identifier) + " could not be tamed");
            require(mob->getEntityContainer() != nullptr, "tamed mount has no inventory");
            return *mob;
        }

        void open(ServerPlayer &player, MobActor &mob) {
            player.getFlags().set(ActorFlag::Sneaking, true);
            require(InventoryHandler::interactWithEntity(mOwner, player, mob.getRuntimeId(), Vector3f()),
                    "sneaking interaction did not open mount");
            player.getFlags().set(ActorFlag::Sneaking, false);
            require(mOpened.mType == ContainerType::Horse && mOpened.mUniqueActorId == mob.getUniqueId(),
                    "open packet names the wrong mount or screen");
            require(!mContents.empty() && mContents.back().mContainerId == mOpened.mWindowId
                    && mContents.back().mContents.size() == (size_t) mob.getEntityContainer()->getContainerSize(),
                    "open packet did not include the full inventory");
        }

        void attachChest(ServerPlayer &player, MobActor &mob) {
            player.getInventory().setSelectedSlot(1);
            player.getInventory().setItem(1, mOwner.createItemStack("minecraft:chest", 1));
            require(InventoryHandler::interactWithEntity(mOwner, player, mob.getRuntimeId(), Vector3f()),
                    "chest interaction was ignored");
            require(mob.getComponent("minecraft:is_chested") != nullptr && player.getInventory().getItem(1).isAir(),
                    "chest was not attached and consumed");
        }

        void close(ServerPlayer &player) {
            ContainerClosePacket packet;
            packet.mWindowId = (int8_t) player.getInventoryManager().getCurrentWindowId();
            packet.mType = ContainerType::Horse;
            InventoryHandler::handleContainerClose(mOwner, player, packet);
            require(player.getInventoryManager().getContainer() == nullptr, "closed mount is still accessible");
        }

        ItemStackRequestAction move(ServerPlayer &player, Container &container, int source, ContainerSlotType type,
                                    int destination, int count, bool take = false) {
            ItemStackRequestAction action;
            action.mType = take ? ItemStackRequestActionType::Take : ItemStackRequestActionType::Place;
            action.mCount = count;
            action.mSource.mContainer = action.mSource.mContainerName.mContainer = ContainerSlotType::Inventory;
            action.mSource.mSlot = source;
            action.mSource.mStackNetworkId = player.getInventory().getItem(source).mNetId;
            action.mDestination.mContainer = action.mDestination.mContainerName.mContainer = type;
            action.mDestination.mSlot = destination;
            const int physical = destination + (type == ContainerSlotType::LevelEntity ? container.getEquipmentSlotCount() : 0);
            action.mDestination.mStackNetworkId = physical < container.getContainerSize()
                    ? container.getContainerItem(physical).mNetId : 0;
            if (take)
                std::swap(action.mSource, action.mDestination);
            return action;
        }

        void send(ServerPlayer &player, std::vector<ItemStackRequestAction> actions, bool expected) {
            ItemStackRequestPacket packet;
            packet.mRequests.resize(1);
            packet.mRequests[0].mRequestId = -1;
            packet.mRequests[0].mActions = std::move(actions);
            // exercise the wire layout as well as the handler
            BinaryStream encoded;
            packet.write(encoded, mOwner.getCodecContext());
            ReadOnlyBinaryStream stream(encoded.getBuffer());
            ItemStackRequestPacket decoded;
            decoded.read(stream, mOwner.getCodecContext());
            mResponses.clear();
            InventoryHandler::handleItemStackRequest(mOwner, player.getNetworkIdentifier(), player, decoded);
            require(mResponses.size() == 1 && (mResponses[0].mResult == ItemStackRequestHandler::RESULT_OK) == expected,
                    "unexpected stack request response for " + std::to_string(player.getRuntimeId())
                    + " source=" + std::to_string((int) decoded.mRequests[0].mActions[0].mSource.mContainerName.mContainer)
                    + ":" + std::to_string(decoded.mRequests[0].mActions[0].mSource.mSlot)
                    + " destination=" + std::to_string((int) decoded.mRequests[0].mActions[0].mDestination.mContainerName.mContainer)
                    + ":" + std::to_string(decoded.mRequests[0].mActions[0].mDestination.mSlot)
                    + " expected=" + std::to_string(expected));
            // the viewers get the change at the end of the tick
            for (auto &entry: mOwner.getPlayers()) {
                if (entry.second.isSpawned())
                    entry.second.getInventoryManager().flushOpenContainer();
            }
        }
    };

    void retryMainInventory(Arena &arena) {
        auto &player = arena.player(7001);
        InteractPacket request;
        request.mAction = InteractPacket::Action::OpenInventory;
        request.mRuntimeActorId = player.getRuntimeId();
        const int opened = arena.mOpenCount;
        const int closed = arena.mCloseCount;
        request.handle(player.getNetworkIdentifier(), arena.mOwner);
        const auto id = arena.mOpened.mWindowId;
        request.handle(player.getNetworkIdentifier(), arena.mOwner);
        require(arena.mOpenCount == opened + 2 && arena.mOpened.mType == ContainerType::Inventory
                        && arena.mOpened.mWindowId == id && arena.mCloseCount == closed,
                "retry did not resend the same inventory window");
        require(arena.mOpened.mUniqueActorId == -1, "the player's inventory was opened as an actor's");

        auto &manager = player.getInventoryManager();
        manager.onCurrentWindowRemove();
        request.handle(player.getNetworkIdentifier(), arena.mOwner);
        require(arena.mCloseCount == closed + 2 && arena.mOpenCount == opened + 2,
                "retry did not wait for the pending close");
        manager.onClientRemoveWindow(id);
        require(arena.mOpenCount == opened + 3 && arena.mOpened.mWindowId != id,
                "close acknowledgement did not release the queued open");
        manager.onClientRemoveWindow(arena.mOpened.mWindowId);
    }

    // a player's id comes from another session or world: an actor loaded later may have the same
    void sharedUniqueId(Arena &arena) {
        auto &player = arena.player(7201);
        player.setUniqueId(0x7eee00000001);
        Tag cow = Tag::ofCompound();
        cow.putString("identifier", "minecraft:cow");
        cow.putLong("UniqueID", player.getUniqueId());
        std::vector<Tag> position;
        for (const float value: {4.5f, 100.0f, 4.5f})
            position.push_back(Tag::ofFloat(value));
        cow.put("Pos", Tag::ofList(Tag::Type::Float, std::move(position)));
        const size_t before = arena.mOwner.getActors().size();
        arena.mOwner.spawnStoredActors(arena.mLevel, {cow});
        require(arena.mOwner.getActors().size() == before + 1, "the stored cow did not spawn");
        require(arena.mOwner.getActor(player.getUniqueId()) == nullptr, "a stored actor took the id of a player");
    }

    // the client shows nothing else to who sits in one, and then no screen at all until this one closes
    void chestBoat(Arena &arena) {
        auto &player = arena.player(7101);
        ServerActor *boat = arena.mOwner.spawnActor(arena.mLevel, "minecraft:chest_boat", Vector3f(0.5f, 100.0f, 0.5f));
        require(boat != nullptr && RideSystem::mount(arena.mOwner, player, *boat, true), "no seat in the chest boat");
        InteractPacket request;
        request.mAction = InteractPacket::Action::OpenInventory;
        request.mRuntimeActorId = player.getRuntimeId();
        request.handle(player.getNetworkIdentifier(), arena.mOwner);
        require(arena.mOpened.mType == ContainerType::ChestBoat && arena.mOpened.mUniqueActorId == boat->getUniqueId(),
                "the inventory key in a chest boat did not open its chest");
        ContainerClosePacket close;
        close.mWindowId = arena.mOpened.mWindowId;
        close.mType = ContainerType::ChestBoat;
        InventoryHandler::handleContainerClose(arena.mOwner, player, close);
        RideSystem::dismount(arena.mOwner, player, true);
        request.handle(player.getNetworkIdentifier(), arena.mOwner);
        require(arena.mOpened.mType == ContainerType::Inventory, "out of the boat, the player's inventory did not open");
        player.getInventoryManager().onClientRemoveWindow(arena.mOpened.mWindowId);
    }

    void horse(Arena &arena) {
        auto &player = arena.player(5001);
        auto &horse = arena.spawn("minecraft:horse", player);
        auto &container = *horse.getEntityContainer();
        require(container.getContainerSize() == 2 && container.getEquipmentSlotCount() == 2, "horse slot count");
        arena.mSlots = Tag::ofCompound();
        const int opened = arena.mOpenCount;
        arena.open(player, horse);
        require(arena.mOpenCount == opened + 1, "the mount window was opened twice");
        const Tag *slots = arena.mSlots.get("slots");
        require(slots != nullptr && slots->isList() && slots->getList().size() == 2,
                "the client was not told the saddle and armor slots");
        const Tag &saddle = slots->getList()[0];
        const Tag &armor = slots->getList()[1];
        require(saddle.getInt("slotNumber", -1) == 0 && armor.getInt("slotNumber", -1) == 1
                && saddle.get("item")->getString("Name") == "minecraft:saddle"
                && saddle.get("acceptedItems")->getList().size() == 1
                && saddle.get("acceptedItems")->getList()[0].get("slotItem")->getString("Name") == "minecraft:saddle"
                && armor.get("acceptedItems")->getList().size() == 6,
                "the slots of the horse do not match its definition");
        player.getInventory().setItem(0, arena.mOwner.createItemStack("minecraft:saddle", 1));
        player.getInventory().setItem(1, arena.mOwner.createItemStack("minecraft:diamond_horse_armor", 1));
        arena.send(player, {arena.move(player, container, 0, ContainerSlotType::HorseEquip, 0, 1),
                            arena.move(player, container, 1, ContainerSlotType::HorseEquip, 1, 1)}, true);
        require(horse.getComponent("minecraft:is_saddled") != nullptr, "saddle did not enable riding control");
        require(horse.getEquipment().getSlot(MobEquipment::BODY).mDefinition->getIdentifier() == "minecraft:diamond_horse_armor",
                "armor was not equipped on the body");
        player.getInventory().setItem(2, arena.mOwner.createItemStack("minecraft:stone", 1));
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, 0, 1)}, false);
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::HorseEquip, 1, 1)}, false);
        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::HorseEquip, 0, 1, true)}, true);
        require(horse.getComponent("minecraft:is_saddled") == nullptr, "removed saddle left riding control enabled");
        player.setPosition(Vector3f(0.5f, 100.0f, 8.0f));
        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::HorseEquip, 0, 1)}, true);
        player.setPosition(Vector3f(0.5f, 100.0f, 9.5f));
        arena.send(player, {arena.move(player, container, 4, ContainerSlotType::HorseEquip, 0, 1, true)}, false);
        require(player.getInventoryManager().getContainer() == nullptr && !container.getContainerItem(0).isAir(),
                "a player used the window of a horse out of reach");
        player.getInventoryManager().onClientRemoveWindow(arena.mOpened.mWindowId);
        player.setPosition(Vector3f(1.5f, 100.0f, 0.5f));
        arena.open(player, horse);
        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::HorseEquip, 0, 1, true)}, true);
        arena.close(player);
        require(RideSystem::mount(arena.mOwner, player, horse, true), "player could not mount horse");
        InteractPacket packet;
        packet.mAction = InteractPacket::Action::OpenInventory;
        packet.mRuntimeActorId = player.getRuntimeId();
        packet.handle(player.getNetworkIdentifier(), arena.mOwner);
        require(player.getInventoryManager().getContainer() == &container, "inventory key did not open ridden horse");
        arena.close(player);
        RideSystem::dismount(arena.mOwner, player, true);
        const int64_t id = horse.getUniqueId();
        arena.mOwner.saveActorsForChunk(arena.mLevel, 0, 0, true);
        arena.mOwner.loadActorsForChunk(arena.mLevel, 0, 0);
        auto *restored = dynamic_cast<MobActor *>(arena.mOwner.getActor(id));
        require(restored != nullptr, "saved horse was not restored");
        require(restored->getEntityContainer() != nullptr, "saved horse lost its window");
        require(restored->getEntityContainer()->getContainerItem(0).isAir(), "saved horse restored a removed saddle");
        require(!restored->getEquipment().getSlot(MobEquipment::BODY).isAir()
                && restored->getEquipment().getSlot(MobEquipment::BODY).mDefinition->getIdentifier()
                        == "minecraft:diamond_horse_armor", "saved horse lost its armor");
    }

    void llama(Arena &arena, int strength) {
        auto &player = arena.player(5100 + strength);
        auto &llama = arena.spawn("minecraft:llama", player);
        for (int value = 1; value <= 5; ++value)
            llama.removeComponentGroup("minecraft:strength_" + std::to_string(value));
        llama.addComponentGroup("minecraft:strength_" + std::to_string(strength));
        auto &container = *llama.getEntityContainer();
        require(container.getContainerSize() == 1, "unchested llama exposed cargo");
        const char *colors[] = {"white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray",
                                "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black"};
        for (const char *color: colors)
            require(container.canHoldInSlot(0, arena.mOwner.createItemStack(std::string("minecraft:") + color + "_carpet", 1)),
                    "llama rejected a dyed carpet");
        require(!container.canHoldInSlot(0, arena.mOwner.createItemStack("minecraft:moss_carpet", 1)),
                "llama accepted moss as a dyed carpet");
        arena.open(player, llama);
        player.getInventory().setItem(0, arena.mOwner.createItemStack("minecraft:red_carpet", 8));
        arena.send(player, {arena.move(player, container, 0, ContainerSlotType::HorseEquip, 0, 2)}, false);
        arena.send(player, {arena.move(player, container, 0, ContainerSlotType::HorseEquip, 0, 1)}, true);
        require(player.getInventory().getItem(0).mCount == 7 && container.getContainerItem(0).mCount == 1,
                "equipping one carpet lost the rest of the stack");
        arena.send(player, {arena.move(player, container, 0, ContainerSlotType::HorseEquip, 0, 1)}, false);
        arena.send(player, {arena.move(player, container, 0, ContainerSlotType::LevelEntity, 0, 1)}, false);
        player.getInventory().setItem(5, arena.mOwner.createItemStack("minecraft:blue_carpet", 2));
        auto swap = arena.move(player, container, 5, ContainerSlotType::HorseEquip, 0, 1);
        swap.mType = ItemStackRequestActionType::Swap;
        arena.send(player, {swap}, false);
        player.getInventory().setItem(5, arena.mOwner.createItemStack("minecraft:blue_carpet", 1));
        for (int pass = 0; pass < 2; ++pass) {
            swap = arena.move(player, container, 5, ContainerSlotType::HorseEquip, 0, 1);
            swap.mType = ItemStackRequestActionType::Swap;
            arena.send(player, {swap}, true);
        }
        require(container.getContainerItem(0).mDefinition->getIdentifier() == "minecraft:red_carpet",
                "carpet swaps lost the original equipment");
        arena.close(player);
        arena.attachChest(player, llama);
        require(container.getContainerSize() == 1 + 3 * strength, "llama capacity does not follow strength");
        EntityDataMap metadata;
        llama.fillSpawnMetadata(metadata);
        bool foundStrength = false, foundModifier = false;
        for (const auto &entry: metadata.mEntries) {
            if (entry.mId == ActorFlags::STRENGTH_DATA_ID)
                foundStrength = entry.mFormat == EntityDataFormat::Int && entry.mIntValue == strength;
            if (entry.mId == ActorFlags::CONTAINER_STRENGTH_DATA_ID)
                foundModifier = entry.mFormat == EntityDataFormat::Int && entry.mIntValue == 3;
        }
        require(foundStrength && foundModifier, "client cannot compute llama cargo size");
        arena.open(player, llama);
        auto &viewer = arena.player(5200 + strength);
        arena.open(viewer, llama);
        arena.mContentRecipients.clear();
        player.getInventory().setItem(2, arena.mOwner.createItemStack("minecraft:diamond", 32));
        const int last = strength * 3 - 1;
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, 0, 12)}, true);
        require(std::find(arena.mContentRecipients.begin(), arena.mContentRecipients.end(), viewer.getNetworkIdentifier())
                        != arena.mContentRecipients.end(), "other viewer did not receive the changed cargo");
        arena.close(viewer);
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, last, 20)}, true);
        require(container.getContainerItem(0).mDefinition->getIdentifier() == "minecraft:red_carpet"
                && container.getContainerItem(1).mCount == 12 && container.getContainerItem(last + 1).mCount == 20,
                "cargo overwrote equipment or used the wrong slot");
        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::LevelEntity, last, 5, true)}, true);
        require(player.getInventory().getItem(3).mCount == 5 && container.getContainerItem(last + 1).mCount == 15,
                "cargo split lost items");
        // the first action must roll back when the second names a nonexistent slot
        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::LevelEntity, 0, 1),
                            arena.move(player, container, 3, ContainerSlotType::LevelEntity, last + 1, 1)}, false);
        require(player.getInventory().getItem(3).mCount == 5 && container.getContainerItem(1).mCount == 12,
                "invalid multi-action request partly committed");
        player.setPosition(Vector3f(100.0f, 100.0f, 0.5f));
        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::LevelEntity, 0, 1)}, false);
        require(player.getInventory().getItem(3).mCount == 5, "distant player moved cargo");
        player.setPosition(Vector3f(1.5f, 100.0f, 0.5f));
        arena.close(player);
        const int64_t id = llama.getUniqueId();
        arena.mOwner.saveActorsForChunk(arena.mLevel, 0, 0, true);
        require(arena.mOwner.getActor(id) == nullptr, "llama was not unloaded");
        arena.mOwner.loadActorsForChunk(arena.mLevel, 0, 0);
        auto *restored = dynamic_cast<MobActor *>(arena.mOwner.getActor(id));
        require(restored != nullptr && restored->getInventoryStrength() == strength, "saved llama lost its strength");
        auto *saved = restored->getEntityContainer();
        require(saved != nullptr && saved->getContainerSize() == 1 + 3 * strength
                && saved->getContainerItem(0).mDefinition->getIdentifier() == "minecraft:red_carpet"
                && saved->getContainerItem(1).mCount == 12 && saved->getContainerItem(last + 1).mCount == 15,
                "saved llama lost equipment, chest or cargo");
        arena.open(player, *restored);
        arena.close(player);
    }

    int intData(MobActor &mob, int id) {
        EntityDataMap metadata;
        mob.fillSpawnMetadata(metadata);
        for (const auto &entry: metadata.mEntries) {
            if (entry.mId == id)
                return entry.mFormat == EntityDataFormat::Int ? entry.mIntValue : -2;
        }
        return -1;
    }

    // offspring get no strength group, so the client works out an empty chest; the server must agree
    void bredLlama(Arena &arena) {
        auto &player = arena.player(5300);
        auto &llama = arena.spawn("minecraft:llama", player, "minecraft:entity_born", false);
        require(llama.getComponent("minecraft:is_baby") != nullptr, "born llama is not a baby");
        llama.fireEvent(arena.mOwner, "minecraft:ageable_grow_up");
        require(llama.getComponent("minecraft:strength") == nullptr, "bred llama got a strength");
        require(llama.tameTo(arena.mOwner, player, "minecraft:tamemount", false), "bred llama could not be tamed");
        arena.attachChest(player, llama);
        auto &container = *llama.getEntityContainer();
        require(container.getContainerSize() == 1 && container.getEquipmentSlotCount() == 1,
                "strength-less llama exposed cargo");
        require(intData(llama, ActorFlags::STRENGTH_DATA_ID) == 0, "client was not told the llama has no strength");
        arena.open(player, llama);
        player.getInventory().setItem(2, arena.mOwner.createItemStack("minecraft:diamond", 4));
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, 0, 1)}, false);
        require(player.getInventory().getItem(2).mCount == 4, "strength-less llama accepted cargo");
        arena.close(player);
    }

    void equipmentRegistry(Arena &arena) {
        Level nether("mount-equipment-transfer", 1, 0, DimensionType::Nether);
        EquipmentTransferProbe horse(9601, HorseActor::IDENTIFIER);
        const ItemStack armor = arena.mOwner.createItemStack("minecraft:iron_horse_armor", 1);
        const ItemStack cargo = arena.mOwner.createItemStack("minecraft:stone", 3);
        Tag legacy = Tag::ofCompound();
        legacy.put("Body", Tag::ofList(Tag::Type::Compound, {ItemStackNbt::write(armor)}));
        legacy.put("EquippableItems", Tag::ofList(Tag::Type::Compound, {ItemStackNbt::write(cargo, 4)}));
        legacy.putFloat("FalconEquipmentDropChance", 0.25f);
        legacy.putInt("Strength", 4);

        horse.loadNbt(legacy);
        require(horse.getInventoryStrength() == 4, "legacy strength was lost before attachment");
        horse.getEquipment().loadNbt(legacy, arena.mOwner.getCodecContext());
        require(!horse.getLevelEntity(), "loading legacy equipment attached the horse");
        require(!horse.getEquipment().getSlot(MobEquipment::BODY).isAir()
                && horse.getEquipment().getSlot(MobEquipment::BODY).mDefinition->getIdentifier()
                           == "minecraft:iron_horse_armor",
                "legacy body armor was lost");
        const ItemStack &loadedCargo = horse.getEquipment().getInventoryItem(4);
        require(!loadedCargo.isAir() && loadedCargo.mCount == 3, "legacy inventory cargo was lost");

        horse.moveToLevel(arena.mLevel);
        const entt::handle source = horse.getLevelEntity();
        require(&horse.getEquipment() == &source.get<ActorEquipmentComponent>().mEquipment
                && horse.getEquipment().getInventoryItem(4).mCount == 3,
                "the source registry did not take the equipment loaded outside any world");

        horse.mRejectTransfer = true;
        bool rejected = false;
        try {
            horse.moveToLevel(nether);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        require(rejected && horse.getLevelEntity() == source, "a rejected transfer lost the source entity");
        require(&horse.getEquipment() == &source.get<ActorEquipmentComponent>().mEquipment
                && horse.getEquipment().getInventoryItem(4).mCount == 3,
                "a rejected transfer moved the equipment off the source entity");
        require(horse.getInventoryStrength() == 4, "a rejected transfer changed the legacy strength");

        horse.mRejectTransfer = false;
        horse.moveToLevel(nether);
        const auto destination = horse.getLevelEntity();
        require(!source && destination.registry() == &nether.getActorRegistry()
                && &horse.getEquipment() == &destination.get<ActorEquipmentComponent>().mEquipment,
                "the transfer left the equipment accessor on the old entity");
        require(horse.getEquipment().getInventoryItem(4).mCount == 3
                && !horse.getEquipment().getSlot(MobEquipment::BODY).isAir(),
                "the transfer lost the cargo or the body armor");
        require(horse.getInventoryStrength() == 4, "transfer did not preserve legacy strength");

        horse.getEquipment().setInventoryItem(4, arena.mOwner.createItemStack("minecraft:stone", 2));
        const Tag saved = horse.saveNbt();
        const Tag *chest = saved.get("ChestItems");
        require(chest != nullptr && chest->isList() && chest->getList().size() == 5,
                "the transferred horse did not save its inventory slots");
        const Tag &stored = chest->getList()[4];
        const ItemStack restored = ItemStackNbt::read(stored, arena.mOwner.getCodecContext());
        require(ItemStackNbt::readSlot(stored) == 4 && restored.mCount == 2,
                "the save lost a mutation made after the transfer");
        const Tag *worn = saved.get("Armor");
        require(saved.getFloat("FalconEquipmentDropChance", -1.0f) == 0.25f && worn != nullptr && worn->isList()
                && worn->getList().size() == MobEquipment::BODY - MobEquipment::HEAD + 1,
                "the transfer changed the equipment save format");

        horse.setDimension(DimensionType::Overworld);
        require(!destination && horse.getEquipment().getInventoryItem(4).mCount == 2
                && &horse.getEquipment() == &horse.entity().get<ActorEquipmentComponent>().mEquipment
                && horse.getInventoryStrength() == 4,
                "detaching lost live cargo or legacy strength");
        // no definition gives a bred llama its strength back: what was loaded or inherited is saved without one
        require(saved.getInt("Strength", -1) == 4, "a strength without a matching definition was not saved again");
        require(!EquipmentTransferProbe(9604, HorseActor::IDENTIFIER).saveNbt().contains("Strength"),
                "a horse that never had a strength saved one");
    }

    void equipmentEventsAndTransformation(Arena &arena, const std::filesystem::path &directory) {
        const auto packRoot = directory / "equipment-event-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "equipment.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:equipment_events"},
                "components": {"minecraft:strength": {"value": 2}},
                "component_groups": {
                    "listen": {"minecraft:on_equipment_changed": {"slots": [
                        {"slot": "not_a_slot", "on_equip": "test:unexpected"},
                        {"slot": "slot.weapon.mainhand", "on_unequip": "test:unequip",
                         "on_equip": {"event": "test:equip", "target": "self"}},
                        {"slot": "slot.weapon.mainhand", "on_equip": "test:unexpected"},
                        {"slot": "slot.weapon.offhand", "on_equip": "test:offhand"}
                    ]}},
                    "reacted": {
                        "minecraft:type_family": {"family": ["unequipped"]},
                        "minecraft:on_equipment_changed": {"slots": [
                            {"slot": "slot.weapon.offhand", "on_equip": "test:next_tick"}
                        ]}
                    },
                    "transfer_rider": {"minecraft:addrider": {"entity_type": "minecraft:chicken"}},
                    "new_strength": {"minecraft:strength": {"value": 3}},
                    "transform": {"minecraft:transformation": {"into": "minecraft:horse", "preserve_equipment": true}}
                },
                "events": {
                    "test:unequip": {"add": {"component_groups": ["reacted", "transfer_rider"]}},
                    "test:equip": {"filters": {"test": "is_family", "value": "unequipped"},
                                   "add": {"component_groups": ["equipped"]}},
                    "test:offhand": {"filters": {"test": "is_family", "value": "unequipped"},
                                     "add": {"component_groups": ["offhand"]}},
                    "test:next_tick": {"add": {"component_groups": ["next_tick"]}},
                    "test:unexpected": {"add": {"component_groups": ["unexpected"]}}
                }
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});

        EquipmentTransferProbe horse(9603, "test:equipment_events");
        horse.getAttributes() = ActorAttributes::createActorDefaults();
        horse.setPosition(Vector3f(1.0f, 64.0f, 1.0f));
        Tag legacy = Tag::ofCompound();
        legacy.putInt("Strength", 4);
        legacy.put("Mainhand", Tag::ofList(Tag::Type::Compound, {
            ItemStackNbt::write(arena.mOwner.createItemStack("minecraft:iron_sword", 1))}));
        horse.loadNbt(legacy);
        horse.getEquipment().loadNbt(legacy, arena.mOwner.getCodecContext());
        horse.moveToLevel(arena.mLevel);
        horse.addComponentGroup("listen");
        MobEquipmentChanged::tick(arena.mOwner, horse);
        const auto first = horse.getLevelEntity();
        const auto remembered = std::weak_ptr(first.get<OnEquipmentChangedComponent>().mItems);
        require(!remembered.expired() && !horse.hasComponentGroup("equipped") && !horse.hasComponentGroup("unexpected"),
                "the first scan fired an event for the loaded item");

        horse.removeComponentGroup("listen");
        horse.getEquipment().setSlot(MobEquipment::MAINHAND, arena.mOwner.createItemStack("minecraft:iron_pickaxe", 1));
        horse.getEquipment().setSlot(MobEquipment::OFFHAND, arena.mOwner.createItemStack("minecraft:shield", 1));
        MobEquipmentChanged::tick(arena.mOwner, horse);
        require(!horse.hasComponentGroup("reacted") && !horse.hasComponentGroup("offhand"),
                "an absent definition still dispatched equipment changes");

        auto &nether = arena.mOwner.getWorldOf(arena.mLevel).getLevel(DimensionType::Nether);
        if (!nether.isChunkPopulated(0, 0))
            nether.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        auto &spawns = arena.mOwner.getEventBus().before().mActorSpawn;
        const auto spawnSubscription = spawns.subscribe([&](ActorSpawnBeforeEvent &event) {
            if (event.mActor.getTypeId() == "minecraft:chicken") {
                horse.moveToLevel(nether);
                event.cancel();
            }
        });
        horse.addComponentGroup("listen");
        MobEquipmentChanged::tick(arena.mOwner, horse);
        spawns.unsubscribe(spawnSubscription);
        require(horse.getLevelEntity() == first && horse.getDimension() == DimensionType::Nether
                        && horse.getLevelEntity().get<OnEquipmentChangedComponent>().mItems == remembered.lock(),
                "the callback's transfer discarded the remembered slots");
        require(horse.hasComponentGroup("reacted") && horse.hasComponentGroup("equipped") && horse.hasComponentGroup("offhand")
                        && !horse.hasComponentGroup("next_tick") && !horse.hasComponentGroup("unexpected"),
                "the original slot order or callback-selected settings changed within the scan");
        horse.getEquipment().setSlot(MobEquipment::OFFHAND, arena.mOwner.createItemStack("minecraft:totem_of_undying", 1));
        MobEquipmentChanged::tick(arena.mOwner, horse);
        require(horse.hasComponentGroup("next_tick"), "a callback's replacement listener was not active next tick");

        require(horse.getInventoryStrength() == 4 && horse.saveNbt().getInt("Strength", -1) == 4,
                "the transfer changed the recognized legacy strength save");
        horse.addComponentGroup("new_strength");
        require(horse.getInventoryStrength() == 3, "a strength group did not replace the loaded override");
        horse.loadNbt(legacy);
        horse.addComponentGroup("transform");

        MobActor *replacement = nullptr;
        auto &transform = arena.mOwner.getEventBus().after().mActorTransform;
        const auto transformSubscription = transform.subscribe([&](ActorTransformAfterEvent &event) {
            replacement = dynamic_cast<MobActor *>(&event.mResult);
        });
        horse.tick(arena.mOwner);
        transform.unsubscribe(transformSubscription);
        require(replacement != nullptr && replacement->getInventoryStrength() == 0,
                "copying equipment during transformation also copied saved strength");
        const auto &held = replacement->getEquipment().getSlot(MobEquipment::MAINHAND);
        require(!held.isAir() && held.mDefinition->getIdentifier() == "minecraft:iron_pickaxe",
                "the transformation lost the held item");
    }

    void liveEquipmentTransfer(Arena &arena) {
        World &world = arena.mOwner.getWorldOf(arena.mLevel);
        Level &nether = world.getLevel(DimensionType::Nether);
        nether.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        world.getActorLoadedChunks(DimensionType::Nether).insert(0);

        ServerPlayer &player = arena.player(9602);
        MobActor &horse = arena.spawn(HorseActor::IDENTIFIER, player);
        Container *const inventory = horse.getEntityContainer();
        require(inventory != nullptr, "a tamed horse had no container");
        MobEquipment &equipment = horse.getEquipment();
        equipment.setSlot(MobEquipment::BODY, arena.mOwner.createItemStack("minecraft:iron_horse_armor", 1));
        const int64_t uniqueId = horse.getUniqueId();
        const uint64_t runtimeId = horse.getRuntimeId();

        arena.mOwner.changeActorLevel(horse, nether, Vector3f(0.5f, 64.0f, 0.5f));
        require(horse.isIn(nether) && arena.mOwner.getActor(uniqueId) == &horse
                && arena.mOwner.getActorByRuntimeId(runtimeId) == &horse,
                "live transfer changed the actor's identity");
        require(&horse.getEquipment() == &equipment && horse.getEntityContainer() == inventory,
                "live transfer replaced a borrowed equipment or container object");
        require(!equipment.getSlot(MobEquipment::BODY).isAir(), "live transfer lost the equipped armor");
    }

    void donkey(Arena &arena) {
        auto &player = arena.player(5400);
        auto &donkey = arena.spawn("minecraft:donkey", player);
        auto &container = *donkey.getEntityContainer();
        require(container.getContainerSize() == 1 && container.getEquipmentSlotCount() == 1, "unchested donkey slots");
        arena.attachChest(player, donkey);
        require(container.getContainerSize() == 16, "chested donkey has no fifteen cargo slots");
        arena.open(player, donkey);


        struct Seen {
            std::string mSource, mDestination;
            int mSourceSlot = -2, mDestinationSlot = -2;
            std::string mItem;
        } seen;
        const FalconServerApi &api = PluginServerApi::get();
        LoadedPlugin listener;
        listener.mDescription.mName = "Mount fixture";
        listener.mEnabled = true;
        const auto subscription = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_INVENTORY_TRANSACTION, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const FalconServerApi &events = PluginServerApi::get();
                    auto &record = *static_cast<Seen *>(data);
                    record.mSource = events.eventSourceContainer(event);
                    record.mSourceSlot = events.eventSourceSlot(event);
                    record.mDestination = events.eventDestinationContainer(event);
                    record.mDestinationSlot = events.eventDestinationSlot(event);
                    const ItemStack *item = PluginApiHelpers::item(events.eventItem(event));
                    record.mItem = item == nullptr || item->isAir() ? "" : item->mDefinition->getIdentifier();
                }, &seen);
        // a subscription resets the outbound filter
        arena.listen();

        player.getInventory().setItem(0, arena.mOwner.createItemStack("minecraft:saddle", 1));
        arena.send(player, {arena.move(player, container, 0, ContainerSlotType::HorseEquip, 0, 1)}, true);
        require(donkey.getComponent("minecraft:is_saddled") != nullptr, "donkey saddle did not enable riding control");
        require(seen.mDestination == "container" && seen.mDestinationSlot == 0, "plugins saw the wrong saddle slot");

        player.getInventory().setItem(2, arena.mOwner.createItemStack("minecraft:stone", 3));
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, 0, 1)}, true);
        require(seen.mDestination == "container" && seen.mDestinationSlot == 1,
                "plugins saw the client cargo slot instead of the container index");
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, 14, 1)}, true);
        arena.send(player, {arena.move(player, container, 2, ContainerSlotType::LevelEntity, 15, 1)}, false);
        require(container.getContainerItem(0).mDefinition->getIdentifier() == "minecraft:saddle"
                && container.getContainerItem(1).mCount == 1 && container.getContainerItem(15).mCount == 1,
                "donkey cargo overwrote the saddle or used the wrong slot");

        arena.send(player, {arena.move(player, container, 3, ContainerSlotType::LevelEntity, 14, 1, true)}, true);
        require(seen.mSource == "container" && seen.mSourceSlot == 15 && seen.mItem == "minecraft:stone",
                "plugins saw the wrong cargo item or slot");
        api.unsubscribe(subscription);
        arena.listen();
        arena.close(player);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-mount-inventory-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        Arena arena;
        horse(arena);
        retryMainInventory(arena);
        chestBoat(arena);
        sharedUniqueId(arena);
        for (int strength = 1; strength <= 5; ++strength)
            llama(arena, strength);
        bredLlama(arena);
        donkey(arena);
        equipmentRegistry(arena);
        liveEquipmentTransfer(arena);
        equipmentEventsAndTransformation(arena, directory);
        std::cout << "mount inventory checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    EntityDefinitions::loadPacks({});
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
