#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/MultifaceBlock.h"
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

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void placement() {
        Level level("multiface-test", 2);
        level.insertChunk(LevelChunk(0, 0));
        const Vector3i position(8, 20, 8);
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const BlockState shortGrass = VanillaBlocks::SHORT_GRASS().toBlockState();
        const BlockState air = VanillaBlocks::AIR().toBlockState();

        for (const char *name: {BlockNames::SCULK_VEIN, BlockNames::GLOW_LICHEN, BlockNames::RESIN_CLUMP}) {
            const auto *block = dynamic_cast<const MultifaceBlock *>(VanillaBlocks::fromIdentifier(name));
            require(block != nullptr, std::string(name) + " is not a multiface block");

            for (int face = 0; face < 6; ++face) {
                const Vector3i support = PlacementOrientation::relativePosition(position, face ^ 1);
                level.setBlock(support, stone, false);
                require(block->canPlaceAt(level, position, face), std::string(name) + " rejected a full face");
                level.setBlock(support, shortGrass, false);
                require(!block->canPlaceAt(level, position, face), std::string(name) + " clung to short grass");
                level.setBlock(support, air, false);
                require(!block->canPlaceAt(level, position, face), std::string(name) + " clung to air");
            }
        }
    }

    // a vein on the floor and the north wall
    void support() {
        ServerNetworkHandler owner("Multiface", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.setSpawnPosition(Vector3i(500, 64, 500));
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3i position(8, 70, 8);
        const Vector3i floor(8, 69, 8);
        const Vector3i wall(8, 70, 7);
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const BlockState air = VanillaBlocks::AIR().toBlockState();
        level.setBlockState(floor.x, floor.y, floor.z, stone);
        level.setBlockState(wall.x, wall.y, wall.z, stone);

        BlockState vein = VanillaBlocks::SCULK_VEIN().toBlockState();
        vein.mStates.putInt("multi_face_direction_bits",
                            PlacementOrientation::multiFaceBit(PlacementOrientation::FACE_DOWN)
                                    | PlacementOrientation::multiFaceBit(PlacementOrientation::FACE_NORTH));
        level.setBlockState(position.x, position.y, position.z, vein);
        const Block *block = VanillaBlocks::fromIdentifier(BlockNames::SCULK_VEIN);

        block->onNeighbourChanged(owner, level, position, vein);
        require(level.getBlockState(position.x, position.y, position.z) == vein, "a supported vein changed");

        level.setBlockState(wall.x, wall.y, wall.z, air);
        block->onNeighbourChanged(owner, level, position, vein);
        const BlockState floorOnly = level.getBlockState(position.x, position.y, position.z);
        require(floorOnly.mName == BlockNames::SCULK_VEIN
                        && floorOnly.mStates.getInt("multi_face_direction_bits", 0)
                                   == PlacementOrientation::multiFaceBit(PlacementOrientation::FACE_DOWN),
                "the vein kept the face of the removed wall");

        level.setBlockState(floor.x, floor.y, floor.z, air);
        block->onNeighbourChanged(owner, level, position, floorOnly);
        require(level.getBlockState(position.x, position.y, position.z).mName == BlockNames::AIR,
                "a vein with no support left stayed");

        // one face goes at each change, the one on the ceiling last
        vein.mStates.putInt("multi_face_direction_bits", 63);
        level.setBlock(position, vein, true);
        require(level.getBlockState(position.x, position.y, position.z) == vein, "a vein lost a face as it was set");
        for (const int left: {31, 23, 19, 3, 2}) {
            block->onNeighbourChanged(owner, level, position,
                                      level.getBlockState(position.x, position.y, position.z));
            require(level.getBlockState(position.x, position.y, position.z)
                                    .mStates.getInt("multi_face_direction_bits", 0) == left,
                    "the vein did not lose its faces one by one down to " + std::to_string(left));
        }
    }

    void vineSupport() {
        using namespace PlacementOrientation;
        ServerNetworkHandler owner("Vines", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.setSpawnPosition(Vector3i(500, 64, 500));
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3i position(8, 70, 8);
        const Vector3i lower = relativePosition(position, FACE_DOWN);
        const Vector3i north = relativePosition(position, FACE_NORTH);
        const Vector3i west = relativePosition(position, FACE_WEST);
        const Vector3i ceiling = relativePosition(position, FACE_UP);
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const BlockState air = VanillaBlocks::AIR().toBlockState();
        const auto vineState = [&level](const Vector3i &pos) { return level.getBlockState(pos.x, pos.y, pos.z); };

        const Block *block = VanillaBlocks::fromIdentifier("minecraft:vine");
        require(block != nullptr, "the vine block was not registered");
        BlockPlacementContext placement;
        placement.mFace = FACE_SOUTH;
        BlockState vine = block->applyPlacementOrientation(block->toBlockState(), placement);
        require(vine.mStates.getInt("vine_direction_bits", 0) == 4, "the vine did not record its north support");

        level.setBlock(north, stone, false);
        level.setBlock(west, stone, false);
        level.setBlock(lower, vine, false);
        vine.mStates.putInt("vine_direction_bits", 6);
        level.setBlock(position, vine, true);
        require(vineState(lower).mName == "minecraft:vine", "the lower vine lost its support from above");

        level.setBlock(north, air, true);
        require(vineState(position).mStates.getInt("vine_direction_bits", 0) == 2,
                "the vine did not keep only its west attachment");
        require(vineState(lower).mName == BlockNames::AIR, "the lower vine kept its removed attachment");
        level.setBlock(west, air, true);
        require(vineState(position).mName == BlockNames::AIR, "an unsupported wall vine stayed");

        placement.mFace = FACE_DOWN;
        level.setBlock(ceiling, stone, false);
        level.setBlock(position, block->applyPlacementOrientation(block->toBlockState(), placement), true);
        require(vineState(position).mName == "minecraft:vine", "a ceiling vine lost its support");
        level.setBlock(ceiling, air, true);
        require(vineState(position).mName == BlockNames::AIR, "an unsupported ceiling vine stayed");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-multiface-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        placement();
        support();
        vineSupport();
        std::cout << "multiface block checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
