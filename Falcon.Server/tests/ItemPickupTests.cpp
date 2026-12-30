#include "Core/Event/EventBus.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void partiallyFullInventoryPicksUpAvailableItems() {
        ServerNetworkHandler owner("Item pickup", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 3001).first->second;
        player.setName("Collector");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(0.5f, 100.0f, 0.5f));

        PlayerInventory &inventory = player.getInventory();
        inventory.setItem(0, owner.createItemStack("minecraft:diamond", 63));
        for (int slot = 1; slot < PlayerInventory::CONTAINER_SIZE; ++slot)
            inventory.setItem(slot, owner.createItemStack("minecraft:dirt", 64));

        ItemActor *dropped = owner.dropItem(level, Vector3f(0.5f, 101.0f, 0.5f),
                                            owner.createItemStack("minecraft:diamond", 4), Vector3f(), 0);
        require(dropped != nullptr, "could not create the dropped stack");

        auto &pickup = owner.getEventBus().before().mPlayerPickupItem;
        int offeredCount = 0;
        const uint32_t subscription = pickup.subscribe([&](PlayerPickupItemBeforeEvent &event) {
            offeredCount = event.mItem.mCount;
            event.cancel();
        });
        ItemActorHandler::tickItemActors(owner);
        pickup.unsubscribe(subscription);
        require(offeredCount == 1, "the pickup hook was not offered the available inventory space");
        require(inventory.getItem(0).mCount == 63 && owner.getItemEntities().size() == 1
                        && dropped->getItem().mCount == 4,
                "cancelling the pickup changed the inventory or the dropped stack");

        ItemActorHandler::tickItemActors(owner);

        require(inventory.getItem(0).mCount == 64, "the available inventory slot was not filled");
        require(owner.getItemEntities().size() == 1 && !dropped->isRemoved(),
                "the partially picked-up item entity was removed");
        require(dropped->getItem().mCount == 3, "the uncollected items did not remain on the ground");

        ItemActorHandler::tickItemActors(owner);
        require(owner.getItemEntities().size() == 1 && dropped->getItem().mCount == 3,
                "a full inventory lost the uncollected items");

        inventory.setItem(1, ItemStack::air());
        ItemActorHandler::tickItemActors(owner);
        require(owner.getItemEntities().empty(), "the remaining items were not picked up when space opened");
        require(inventory.getItem(0).mCount == 64 && inventory.getItem(1).mCount == 3,
                "partial pickup duplicated or lost items");

        player.setGameType((int32_t) GameType::Creative);
        inventory.setItem(1, owner.createItemStack("minecraft:dirt", 64));
        dropped = owner.dropItem(level, Vector3f(0.5f, 101.0f, 0.5f), owner.createItemStack("minecraft:diamond", 4),
                                 Vector3f(), 0);
        require(dropped != nullptr, "no creative drop");
        const auto cancelled = pickup.subscribe([&](PlayerPickupItemBeforeEvent &event) {
            offeredCount = event.mItem.mCount;
            event.cancel();
        });
        ItemActorHandler::tickItemActors(owner);
        pickup.unsubscribe(cancelled);
        require(offeredCount == 4 && owner.getItemEntities().size() == 1, "creative ignored pickup cancellation");
        ItemActorHandler::tickItemActors(owner);
        require(owner.getItemEntities().empty() && inventory.getItem(0).mCount == 64,
                "a full creative inventory left a drop behind or overfilled a slot");
        inventory.setItem(0, owner.createItemStack("minecraft:diamond", 63));
        owner.dropItem(level, Vector3f(0.5f, 101.0f, 0.5f), owner.createItemStack("minecraft:diamond", 4),
                       Vector3f(), 0);
        ItemActorHandler::tickItemActors(owner);
        require(owner.getItemEntities().empty() && inventory.getItem(0).mCount == 64,
                "creative did not keep the one item that fit and consume the rest");
    }

    void directItemDropsHonorSpawnAndRemoveEvents() {
        ServerNetworkHandler owner("Item events", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3f position(1.0f, 100.0f, 1.0f);
        const ItemStack diamond = owner.createItemStack("minecraft:diamond", 1);

        int attempts = 0;
        owner.getEventBus().before().mItemSpawn.subscribe([&](ItemSpawnBeforeEvent &event) {
            require(&event.mLevel == &level && event.mPosition == position, "item spawn lost its location");
            if (++attempts == 1)
                event.cancel();
            else
                event.mItem = owner.createItemStack("minecraft:emerald", 3);
        });
        require(ItemActorHandler::dropItem(owner, level, position, diamond, Vector3f(), 0) == nullptr
                        && owner.getItemEntities().empty(),
                "a direct drop bypassed spawn cancellation");
        ItemActor *item = owner.dropItem(level, position, diamond, Vector3f(), 0);
        require(item != nullptr && item->getItem().mCount == 3 && attempts == 2, "wrong drop event count or result");
        const int64_t uniqueId = item->getUniqueId();
        int removals = 0;
        owner.getEventBus().before().mActorRemove.subscribe([&](ActorRemoveBeforeEvent &event) {
            ++removals;
            require(&event.mActor == owner.getItemEntity(uniqueId), "the item was gone during the before remove event");
        });
        auto &despawn = owner.getEventBus().before().mItemDespawn;
        const auto veto = despawn.subscribe([](ItemDespawnBeforeEvent &event) { event.cancel(); });
        item->setAge(ItemActor::LIFETIME_TICKS);
        ItemActorHandler::tickItemActors(owner);
        require(owner.getItemEntity(uniqueId) == item && removals == 0, "a vetoed despawn announced a removal");
        despawn.unsubscribe(veto);

        item->setAge(ItemActor::LIFETIME_TICKS);
        ItemActorHandler::tickItemActors(owner);
        require(owner.getItemEntity(uniqueId) == nullptr && removals == 1, "an expired drop did not leave exactly once");
    }

    void restoredItemsKeepUniqueIds() {
        ServerNetworkHandler owner("Item restoration", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        std::vector<Tag> saved;
        const ItemStack stack = owner.createItemStack("minecraft:diamond", 1);
        for (int i = 0; i < 64; ++i) {
            const auto *item = owner.dropItem(level, Vector3f(1, 100, 1), stack, Vector3f(), 0);
            require(item != nullptr, "could not create the saved item");
            saved.push_back(item->saveNbt());
        }

        auto &items = owner.getItemEntities();
        items.resize(1);
        saved.push_back(saved.front());
        saved.push_back(saved[20]);
        saved.push_back(saved[63]);
        owner.spawnStoredActors(level, saved);
        require(items.size() == 64, "restoring items lost a stack or admitted a duplicate");
        for (size_t i = 0; i < items.size(); ++i)
            require(items[i]->getUniqueId() == saved[i].getLong("UniqueID"), "restored item order changed");
    }

    void contestedPickupKeepsPlayerOrderAcrossChunks() {
        ServerNetworkHandler owner("Contested item pickup", "", 2);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        level.insertChunk(LevelChunk(1, 0)).setPopulated(true);

        const auto addPlayer = [&](const NetworkIdentifier &id, float x) {
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, owner.allocateRuntimeId()).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(level);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setPosition(Vector3f(x, 100.0f, 0.5f));
        };
        addPlayer(NetworkIdentifier("west", 1), 15.5f);
        addPlayer(NetworkIdentifier("east", 2), 16.5f);
        ServerPlayer &first = owner.getPlayers().begin()->second;

        const ItemActor *dropped = owner.dropItem(level, Vector3f(16.0f, 101.0f, 0.5f),
                                                   owner.createItemStack("minecraft:diamond", 1), Vector3f(), 0);
        require(dropped != nullptr, "could not create the contested item");
        ItemActorHandler::tickItemActors(owner);

        require(owner.getItemEntities().empty(), "neither player picked up the contested item");
        require(first.getInventory().getItem(0).mCount == 1, "pickup changed the existing player priority");
    }

    void unloadedChunkTakesEveryItem() {
        ServerNetworkHandler owner("Item unload", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        require(level.openStorage(ServerPaths::getRoot().string()), "could not open the item storage");
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        level.insertChunk(LevelChunk(1, 0)).setPopulated(true);

        const ItemStack stack = owner.createItemStack("minecraft:diamond", 1);
        const auto drop = [&](float x) {
            require(owner.dropItem(level, Vector3f(x, 100.0f, 1.0f), stack, Vector3f(), 0) != nullptr,
                    "could not drop the item");
        };
        for (int i = 0; i < 32; ++i)
            drop(1.0f);
        drop(17.0f);
        owner.updateActorVisibility();
        // dropped after the last look at the items, as between two ticks
        drop(2.0f);

        require(owner.saveActorsForChunk(level, 0, 0, true), "the chunk was not saved");
        require(owner.getItemEntities().size() == 1, "unloading the chunk kept its items or took those next to it");
        owner.updateActorVisibility();
        owner.loadActorsForChunk(level, 0, 0);
        require(owner.getItemEntities().size() == 34, "the unloaded items did not come back once each");

        // both chunks leaving on one tick share one write
        const int64_t columns[] = {0, (int64_t) 1 << 32};
        ServerActor *tnt = owner.spawnActor(level, "minecraft:tnt", Vector3f(20.5f, 100.0f, 1.5f));
        require(tnt != nullptr, "the tnt did not spawn");
        const int64_t tntId = tnt->getUniqueId();
        owner.updateActorVisibility();
        require(owner.unloadActorColumns(level, {columns[0], columns[1]}), "the two chunks were not saved");
        require(owner.getItemEntities().empty() && owner.getActor(tntId) == nullptr,
                "unloading both chunks kept something of them");
        owner.loadActorsForChunk(level, 0, 0);
        require(owner.getItemEntities().size() == 33 && owner.getActor(tntId) == nullptr,
                "the first chunk did not get back what stood in it, and only that");
        owner.loadActorsForChunk(level, 1, 0);
        require(owner.getItemEntities().size() == 34 && owner.getActor(tntId) != nullptr,
                "the second chunk did not get back what stood in it");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-item-pickup-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        partiallyFullInventoryPicksUpAvailableItems();
        directItemDropsHonorSpawnAndRemoveEvents();
        restoredItemsKeepUniqueIds();
        contestedPickupKeepsPlayerOrderAcrossChunks();
        unloadedChunkTakesEveryItem();
        std::cout << "item pickup regressions passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
