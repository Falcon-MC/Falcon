#include "Core/Event/EventBus.h"
#include "Network/Handler/InventoryHandler.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/InventorySlotPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/ItemStackResponsePacket.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/PlayerInventoryComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/FurnaceBlockActor.h"
#include "World/Level/Block/Inventory/FurnaceInventory.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

class ServerTickProbe {
public:
    static void leave(ServerNetworkHandler &owner, const NetworkIdentifier &id) {
        owner.onConnectionClosed(id, DisconnectFailReason::Disconnected, "");
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class InventoryTransferProbe : public ServerPlayer {
    public:
        using ServerPlayer::ServerPlayer;

        bool mRejectTransfer = false;
        mutable entt::handle mCandidate;

    protected:
        void _copyComponentsTo(entt::handle destination) const override {
            ServerPlayer::_copyComponentsTo(destination);
            if (mRejectTransfer) {
                mCandidate = destination;
                throw std::runtime_error("inventory transfer refused");
            }
        }
    };

    void inventoryRegistry(ServerNetworkHandler &owner) {
        Level first("inventory-source", 1);
        std::weak_ptr<PlayerInventory> lifetime;
        {
            InventoryTransferProbe player(NetworkIdentifier("inventory-probe", 4010), 4010);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            PlayerInventory &inventory = player.getInventory();
            const ItemStack stone = owner.createItemStack("minecraft:stone", 4);
            const ItemStack helmet = owner.createItemStack("minecraft:iron_helmet", 1);
            const ItemStack body = owner.createItemStack("minecraft:wolf_armor", 1);
            const ItemStack shield = owner.createItemStack("minecraft:shield", 1);
            Tag legacy = Tag::ofCompound();
            legacy.put("Inventory", Tag::ofList(Tag::Type::Compound, {
                    ItemStackNbt::write(stone, 3),
                    ItemStackNbt::write(helmet, PlayerInventory::CONTAINER_SIZE + PlayerInventory::ARMOR_HEAD),
                    ItemStackNbt::write(body, PlayerInventory::SAVED_BODY_SLOT)
            }));
            legacy.put("OffInventory", ItemStackNbt::write(shield, 0));
            legacy.putInt("SelectedInventorySlot", 3);
            player.loadNbt(legacy, owner.getCodecContext());
            require(!player.getLevelEntity() && &player.getInventory() == &inventory,
                    "legacy load attached the player or replaced the inventory");
            require(inventory.getSelectedSlot() == 3 && inventory.getItemInHand().mCount == 4
                            && !inventory.getArmor(PlayerInventory::ARMOR_HEAD).isAir()
                            && !inventory.getBodyArmor().isAir() && !inventory.getOffhand().isAir(),
                    "legacy load lost a saved inventory slot");
            inventory.setCraftingItem(0, stone);

            player.moveToLevel(first);
            const entt::handle source = player.getLevelEntity();
            lifetime = source.get<PlayerInventoryComponent>().mInventory;
            require(lifetime.use_count() == 1 && source.get<PlayerInventoryComponent>().mInventory.get() == &inventory,
                    "the source registry did not own the original inventory");
            {
                Level second("inventory-destination", 1, 0, DimensionType::Nether);
                player.mRejectTransfer = true;
                bool rejected = false;
                try {
                    player.moveToLevel(second);
                } catch (const std::runtime_error &) {
                    rejected = true;
                }
                require(rejected && !player.mCandidate && player.getLevelEntity() == source
                                && lifetime.use_count() == 1 && &player.getInventory() == &inventory
                                && inventory.getCraftingItem(0).mCount == 4,
                        "rollback changed the live inventory or leaked its candidate owner");

                player.mRejectTransfer = false;
                player.moveToLevel(second);
                const entt::handle transferred = player.getLevelEntity();
                require(!source && transferred.get<PlayerInventoryComponent>().mInventory.get() == &inventory
                                && &player.getInventory() == &inventory && lifetime.use_count() == 1
                                && inventory.getCraftingItem(0).mCount == 4,
                        "transfer lost inventory ownership, identity or transient slots");

                const Tag saved = player.saveNbt("inventory-destination");
                const Tag *slots = saved.get("Inventory");
                const Tag *offhand = saved.get("OffInventory");
                require(slots != nullptr && slots->isList() && slots->getList().size() == 3
                                && ItemStackNbt::readSlot(slots->getList()[0]) == 3
                                && ItemStackNbt::readSlot(slots->getList()[1]) == PlayerInventory::CONTAINER_SIZE
                                && ItemStackNbt::readSlot(slots->getList()[2]) == PlayerInventory::SAVED_BODY_SLOT
                                && offhand != nullptr && ItemStackNbt::readSlot(*offhand) == 0
                                && saved.getInt("SelectedInventorySlot", -1) == 3,
                        "saving after transfer changed the legacy inventory layout");
            }
            require(!player.getLevelEntity() && &player.getInventory() == &inventory
                            && lifetime.use_count() == 1 && inventory.getItemInHand().mCount == 4,
                    "destroying the destination destroyed or replaced the inventory");
            player.moveToLevel(first);
            require(player.getLevelEntity().get<PlayerInventoryComponent>().mInventory.get() == &inventory,
                    "reattachment replaced the inventory");
        }
        require(lifetime.expired(), "the inventory survived player destruction");
    }

    void liveInventoryTransfer(ServerNetworkHandler &owner) {
        World &world = owner.getWorlds().getDefault();
        Level &nether = world.getLevel(DimensionType::Nether);
        const NetworkIdentifier id("inventory-transfer", 4011);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4011).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(world.getOverworld());
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        InventoryManager &manager = player.getInventoryManager();
        manager.attach(&player, &owner);
        PlayerInventory &inventory = player.getInventory();

        owner.changePlayerLevel(player, nether, Vector3f(0.5f, 64.0f, 0.5f));
        require(player.isIn(nether) && &player.getInventory() == &inventory && &player.getInventoryManager() == &manager,
                "live transfer replaced the player inventory or its attached manager");

        inventory.setItem(2, owner.createItemStack("minecraft:stone", 6));
        bool synced = false;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &target, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (target == id && Packet::peekId(header, sender, recipient) == MinecraftPacketIds::InventorySlot) {
                ReadOnlyBinaryStream stream(bytes);
                InventorySlotPacket packet;
                packet.readHeader(stream);
                packet.read(stream, owner.getCodecContext());
                synced = packet.mContainerId == InventoryManager::CONTAINER_ID_INVENTORY
                         && packet.mSlot == 2 && packet.mItem.mCount == 6;
            }
            return false;
        });
        manager.syncSlot(InventoryManager::InventoryId::Inventory, 2);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(synced, "the attached inventory manager did not sync the transferred inventory");
        owner.getPlayers().erase(id);
    }

    // a player who leaves with a chest open no longer counts as looking into it
    void doubleChestTracksBothChunks(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(1, 0));
        const Vector3i left(15, 100, 4);
        const Vector3i right(16, 100, 4);
        const BlockState state = VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState();
        level.setBlock(left, state, false);
        level.setBlock(right, state, false);
        auto &first = level.getBlockActors().getOrCreate<ChestBlockActor>(left);
        auto &second = level.getBlockActors().getOrCreate<ChestBlockActor>(right);
        first.pairWith(second);

        const NetworkIdentifier id;
        ServerPlayer player(id, 4002);
        player.moveToLevel(level);
        player.setPosition(Vector3f(15.5f, 100.0f, 4.5f));
        player.getInventoryManager().attach(&player, &owner);
        require(player.getInventoryManager().onClientOpenChest(left), "the double chest did not open");
        require(player.getInventoryManager().getTouchedColumns().size() == 2,
                "opening a double chest omitted one of its columns");
        player.getInventoryManager().closeAllWindows();
        require(!owner.saveActorsForChunk(level, 0, 0, true), "closed storage reported a successful unload");
        require(level.getBlockActors().find<ChestBlockActor>(left) == &first,
                "a failed chunk save removed its chest from memory");
    }

    // a window names a position: in another world the same position is another block, and stays untouched
    void windowsStayInTheirWorld(ServerNetworkHandler &owner) {
        World &world = owner.getWorlds().getDefault();
        Level &overworld = world.getOverworld();
        Level &nether = world.getLevel(DimensionType::Nether);
        const Vector3i position(4, 100, 4);
        overworld.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:furnace")->toBlockState(), false);
        FurnaceBlockActor &furnace = overworld.getBlockActors().getOrCreate<FurnaceBlockActor>(position);
        ChestBlockActor &netherChest = nether.getBlockActors().getOrCreate<ChestBlockActor>(position);
        netherChest.getContainer()->setContainerItem(0, owner.createItemStack("minecraft:diamond", 3));

        const NetworkIdentifier id("window-world", 4012);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4012).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(overworld);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(4.5f, 100.0f, 2.5f));
        InventoryManager &manager = player.getInventoryManager();
        manager.attach(&player, &owner);

        require(manager.onClientOpenFurnace(position, FurnaceKind::Furnace, ContainerType::Furnace),
                "the furnace did not open");
        ChestBlockActor &beside = overworld.getBlockActors().getOrCreate<ChestBlockActor>(Vector3i(5, 100, 4));
        require(!manager.onClientOpenChest(beside.getPosition()) && beside.getViewerCount() == 0,
                "a chest opened while the furnace window was open");

        // moved without a close, as a client that keeps its window would be
        player.moveToLevel(nether);
        require(manager.getOpenFurnace() == nullptr, "the furnace window found a furnace in another world");
        ItemStackRequestPacket nothing;
        InventoryHandler::handleItemStackRequest(owner, id, player, nothing);
        require(!manager.isFurnaceOpen(), "the furnace window stayed open in another world");
        require(nether.getBlockActors().find<ChestBlockActor>(position) == &netherChest
                        && netherChest.getContainer()->getContainerItem(0).mCount == 3,
                "the furnace window replaced the block actor at its position in another world");
        require(overworld.getBlockActors().find<FurnaceBlockActor>(position) == &furnace,
                "leaving its world removed the furnace");
        // the client never confirmed that close
        manager.closeAllWindows();

        player.moveToLevel(overworld);
        const Vector3i chestPosition(4, 100, 6);
        overworld.setBlock(chestPosition, VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState(), false);
        ChestBlockActor &chest = overworld.getBlockActors().getOrCreate<ChestBlockActor>(chestPosition);
        require(manager.onClientOpenChest(chest.getPosition()) && manager.getContainer() != nullptr,
                "the chest did not open");
        nether.getBlockActors().getOrCreate<ChestBlockActor>(chest.getPosition());
        player.moveToLevel(nether);
        require(manager.getContainer() == nullptr, "a chest window reached the chest at its position in another world");
        player.moveToLevel(overworld);

        owner.changePlayerLevel(player, nether, Vector3f(4.5f, 100.0f, 2.5f));
        require(!manager.isContainerOpen() && chest.getViewerCount() == 0,
                "changing dimension left the chest window open");
        owner.getPlayers().erase(id);
    }

    // the client refuses a close marked as an answer, and keeps the screen of a chest that is gone
    void goneChestIsClosedByTheServer(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const NetworkIdentifier id("gone-chest", 4103);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4103).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.moveToLevel(level);
        player.setPosition(Vector3f(4.5f, 100.0f, 2.5f));
        InventoryManager &manager = player.getInventoryManager();
        manager.attach(&player, &owner);
        std::vector<bool> closes;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::ContainerClose)
                return false;
            ReadOnlyBinaryStream body(bytes);
            ContainerClosePacket close;
            close.readHeader(body);
            close.read(body, owner.getCodecContext());
            closes.push_back(close.mServerInitiated);
            return false;
        });
        const Vector3i position(6, 100, 4);
        for (const bool pushed: {true, false}) {
            closes.clear();
            level.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState(), false);
            level.getBlockActors().getOrCreate<ChestBlockActor>(position);
            require(manager.onClientOpenChest(position), pushed ? "the chest did not open" : "the chest did not open again");
            const int window = manager.getContainerWindowId();
            manager.tickContainer(owner);
            require(closes.empty() && manager.isContainerOpen(), "the screen of a chest that is there was closed");
            if (pushed) {
                owner.closeContainersAt(level, position);
            } else {
                level.getBlockActors().remove(position);
                manager.tickContainer(owner);
            }
            require(!manager.isContainerOpen() && closes == std::vector<bool>({true}),
                    "the screen of a chest that left was not closed by the server");
            // what the client answers
            manager.onClientRemoveWindow(window);
        }
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        level.getBlockActors().remove(position);
        owner.getPlayers().erase(id);
    }

    // a hopper or the other player changing a shared chest syncs every open window at the end of the tick
    void sharedChestSyncsBothViewers(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(3, 0));
        const Vector3i position(50, 100, 4);
        level.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState(), false);
        ChestBlockActor &chest = level.getBlockActors().getOrCreate<ChestBlockActor>(position);

        const auto join = [&](const char *name, int64_t runtimeId) {
            const NetworkIdentifier id(name, runtimeId);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.setName(name);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(level);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setPosition(Vector3f(50.5f, 100.0f, 2.5f));
            player.getInventoryManager().attach(&player, &owner);
            return &player;
        };
        ServerPlayer &first = *join("shared-first", 4020);
        ServerPlayer &second = *join("shared-second", 4021);

        require(first.getInventoryManager().onClientOpenChest(position)
                        && second.getInventoryManager().onClientOpenChest(position)
                        && chest.getViewerCount() == 2,
                "the two players did not both open the chest");

        // what a hopper refill does: the container changes with no player touching it
        chest.getContainer()->setContainerItem(0, owner.createItemStack("minecraft:diamond", 7));

        size_t syncs = 0;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::InventoryContent)
                return false;
            ReadOnlyBinaryStream stream(bytes);
            InventoryContentPacket content;
            content.readHeader(stream);
            content.read(stream, owner.getCodecContext());
            if (content.mContainerId == first.getInventoryManager().getCurrentWindowId()
                            && !content.mContents.empty() && content.mContents[0].mCount == 7)
                ++syncs;
            return false;
        });

        // each viewer knows by itself what it was last told
        first.getInventoryManager().flushOpenContainer();
        second.getInventoryManager().flushOpenContainer();
        require(syncs == 2, "a viewer of the shared chest missed the hopper's slot change");
        first.getInventoryManager().flushOpenContainer();
        second.getInventoryManager().flushOpenContainer();
        require(syncs == 2, "a chest that did not change was synced again");
        owner.getNetworkHandler().setOutboundFilter(nullptr);

        first.getInventoryManager().closeAllWindows();
        ServerTickProbe::leave(owner, NetworkIdentifier("shared-second", 4021));
        owner.getPlayers().erase(NetworkIdentifier("shared-second", 4021));
        require(chest.getViewerCount() == 0, "the chest kept a viewer after both left");
    }

    // dying with items on the cursor and in a station drops them exactly once, like the inventory itself
    void deathDropsCursorAndStationItems(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const NetworkIdentifier id("death-station", 4022);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4022).first->second;
        player.setName("Dier");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(4.5f, 100.0f, 4.5f));
        player.getInventoryManager().attach(&player, &owner);
        PlayerInventory &inventory = player.getInventory();

        inventory.setItem(0, owner.createItemStack("minecraft:diamond", 1));
        inventory.setCursor(owner.createItemStack("minecraft:diamond", 5));
        inventory.setAnvilItem(0, owner.createItemStack("minecraft:iron_ingot", 3));

        owner.hurt(player, 1000.0f, ActorDamageSource::environment("death.attack.outOfWorld", player.getName()));
        require(player.getHealth() <= 0.0f, "the lethal hit was survived");

        int diamonds = 0, ingots = 0;
        for (const std::unique_ptr<ItemActor> &item: owner.getItemEntities()) {
            const std::string &identifier = item->getItem().mDefinition->getIdentifier();
            if (identifier == "minecraft:diamond")
                diamonds += item->getItem().mCount;
            else if (identifier == "minecraft:iron_ingot")
                ingots += item->getItem().mCount;
        }
        require(diamonds == 6, "the cursor or the inventory item was dropped twice or lost on death");
        require(ingots == 3, "the anvil item was dropped twice or lost on death");
        require(inventory.getCursor().isAir() && inventory.getItem(0).isAir()
                        && inventory.getAnvilItem(0).isAir(),
                "death left an item on the cursor, in the inventory or in the anvil");

        owner.getItemEntities().clear();
        owner.getPlayers().erase(id);
    }

    // with no room left, what a closed screen held is thrown instead of staying where nothing shows it
    void closedScreenThrowsWhatDoesNotFit(ServerNetworkHandler &owner) {
        const NetworkIdentifier id("full-close", 4024);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4024).first->second;
        player.setName("Full");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(owner.getWorlds().getDefault().getOverworld());
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(4.5f, 100.0f, 4.5f));
        player.getInventoryManager().attach(&player, &owner);
        PlayerInventory &inventory = player.getInventory();
        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot)
            inventory.setItem(slot, owner.createItemStack("minecraft:stone", 64));
        inventory.setItem(5, owner.createItemStack("minecraft:diamond", 63));
        inventory.setCraftingItem(0, owner.createItemStack("minecraft:diamond", 3));
        inventory.setCursor(owner.createItemStack("minecraft:iron_ingot", 4));
        ItemStack *enchanted = inventory.resolveSlot(ContainerSlotType::EnchantingInput, 0);
        require(enchanted != nullptr, "the enchanting table has no slot");
        *enchanted = owner.createItemStack("minecraft:book", 1);

        ContainerClosePacket close;
        close.mWindowId = (int8_t) InventoryManager::CONTAINER_ID_NONE;
        InventoryHandler::handleContainerClose(owner, player, close);

        require(inventory.getCraftingItem(0).isAir() && inventory.getCursor().isAir()
                        && inventory.resolveSlot(ContainerSlotType::EnchantingInput, 0)->isAir(),
                "a closed screen kept items the player no longer sees");
        std::map<std::string, int> thrown;
        for (const std::unique_ptr<ItemActor> &item: owner.getItemEntities())
            thrown[item->getItem().mDefinition->getIdentifier()] += item->getItem().mCount;
        require(inventory.getItem(5).mCount == 64, "the room left in the inventory was not used first");
        require(thrown == std::map<std::string, int>{{"minecraft:book", 1},
                                                     {"minecraft:diamond", 2},
                                                     {"minecraft:iron_ingot", 4}},
                "the items that did not fit were lost or thrown twice");

        owner.getItemEntities().clear();
        owner.getPlayers().erase(id);
    }

    // a plugin that keeps the inventory keeps what the player had in hand and in the grid as well
    void keptInventoryKeepsCursorAndGrid(ServerNetworkHandler &owner) {
        const NetworkIdentifier id("death-kept", 4023);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4023).first->second;
        player.setName("Keeper");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(owner.getWorlds().getDefault().getOverworld());
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(4.5f, 100.0f, 4.5f));
        player.getInventoryManager().attach(&player, &owner);
        PlayerInventory &inventory = player.getInventory();
        inventory.setItem(0, owner.createItemStack("minecraft:diamond", 1));
        inventory.setCursor(owner.createItemStack("minecraft:diamond", 5));
        inventory.setCraftingItem(0, owner.createItemStack("minecraft:iron_ingot", 3));

        inventory.takeItemChanges();
        inventory.trackItemChanges(true, true);
        EventSignal<PlayerDeathBeforeEvent> &death = owner.getEventBus().before().mPlayerDeath;
        const uint32_t subscription =
                death.subscribe([](PlayerDeathBeforeEvent &event) { event.mKeepInventory = true; });
        owner.hurt(player, 1000.0f, ActorDamageSource::environment("death.attack.outOfWorld", player.getName()));
        death.unsubscribe(subscription);
        require(player.getHealth() <= 0.0f, "the lethal hit was survived");
        require(inventory.getItem(0).mCount == 1 && inventory.getCursor().mCount == 5
                        && inventory.getCraftingItem(0).mCount == 3 && owner.getItemEntities().empty(),
                "an inventory kept by a plugin lost what was on the cursor or in the crafting grid");
        bool told = false;
        for (const PlayerInventory::ItemChange &change: inventory.takeItemChanges())
            told = change.mContainer == ContainerSlotType::Inventory && change.mSlot == 0 ? change.mAfter.mCount == 1 : told;
        require(told, "scripts were not told that the kept item came back");
        owner.getPlayers().erase(id);
    }

    void run() {
        ServerNetworkHandler owner("Container leave", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        const Vector3i position(2, 100, 2);
        level.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState(), false);
        ChestBlockActor &chest = level.getBlockActors().getOrCreate<ChestBlockActor>(position);

        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4001).first->second;
        player.setName("Leaver");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(2.5f, 100.0f, 0.5f));
        player.getInventoryManager().attach(&player, &owner);

        require(player.getInventoryManager().onClientOpenChest(position), "the chest did not open");
        require(chest.getViewerCount() == 1, "the open chest has no viewer");

        player.getInventory().setItem(0, owner.createItemStack("minecraft:stone", 4));
        chest.getContainer()->setContainerItem(0, owner.createItemStack("minecraft:stone", 64));
        const int window = player.getInventoryManager().getCurrentWindowId();
        ItemStackRequestAction place;
        place.mType = ItemStackRequestActionType::Place;
        place.mCount = 1;
        place.mSource.mContainer = place.mSource.mContainerName.mContainer = ContainerSlotType::Inventory;
        place.mSource.mStackNetworkId = player.getInventory().getItem(0).mNetId;
        place.mDestination.mContainer = place.mDestination.mContainerName.mContainer = ContainerSlotType::LevelEntity;
        place.mDestination.mStackNetworkId = chest.getContainer()->getContainerItem(0).mNetId;
        ItemStackRequestAction stage = place;
        stage.mDestination.mContainer = stage.mDestination.mContainerName.mContainer = ContainerSlotType::Inventory;
        stage.mDestination.mSlot = 1;
        stage.mDestination.mStackNetworkId = 0;

        ItemStackRequestAction take = place;
        take.mType = ItemStackRequestActionType::Take;
        std::swap(take.mSource, take.mDestination);
        ItemStackRequestAction split = take;
        split.mDestination.mSlot = 2;
        split.mDestination.mStackNetworkId = 0;
        ItemStackRequestPacket request;
        request.mRequests.resize(2);
        request.mRequests[0].mRequestId = -1;
        request.mRequests[0].mActions = {stage, place};
        request.mRequests[1].mRequestId = -3;
        request.mRequests[1].mActions = {take, split};

        std::vector<ItemStackResponseEntry> responses;
        bool chestRefreshed = false;
        const auto capture = [&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const auto type = Packet::peekId(header, sender, recipient);
            ReadOnlyBinaryStream body(bytes);
            if (type == MinecraftPacketIds::ItemStackResponse) {
                ItemStackResponsePacket response;
                response.readHeader(body);
                response.read(body, owner.getCodecContext());
                responses = std::move(response.mEntries);
            } else if (type == MinecraftPacketIds::InventoryContent) {
                InventoryContentPacket content;
                content.readHeader(body);
                content.read(body, owner.getCodecContext());
                if (content.mContainerId == window && !content.mContents.empty())
                    chestRefreshed = !responses.empty() && content.mContents[0].mCount == 62;
            }
            return false;
        };
        const auto send = [&]() {
            responses.clear();
            chestRefreshed = false;
            owner.getNetworkHandler().setOutboundFilter(capture);
            InventoryHandler::handleItemStackRequest(owner, id, player, request);
            owner.getNetworkHandler().setOutboundFilter(nullptr);
        };
        send();
        require(responses.size() == 2 && responses[0].mRequestId == -1 && responses[1].mRequestId == -3,
                "the response lost a request or changed their order");
        require(responses[0].mResult == ItemStackRequestHandler::RESULT_ERROR
                        && responses[1].mResult == ItemStackRequestHandler::RESULT_OK,
                "the full chest did not reject only the first request");
        require(player.getInventory().getItem(0).mCount == 5 && player.getInventory().getItem(1).isAir()
                        && player.getInventory().getItem(2).mCount == 1
                        && chest.getContainer()->getContainerItem(0).mCount == 62,
                "the rejected move changed the final stack counts");
        require(chestRefreshed, "the open chest did not resync after the response");

        const auto previousPosition = player.getPosition();
        player.setPosition(Vector3f(30.0f, 100.0f, 30.0f));
        request.mRequests.resize(1);
        request.mRequests[0].mRequestId = -5;
        take.mSource.mStackNetworkId = chest.getContainer()->getContainerItem(0).mNetId;
        take.mDestination.mStackNetworkId = player.getInventory().getItem(0).mNetId;
        request.mRequests[0].mActions = {take};
        send();
        require(responses.size() == 1 && responses.front().mRequestId == -5
                        && responses.front().mResult == ItemStackRequestHandler::RESULT_ERROR,
                "a move after walking away did not return an error");
        require(!chestRefreshed && chest.getContainer()->getContainerItem(0).mCount == 62
                        && player.getInventory().getItem(0).mCount == 5,
                "a move after walking away changed the inventory or refreshed the chest");
        player.setPosition(previousPosition);

        size_t disconnects = 0;
        owner.getNetworkHandler().setSendHook([&](const std::vector<NetworkIdentifier> &, MinecraftPacketIds packet) {
            if (packet == MinecraftPacketIds::Disconnect)
                ++disconnects;
            return true;
        });
        owner._disconnect(id, DisconnectReason::Timeout, "Timed out");
        owner._disconnect(id, DisconnectReason::Kicked, "Repeated close");
        require(disconnects == 1, "a pending disconnect sent another packet");
        owner.getNetworkHandler().setSendHook(nullptr);
        ServerTickProbe::leave(owner, id);
        require(owner.getPlayers().find(id) == owner.getPlayers().end(), "the player stayed after leaving");
        require(chest.getViewerCount() == 0, "the chest still counts the player who left");

        inventoryRegistry(owner);
        liveInventoryTransfer(owner);
        doubleChestTracksBothChunks(owner);
        windowsStayInTheirWorld(owner);
        goneChestIsClosedByTheServer(owner);
        sharedChestSyncsBothViewers(owner);
        deathDropsCursorAndStationItems(owner);
        keptInventoryKeepsCursorAndGrid(owner);
        closedScreenThrowsWhatDoesNotFit(owner);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-container-leave-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
    } catch (const std::exception &error) {
        std::clog << "Container leave regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
