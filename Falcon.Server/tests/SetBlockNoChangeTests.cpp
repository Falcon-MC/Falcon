#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/ServerPaths.h"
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

    void run() {
        ServerNetworkHandler owner("SetBlockNoChange", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        for (int32_t x = 0; x <= 2; ++x)
            level.setBlockState(x, 63, 0, VanillaBlocks::DIRT().toBlockState());
        level.setBlockState(0, 64, 0, VanillaBlocks::STONE().toBlockState());

        RecordingOrigin console(&owner);
        CommandMap &commands = owner.getCommands();

        require(!commands.dispatch(console, "setblock 0 64 0 stone") && console.mLast == "commands.setblock.noChange",
                "setblock over the same block answered " + console.mLast);
        require(!commands.dispatch(console, "setblock 0 64 0 stone replace")
                        && console.mLast == "commands.setblock.noChange",
                "setblock replace over the same block answered " + console.mLast);

        // destroy breaks the block first: the place that follows is a change
        require(commands.dispatch(console, "setblock 0 64 0 stone destroy")
                        && console.mLast == "commands.setblock.success"
                        && level.getBlockState(0, 64, 0).mName == "minecraft:stone",
                "setblock destroy over the same block answered " + console.mLast);

        require(!commands.dispatch(console, "setblock 1 64 0 air") && console.mLast == "commands.setblock.noChange",
                "setblock air into air answered " + console.mLast);
        require(!commands.dispatch(console, "setblock 1 64 0 air keep") && console.mLast == "commands.setblock.noChange",
                "setblock air keep into air answered " + console.mLast);

        // the same block turned another way is a change: the command sets its default states
        BlockState turned = VanillaBlocks::SANDSTONE_STAIRS().toBlockState();
        turned.mStates.putInt("weirdo_direction", 2);
        level.setBlockState(2, 64, 0, turned);
        require(commands.dispatch(console, "setblock 2 64 0 sandstone_stairs")
                        && console.mLast == "commands.setblock.success",
                "setblock over a stair facing another way answered " + console.mLast);
        require(level.getBlockState(2, 64, 0) == VanillaBlocks::SANDSTONE_STAIRS().toBlockState(),
                "setblock did not turn the stair back to its default states");
        require(!commands.dispatch(console, "setblock 2 64 0 sandstone_stairs")
                        && console.mLast == "commands.setblock.noChange",
                "setblock over the default stair answered " + console.mLast);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-setblock-no-change-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        std::cout << "setblock no change checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Setblock no change regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
