#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/LiquidProperties.h"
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

    // what the game writes for a bare block name, measured on its own server
    void placedAsInTheGame() {
        ServerNetworkHandler owner("SetBlockStates", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        for (int32_t x = 0; x < 16; ++x)
            level.setBlockState(x, 63, 4, VanillaBlocks::DIRT().toBlockState());
        RecordingOrigin console(&owner);
        const auto put = [&](int32_t x, int32_t y, const std::string &block) {
            require(owner.getCommands().dispatch(console, "setblock " + std::to_string(x) + " " + std::to_string(y)
                                                                  + " 4 " + block),
                    "setblock " + block + " answered " + console.mLast);
            return level.getBlockState(x, y, 4);
        };

        require(put(0, 64, "chest").mStates.getString("minecraft:cardinal_direction") == "north",
                "a chest does not face north");
        require(put(2, 64, "amethyst_cluster").mStates.getString("minecraft:block_face") == "up",
                "a cluster does not stand on the floor");
        require(put(4, 64, "grass").mName == "minecraft:grass_block", "grass is not the grass block");

        put(6, 64, "tall_grass");
        const BlockState upper = level.getBlockState(6, 65, 4);
        require(upper.mName == "minecraft:tall_grass" && upper.mStates.getBool("upper_block_bit", false),
                "tall grass came without its upper half");

        require(put(8, 64, "torch").mStates.getString("torch_facing_direction") == "top", "a torch is not on the floor");
        level.setBlockState(9, 64, 4, VanillaBlocks::STONE().toBlockState());
        require(put(10, 64, "torch").mStates.getString("torch_facing_direction") == "west",
                "a torch did not take the wall on its west");
        require(put(10, 64, "soul_torch").mStates.getString("torch_facing_direction") == "unknown",
                "a soul torch took a side");

        for (const char *name: {"tube_coral_fan", "kelp", "seagrass", "sea_pickle"}) {
            put(12, 64, name);
            const BlockState *water = level.peekBlockPtr(12, 64, 4, 1);
            require(water != nullptr && water->mName == "minecraft:water",
                    std::string(name) + " came without its water");
            // the plant first, or its water would move to its place
            level.setBlockStateAtLayer(12, 64, 4, 1, BlockState("minecraft:air"));
            level.setBlockState(12, 64, 4, BlockState("minecraft:air"));
        }
        put(12, 64, "dead_tube_coral_fan");
        require(level.peekBlockPtr(12, 64, 4, 1)->mName == "minecraft:air", "a dead fan came with water");

        // what stands on farmland and on a path
        const auto under = [&](const std::string &soil, const std::string &cover) {
            level.setBlockState(14, 64, 4, BlockState("minecraft:air"));
            level.setBlockState(14, 63, 4, BlockState(soil));
            put(14, 64, cover);
            return level.getBlockState(14, 63, 4).mName;
        };
        for (const char *cover: {"glass", "oak_slab", "calcite_slab", "oak_fence", "chest", "ice", "oak_leaves", "piston"})
            require(under("minecraft:farmland", cover) == "minecraft:farmland",
                    std::string("farmland died under ") + cover);
        for (const char *cover: {"stone", "oak_planks", "glowstone", "honey_block", "soul_sand"})
            require(under("minecraft:farmland", cover) == "minecraft:dirt", std::string("farmland lived under ") + cover);
        for (const char *cover: {"glass", "oak_slab", "stone", "chest"})
            require(under("minecraft:grass_path", cover) == "minecraft:dirt", std::string("a path lived under ") + cover);
        for (const char *cover: {"fence_gate", "white_carpet", "torch"})
            require(under("minecraft:grass_path", cover) == "minecraft:grass_path",
                    std::string("a path died under ") + cover);
    }

    // what water does to a block, and whether two sources make a third one over it
    void washed() {
        const auto reaction = [](const char *name) {
            return LiquidProperties::of(VanillaBlocks::fromIdentifier(name)->toBlockState()).reaction;
        };
        for (const char *name: {"minecraft:torch", "minecraft:skeleton_skull", "minecraft:nether_wart",
                                "minecraft:weeping_vines", "minecraft:cave_vines_body_with_berries"})
            require(reaction(name) == LiquidReaction::Popped, std::string(name) + " does not drop in water");
        for (const char *name: {"minecraft:straw_bed", "minecraft:soul_fire", "minecraft:snow_layer"})
            require(reaction(name) == LiquidReaction::Broken, std::string(name) + " is not washed away");
        for (const char *name: {"minecraft:compound_creator", "minecraft:lab_table"})
            require(reaction(name) == LiquidReaction::NoReaction, std::string(name) + " does not take the water in");

        const auto solid = [](const char *name) {
            return LiquidProperties::of(VanillaBlocks::fromIdentifier(name)->toBlockState()).solid;
        };
        for (const char *name: {"minecraft:torch", "minecraft:skeleton_skull", "minecraft:web", "minecraft:lever"})
            require(!solid(name), std::string("a source forms over ") + name);
        for (const char *name: {"minecraft:stone", "minecraft:glass", "minecraft:oak_slab", "minecraft:chest"})
            require(solid(name), std::string("no source forms over ") + name);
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
        placedAsInTheGame();
        washed();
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
