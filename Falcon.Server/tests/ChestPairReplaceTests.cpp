#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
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

    class RecordingOrigin : public ServerCommandOrigin {
    public:
        explicit RecordingOrigin(ServerNetworkHandler *handler) : ServerCommandOrigin(handler) {}

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            mLast = key;
            for (const std::string &parameter: parameters)
                mLast += "|" + parameter;
        }

        std::string mLast;
    };

    ChestBlockActor &placeChest(Level &level, const Vector3i &position) {
        level.setBlock(position, VanillaBlocks::CHEST().toBlockState(), false);
        return ChestBlock::getOrCreate(level, position);
    }

    // what the game saves and sends for a half whose pair split
    bool toldToUnpair(const Tag &data) {
        return data.get("forceunpair") != nullptr && data.getByte("forceunpair") == 1 && data.get("pairx") == nullptr;
    }

    void run() {
        ServerNetworkHandler owner("ChestPair", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        for (int32_t x = -1; x <= 0; ++x)
            level.insertChunk(LevelChunk(x, 0)).setPopulated(true);

        const Vector3i left(0, 64, 4);
        const Vector3i right(1, 64, 4);
        const Vector3i farLeft(-1, 64, 4);
        ChestBlockActor &kept = placeChest(level, left);
        placeChest(level, right);
        ChestBlock::pair(level, left);
        require(kept.isPaired(), "the test chests did not pair");

        RecordingOrigin console(&owner);
        CommandMap &commands = owner.getCommands();
        require(commands.dispatch(console, "setblock 1 64 4 stone") && console.mLast == "commands.setblock.success",
                "setblock did not replace the chest: " + console.mLast);
        require(level.getBlockActors().find(right) == nullptr, "the replaced half kept its block actor");
        require(!kept.isPaired(), "the half left behind stayed paired to a chest that is gone");
        require(toldToUnpair(kept.saveNbt()) && toldToUnpair(kept.getSpawnCompound()),
                "the half left behind does not tell clients its pair split");

        // the neighbour pairs again, and a new pair no longer tells anyone to split
        ChestBlockActor &other = placeChest(level, farLeft);
        ChestBlock::pair(level, farLeft);
        require(kept.isPaired() && other.isPaired(), "the half left behind could not pair with a new chest");
        require(kept.saveNbt().get("forceunpair") == nullptr && kept.getSpawnCompound().get("pairx") != nullptr,
                "a new pair still told clients to split");

        const NetworkIdentifier id;
        ServerPlayer player(id, 4002);
        player.moveToLevel(level);
        player.setPosition(Vector3f(0.5f, 64.0f, 2.5f));
        InventoryManager &manager = player.getInventoryManager();
        manager.attach(&player, &owner);
        require(manager.onClientOpenChest(left) && kept.getViewerCount() == 1, "the double chest did not open");

        // another chest in its place keeps the block actor: the command splits the pair all the same
        require(commands.dispatch(console, "fill -1 64 4 -1 64 4 trapped_chest")
                        && console.mLast == "commands.fill.success|1",
                "fill did not replace the chest: " + console.mLast);
        require(level.getBlockActors().find<ChestBlockActor>(farLeft) == &other && !other.isPaired()
                        && !kept.isPaired(),
                "a trapped chest took over the pair of the chest it replaced");
        require(kept.getViewerCount() == 0, "the split chest still counted the player looking into the double chest");
        manager.closeAllWindows();
        require(kept.getViewerCount() == 0, "closing the window after the split left a viewer counted");

        // any other replacement removes the block actor, which splits the pair too
        placeChest(level, right);
        ChestBlock::pair(level, right);
        require(kept.isPaired(), "the chests did not pair again");
        level.setBlock(right, VanillaBlocks::DIRT().toBlockState(), false);
        require(!kept.isPaired() && toldToUnpair(kept.saveNbt()), "a plain block change left the pair whole");

        // and so does breaking it
        placeChest(level, right);
        ChestBlock::pair(level, right);
        require(kept.isPaired(), "the chests did not pair a third time");
        require(commands.dispatch(console, "setblock 1 64 4 air destroy"), "setblock did not break the chest");
        require(level.getBlockActors().find(right) == nullptr && !kept.isPaired() && toldToUnpair(kept.saveNbt()),
                "breaking a half left the pair whole");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-chest-pair-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        std::cout << "chest pair checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Chest pair regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
