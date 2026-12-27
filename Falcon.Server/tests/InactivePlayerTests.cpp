#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const Vector3i BLOCK(4, 101, 6);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void dropByTransaction(ServerNetworkHandler &server, ServerPlayer &player) {
        InventoryTransactionPacket packet;
        packet.mTransactionType = InventoryTransactionType::Normal;
        InventoryActionData world;
        world.mSource.mType = InventorySourceType::WorldInteraction;
        world.mSlot = 0;
        world.mToItem = player.getInventory().getItem(0);
        world.mToItem.mCount = 1;
        InventoryActionData slot;
        slot.mSource.mType = InventorySourceType::Container;
        slot.mSource.mContainerId = PlayerInventory::CONTAINER_ID_INVENTORY;
        slot.mSlot = 0;
        packet.mActions = {world, slot};
        InventoryHandler::handleTransaction(server, player, packet);
    }

    void dropByRequest(ServerNetworkHandler &server, ServerPlayer &player) {
        ItemStackRequestAction action;
        action.mType = ItemStackRequestActionType::Drop;
        action.mCount = 1;
        action.mSource.mContainerName.mContainer = ContainerSlotType::Inventory;
        action.mSource.mSlot = 0;
        ItemStackRequest request;
        request.mRequestId = -1;
        request.mActions.push_back(action);
        ItemStackRequestPacket packet;
        packet.mRequests.push_back(request);
        InventoryHandler::handleItemStackRequest(server, player.getNetworkIdentifier(), player, packet);
    }

    // what the player can do to the world: break, then drop by both paths
    void check(ServerNetworkHandler &server, ServerPlayer &player, bool allowed, const std::string &who) {
        require(BlockActionHandler::canBreakBlock(server, player, BLOCK) == allowed, who + ": wrong break permission");

        player.getInventory().setItem(0, server.createItemStack("minecraft:stone", 10));
        dropByTransaction(server, player);
        require(player.getInventory().getItem(0).mCount == (allowed ? 9 : 10), who + ": wrong transaction drop");
        dropByRequest(server, player);
        require(player.getInventory().getItem(0).mCount == (allowed ? 8 : 10), who + ": wrong request drop");
    }
}

int main() {
    try {
        ServerNetworkHandler server("Inactive player", "", 1);
        Level &level = server.getWorlds().getDefault().getOverworld();
        level.setSpawnPosition(Vector3i(500, 64, 500));
        level.insertChunk(LevelChunk(0, 0));
        const NetworkIdentifier id;
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4107).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.moveToLevel(level);
        player.setPosition(Vector3f(4.5f, 100.0f, 4.5f));
        player.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        player.getInventoryManager().attach(&player, &server);

        player.setGameType((int32_t) GameType::Survival);
        check(server, player, true, "survival");

        player.setGameType((int32_t) GameType::Spectator);
        check(server, player, false, "spectator");

        player.setGameType((int32_t) GameType::Survival);
        player.setDead(true);
        check(server, player, false, "dead");
        player.setDead(false);
        check(server, player, true, "respawned");

        std::cout << "inactive player checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
