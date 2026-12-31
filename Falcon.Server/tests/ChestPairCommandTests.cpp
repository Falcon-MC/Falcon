#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/FurnaceBlockActor.h"
#include "World/Level/Block/Actor/HopperBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/Level.h"
#include "World/Level/Structure/McStructure.h"
#include "World/Level/Structure/PackJigsaw.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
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

    bool pairedWith(Level &level, const Vector3i &position, const Vector3i &other) {
        ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
        return chest != nullptr && chest->isPaired() && chest->getPairPosition() == other
               && chest->getContainer()->getContainerSize() == 54 && chest->getSpawnCompound().get("pairx") != nullptr;
    }

    bool isSingle(Level &level, const Vector3i &position) {
        ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
        return chest != nullptr && !chest->isPaired() && chest->getContainer()->getContainerSize() == 27
               && chest->getSpawnCompound().get("pairx") == nullptr;
    }

    void filteredJigsawChest(ServerNetworkHandler &owner, Level &level, const McStructure &structure) {
        const auto pack = ServerPaths::getRoot() / "chest_pack";
        const auto worldgen = pack / "worldgen";
        std::filesystem::create_directories(worldgen / "template_pools");
        std::filesystem::create_directories(worldgen / "processors");
        std::ofstream(worldgen / "template_pools" / "chests.json") << R"json({
            "minecraft:template_pool": {
                "description": { "identifier": "test:chests" },
                "elements": [{ "weight": 1, "element": { "location": "test:pair", "processors": "test:protect" } }]
            }
        })json";
        std::ofstream(worldgen / "processors" / "protect.json") << R"json({
            "minecraft:processor_list": {
                "description": { "identifier": "test:protect" },
                "processors": [{ "processor_type": "minecraft:protected_blocks", "value": ["minecraft:stone"] }]
            }
        })json";

        PackJigsaw jigsaw;
        jigsaw.addPack(pack.string());
        const auto pair = std::make_shared<McStructure>(structure);
        const auto find = [&](const std::string &name) { return name == "test:pair" ? pair : nullptr; };
        const Vector3i at(8, 91, 8);
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        level.setBlock(Vector3i(at.x + 1, at.y, at.z), stone, false);
        level.setBlock(Vector3i(at.x, at.y, at.z + 1), stone, false);
        PackJigsaw::Box bounds;
        std::string error;
        require(jigsaw.place(owner, level, "test:chests", "", 0, at, {}, find, 0, bounds, error),
                "the jigsaw piece could not be placed: " + error);
        require(isSingle(level, at), "the jigsaw kept a link to a chest excluded by its processor");
    }

    void copiedChests() {
        ServerNetworkHandler owner("ChestCopies", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        RecordingOrigin console(&owner);
        const auto run = [&](const std::string &line) { return owner.getCommands().dispatch(console, line); };

        const Vector3i left(4, 70, 3);
        const Vector3i right(5, 70, 3);
        require(run("fill 4 70 3 5 70 3 chest") && pairedWith(level, left, right), "the source chests did not pair");
        ChestBlockActor *source = level.getBlockActors().find<ChestBlockActor>(left);
        source->getPrimary()->getInventory().setContainerItem(0, owner.createItemStack("minecraft:diamond", 1));

        const Vector3i copyLeft(9, 82, 5);
        const Vector3i copyRight(10, 82, 5);
        require(run("clone 4 70 3 5 70 3 9 82 5") && pairedWith(level, copyLeft, copyRight)
                        && pairedWith(level, copyRight, copyLeft) && pairedWith(level, left, right),
                "clone did not translate both halves or disturbed the source");

        auto &actors = level.getBlockActors();
        const auto saved = actors.saveChunk(0, 0);
        actors.unloadChunk(0, 0);
        actors.loadChunk(0, 0, saved, owner.getCodecContext());
        require(pairedWith(level, copyLeft, copyRight) && pairedWith(level, copyRight, copyLeft),
                "the copied pair did not survive reloading the block actors");

        require(run("setblock 11 83 5 stone") && !run("clone 4 70 3 4 70 3 11 83 5")
                        && !run("clone 5 70 3 5 70 3 11 83 5 masked normal")
                        && !run("clone 4 70 3 4 70 3 11 83 5 replace move")
                        && level.getBlockState(11, 83, 5).mName == BlockNames::STONE && pairedWith(level, left, right),
                "a partial clone changed the source pair or the destination");
        require(run("setblock 3 70 3 gold_block") && run("clone 3 70 3 4 70 3 10 83 5 replace move")
                        && level.getBlockState(3, 70, 3).mName == BlockNames::AIR
                        && level.getBlockState(10, 83, 5).mName == "minecraft:gold_block"
                        && level.getBlockState(11, 83, 5).mName == BlockNames::STONE && pairedWith(level, left, right),
                "moving a selection ending mid-chest did not move just the other blocks");

        require(run("structure save double_chest 4 70 3 5 70 3 false memory true")
                        && run("structure load double_chest 7 85 8 90_degrees z false true"),
                "the rotated and mirrored structure could not be loaded: " + console.mLast);
        const Vector3i rotatedLeft(7, 85, 9);
        const Vector3i rotatedRight(7, 85, 8);
        require(pairedWith(level, rotatedLeft, rotatedRight) && pairedWith(level, rotatedRight, rotatedLeft),
                "the structure did not rotate and mirror the chest pair");
        for (const Vector3i &position: {rotatedLeft, rotatedRight}) {
            const ItemStack &item = actors.find<ChestBlockActor>(position)->getContainer()->getContainerItem(0);
            require(item.mDefinition != nullptr && item.mDefinition->getIdentifier() == "minecraft:diamond",
                    "the copied halves did not expose the same lead inventory");
        }

        require(run("structure save half_chest 4 70 3 4 70 3 false memory true")
                        && run("structure load half_chest 3 86 8") && isSingle(level, Vector3i(3, 86, 8)),
                "saving only one half left a pairing in the loaded structure");

        const McStructure structure = McStructure::capture(owner, level, left, right, true, false);
        filteredJigsawChest(owner, level, structure);
        McStructure::PlaceOptions options;
        options.mEntities = false;
        // at 50 percent, seed zero keeps the second cell
        options.mIntegrity = 0.5f;
        structure.place(owner, level, Vector3i(3, 87, 8), options);
        require(actors.find(Vector3i(3, 87, 8)) == nullptr && isSingle(level, Vector3i(4, 87, 8)),
                "integrity left a link to the missing half");

        std::vector<Vector3i> pendingUpdates;
        options.mIntegrity = 1.0f;
        options.mPendingBlockUpdates = &pendingUpdates;
        options.mFinishBlockUpdates = false;
        options.mToCell = 1;
        const Vector3i animatedLeft(3, 88, 8);
        const Vector3i animatedRight(4, 88, 8);
        structure.place(owner, level, animatedLeft, options);
        ChestBlockActor *first = actors.find<ChestBlockActor>(animatedLeft);
        require(first != nullptr && first->getContainer()->getContainerSize() == 27,
                "the first animated half exposed a missing partner's inventory");
        options.mFromCell = 1;
        options.mToCell = 2;
        options.mFinishBlockUpdates = true;
        structure.place(owner, level, animatedLeft, options);
        require(pairedWith(level, animatedLeft, animatedRight) && pairedWith(level, animatedRight, animatedLeft),
                "the structure lost a pair across animation slices");

        require(run("setblock 4 70 5 copper_chest") && run("setblock 5 70 5 waxed_oxidized_copper_chest")
                        && pairedWith(level, Vector3i(4, 70, 5), Vector3i(5, 70, 5))
                        && run("clone 4 70 5 5 70 5 9 89 5 filtered normal copper_chest 0")
                        && isSingle(level, Vector3i(9, 89, 5)) && actors.find(Vector3i(10, 89, 5)) == nullptr,
                "a filtered clone kept a link to the excluded copper chest");

        require(run("clone 4 70 3 5 70 3 9 89 8 replace move")
                        && pairedWith(level, Vector3i(9, 89, 8), Vector3i(10, 89, 8))
                        && pairedWith(level, Vector3i(10, 89, 8), Vector3i(9, 89, 8))
                        && actors.find(left) == nullptr && actors.find(right) == nullptr,
                "moving the source destroyed the saved pair");
    }

    // the states of a block, from the console: /setblock places them and /testforblock tells them apart
    void blockStates() {
        ServerNetworkHandler owner("StatesCommand", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        RecordingOrigin console(&owner);
        const auto run = [&](const std::string &command) { return owner.getCommands().dispatch(console, command); };
        require(run(R"(setblock 4 70 4 glow_lichen ["multi_face_direction_bits"=8])")
                        && level.getBlockState(4, 70, 4).mStates.getInt("multi_face_direction_bits", 0) == 8,
                "/setblock lost the states of a block: " + console.mLast);
        require(run(R"(setblock 4 70 4 glow_lichen ["multi_face_direction_bits"=4] replace)")
                        && !run(R"(setblock 4 70 4 stone ["multi_face_direction_bits"=4])")
                        && !run("setblock 4 70 4 stone replace keep"),
                "/setblock took a state the block does not have or a second mode");
        require(run("testforblock 4 70 4 glow_lichen")
                        && run(R"(testforblock 4 70 4 glow_lichen ["multi_face_direction_bits"=4])")
                        && !run(R"(testforblock 4 70 4 glow_lichen ["multi_face_direction_bits"=8])"),
                "/testforblock does not tell the states of a block apart");
        // over water, a block that can hold some keeps it; the water is what stays once that block is gone
        BlockState water("minecraft:water");
        water.mStates = Tag::ofCompound();
        water.mStates.putInt("liquid_depth", 0);
        const auto held = [&] { return level.getBlockStateAtLayer(8, 70, 8, 1).mName == "minecraft:water"; };
        level.setBlockState(8, 70, 8, water);
        require(run("setblock 8 70 8 oak_stairs") && held(), "/setblock dried the stairs it put in water");
        require(run("setblock 8 70 8 air") && level.getBlockState(8, 70, 8).mName == "minecraft:water",
                "the water of the stairs went with them");
        require(run("fill 8 70 8 8 70 8 oak_fence") && held(), "/fill dried the fence it put in water");
        require(run("setblock 8 70 8 stone") && !held(), "a stone holds water");
        require(run("setworldspawn 4 71 4") && level.getSpawnPosition() == Vector3i(4, 71, 4) && !run("setworldspawn"),
                "the console cannot name the world spawn");
    }

    // no player places or opens anything: the item still goes from the ground to the furnace
    void hopperOverFurnace() {
        ServerNetworkHandler owner("HopperCommand", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        RecordingOrigin console(&owner);
        require(owner.getCommands().dispatch(console, "setblock 8 64 8 blast_furnace")
                        && owner.getCommands().dispatch(console, "fill 8 65 8 8 65 8 hopper"),
                "the furnace and the hopper were not placed: " + console.mLast);
        ItemActorHandler::dropItem(owner, level, Vector3f(8.5f, 66.0f, 8.5f),
                                   owner.createItemStack("minecraft:raw_iron", 1), Vector3f(0.0f, 0.0f, 0.0f), 0);
        for (int tick = 0; tick < HopperBlockActor::COOLDOWN_TICKS * 3; ++tick)
            level.getBlockActors().tick(owner);

        FurnaceBlockActor *furnace = level.getBlockActors().find<FurnaceBlockActor>(Vector3i(8, 64, 8));
        require(furnace != nullptr && furnace->mKind == FurnaceKind::BlastFurnace,
                "a furnace set by /setblock has no contents of its kind");
        require(!furnace->getContainer()->getContainerItem(FurnaceInventory::SLOT_INPUT).isAir(),
                "a hopper set by /fill did not carry the item over it to the furnace below");
    }

    void run() {
        ServerNetworkHandler owner("ChestPairCommand", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        // a running server owns its levels: without it a placement reaches no block
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        RecordingOrigin console(&owner);
        CommandMap &commands = owner.getCommands();

        require(commands.dispatch(console, "setblock 0 64 0 chest") && commands.dispatch(console, "setblock 1 64 0 chest"),
                "setblock did not place the chests: " + console.mLast);
        require(pairedWith(level, Vector3i(0, 64, 0), Vector3i(1, 64, 0))
                        && pairedWith(level, Vector3i(1, 64, 0), Vector3i(0, 64, 0)),
                "two chests set by /setblock side by side did not pair");

        require(commands.dispatch(console, "fill 0 64 2 1 64 2 trapped_chest") && console.mLast == "commands.fill.success|2",
                "fill did not place the trapped chests: " + console.mLast);
        require(pairedWith(level, Vector3i(0, 64, 2), Vector3i(1, 64, 2))
                        && pairedWith(level, Vector3i(1, 64, 2), Vector3i(0, 64, 2)),
                "two trapped chests set by /fill did not pair");

        // a chest the command sets beside a chest of another kind stays single
        require(commands.dispatch(console, "setblock 0 64 4 chest")
                        && commands.dispatch(console, "setblock 1 64 4 trapped_chest"),
                "setblock did not place the mixed chests: " + console.mLast);
        ChestBlockActor *plain = level.getBlockActors().find<ChestBlockActor>(Vector3i(0, 64, 4));
        ChestBlockActor *trapped = level.getBlockActors().find<ChestBlockActor>(Vector3i(1, 64, 4));
        require(plain != nullptr && trapped != nullptr && !plain->isPaired() && !trapped->isPaired(),
                "a chest paired with a trapped chest");

        // a third chest beside a double chest stays single
        require(commands.dispatch(console, "setblock 2 64 0 chest"), "setblock did not place the third chest");
        ChestBlockActor *third = level.getBlockActors().find<ChestBlockActor>(Vector3i(2, 64, 0));
        require(third != nullptr && !third->isPaired() && pairedWith(level, Vector3i(1, 64, 0), Vector3i(0, 64, 0)),
                "a chest set beside a double chest took one of its halves");

        // any block change reported as a placement pairs it, a player's included
        level.setBlock(Vector3i(0, 64, 6), VanillaBlocks::CHEST().toBlockState(), false);
        level.onBlockPlaced(Vector3i(0, 64, 6), VanillaBlocks::CHEST().toBlockState());
        level.setBlock(Vector3i(1, 64, 6), VanillaBlocks::CHEST().toBlockState(), false);
        level.onBlockPlaced(Vector3i(1, 64, 6), VanillaBlocks::CHEST().toBlockState());
        require(pairedWith(level, Vector3i(1, 64, 6), Vector3i(0, 64, 6)), "a placed chest did not pair");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-chest-pair-command-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        copiedChests();
        hopperOverFurnace();
        blockStates();
        std::cout << "chest pair command checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Chest pair command regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
