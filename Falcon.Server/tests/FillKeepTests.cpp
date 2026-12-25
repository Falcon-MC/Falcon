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

    // replaceable blocks and blocks the game draws as nothing: keep places into none of them
    std::vector<BlockState> occupied() {
        return {VanillaBlocks::SHORT_GRASS().toBlockState(), VanillaBlocks::WATER().toBlockState(),
                VanillaBlocks::SNOW_LAYER().toBlockState(), VanillaBlocks::STRUCTURE_VOID().toBlockState(),
                VanillaBlocks::LIGHT_BLOCK_15().toBlockState()};
    }

    // air, the occupied blocks, air again; on dirt, where the plants and the snow stay
    void lay(Level &level, int32_t z) {
        const std::vector<BlockState> blocks = occupied();
        for (int32_t x = 0; x <= (int32_t) blocks.size() + 1; ++x) {
            level.setBlockState(x, 63, z, VanillaBlocks::DIRT().toBlockState());
            level.setBlockState(x, 64, z, x == 0 || x > (int32_t) blocks.size() ? VanillaBlocks::AIR().toBlockState()
                                                                                : blocks[x - 1]);
        }
    }

    std::string nameAt(Level &level, int32_t x, int32_t y, int32_t z) {
        return level.getBlockState(x, y, z).mName;
    }

    void run() {
        ServerNetworkHandler owner("FillKeep", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        lay(level, 0);
        lay(level, 1);

        RecordingOrigin console(&owner);
        CommandMap &commands = owner.getCommands();
        const std::vector<BlockState> blocks = occupied();
        for (int32_t x = 1; x <= (int32_t) blocks.size(); ++x) {
            const std::string command = "setblock " + std::to_string(x) + " 64 0 stone keep";
            require(!commands.dispatch(console, command) && console.mLast == "commands.setblock.noChange",
                    "setblock keep placed into " + blocks[x - 1].mName + ": " + console.mLast);
            require(nameAt(level, x, 64, 0) == blocks[x - 1].mName, "setblock keep replaced " + blocks[x - 1].mName);
        }
        require(commands.dispatch(console, "setblock 0 64 0 stone keep") && console.mLast == "commands.setblock.success"
                        && nameAt(level, 0, 64, 0) == "minecraft:stone",
                "setblock keep did not place into air: " + console.mLast);

        // the count is the air filled
        require(commands.dispatch(console, "fill 0 64 1 6 64 1 stone keep") && console.mLast == "commands.fill.success|2",
                "fill keep did not fill only the air: " + console.mLast);
        require(nameAt(level, 0, 64, 1) == "minecraft:stone" && nameAt(level, 6, 64, 1) == "minecraft:stone",
                "fill keep left the air");
        for (int32_t x = 1; x <= (int32_t) blocks.size(); ++x)
            require(nameAt(level, x, 64, 1) == blocks[x - 1].mName, "fill keep replaced " + blocks[x - 1].mName);

        // nothing left to fill: the game fails with a count of zero
        require(!commands.dispatch(console, "fill 0 64 1 6 64 1 stone keep")
                        && console.mLast == "commands.fill.success|0",
                "a fill that placed nothing answered " + console.mLast);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-fill-keep-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        std::cout << "fill keep checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Fill keep regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
