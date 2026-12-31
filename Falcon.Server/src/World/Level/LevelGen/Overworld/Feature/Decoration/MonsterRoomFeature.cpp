#include "World/Level/LevelGen/Overworld/Feature/Decoration/MonsterRoomFeature.h"

#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/MobSpawnerBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/LevelGen/Overworld/Feature/FeatureRandom.h"

namespace {
    using DecorationSupport::isAir;
    using DecorationSupport::isSolid;
    using FeatureRandom::nextInt;

    constexpr const char *LOOT_TABLE = "loot_tables/chests/simple_dungeon.json";
    constexpr int32_t CHEST_COUNT = 2;
    constexpr int32_t CHEST_ATTEMPTS = 3;
    constexpr int32_t MAX_OPENINGS = 5;
    constexpr const char *SPAWNED[4] = {"minecraft:skeleton", "minecraft:zombie", "minecraft:zombie",
                                        "minecraft:spider"};

    struct Room {
        int32_t mX;
        int32_t mY;
        int32_t mZ;
        // from the spawner to the walls
        int32_t mReachX;
        int32_t mReachZ;

        bool isWall(int32_t x, int32_t z) const {
            return x == mX - mReachX || x == mX + mReachX || z == mZ - mReachZ || z == mZ + mReachZ;
        }
    };

    bool fits(BlockManager &blocks, const Room &room) {
        int32_t openings = 0;
        for (int32_t x = room.mX - room.mReachX; x <= room.mX + room.mReachX; x++) {
            for (int32_t y = room.mY - 1; y <= room.mY + 4; y++) {
                for (int32_t z = room.mZ - room.mReachZ; z <= room.mZ + room.mReachZ; z++) {
                    if ((y == room.mY - 1 || y == room.mY + 4) && !isSolid(blocks.getBlockAt(x, y, z)))
                        return false;
                    if (y == room.mY && room.isWall(x, z) && isAir(blocks.getBlockAt(x, y, z))
                        && isAir(blocks.getBlockAt(x, y + 1, z)))
                        openings++;
                }
            }
        }
        return openings >= 1 && openings <= MAX_OPENINGS;
    }

    void build(BlockManager &blocks, const Room &room, std::mt19937 &random) {
        static const BlockState cobblestone = VanillaBlocks::COBBLESTONE().toBlockState();
        static const BlockState mossy = VanillaBlocks::MOSSY_COBBLESTONE().toBlockState();
        for (int32_t x = room.mX - room.mReachX; x <= room.mX + room.mReachX; x++) {
            for (int32_t y = room.mY + 3; y >= room.mY - 1; y--) {
                for (int32_t z = room.mZ - room.mReachZ; z <= room.mZ + room.mReachZ; z++) {
                    const bool floor = y == room.mY - 1;
                    const bool shell = floor || room.isWall(x, z);
                    if (!shell || (y >= LevelChunk::MIN_Y && !isSolid(blocks.getBlockAt(x, y - 1, z)))) {
                        blocks.setBlockStateAt(x, y, z, DecorationSupport::airState());
                        continue;
                    }
                    if (isSolid(blocks.getBlockAt(x, y, z)))
                        blocks.setBlockStateAt(x, y, z, floor && nextInt(random, 4) != 0 ? mossy : cobblestone);
                }
            }
        }
    }

    // away from the wall the chest leans on
    const char *chestDirection(BlockManager &blocks, const Room &room, int32_t x, int32_t z) {
        const int32_t offsetX = x - room.mX;
        const int32_t offsetZ = z - room.mZ;
        const auto closed = [&](int32_t atX, int32_t atZ) { return !isAir(blocks.getBlockAt(atX, room.mY, atZ)); };
        if (offsetZ > 0 && closed(x, z + 1))
            return "north";
        if (offsetZ < 0 && closed(x, z - 1))
            return "south";
        if (offsetX > 0 && closed(x + 1, z))
            return "west";
        if (offsetX < 0 && closed(x - 1, z))
            return "east";
        if (offsetZ != 0)
            return offsetZ > 0 ? "north" : "south";
        return offsetX > 0 ? "west" : offsetX < 0 ? "east" : "north";
    }

    void placeChest(BlockManager &blocks, const Room &room, std::mt19937 &random) {
        const int32_t insideX = room.mReachX - 1;
        const int32_t insideZ = room.mReachZ - 1;
        for (int32_t attempt = 0; attempt < CHEST_ATTEMPTS; attempt++) {
            const int32_t z = room.mZ + nextInt(random, 2 * insideZ + 1) - insideZ;
            const int32_t x = room.mX + nextInt(random, 2 * insideX + 1) - insideX;
            if (!isAir(blocks.getBlockAt(x, room.mY, z)))
                continue;

            int32_t walls = 0;
            for (const DecorationSupport::FaceOffset &face: DecorationSupport::HORIZONTALS)
                walls += isSolid(blocks.getBlockAt(x + face.mX, room.mY, z + face.mZ)) ? 1 : 0;
            if (walls != 1)
                continue;

            static const BlockState chest = VanillaBlocks::CHEST().toBlockState();
            blocks.setBlockStateAt(x, room.mY, z,
                                   DecorationSupport::withState(chest, "minecraft:cardinal_direction",
                                                                chestDirection(blocks, room, x, z)));
            blocks.getLevel()
                    .getBlockActors()
                    .getOrCreate<ChestBlockActor>(Vector3i(x, room.mY, z))
                    .setLootTable(LOOT_TABLE, nextInt(random));
            return;
        }
    }
}

bool MonsterRoomFeature::place(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random) {
    const int32_t reachX = nextInt(random, 2) + 3;
    const int32_t reachZ = nextInt(random, 2) + 3;
    const Room room{x, y, z, reachX, reachZ};
    if (!fits(blocks, room))
        return false;

    build(blocks, room, random);
    for (int32_t chest = 0; chest < CHEST_COUNT; chest++)
        placeChest(blocks, room, random);

    blocks.setBlockStateAt(x, y, z, VanillaBlocks::MOB_SPAWNER().toBlockState());
    blocks.getLevel()
            .getBlockActors()
            .getOrCreate<MobSpawnerBlockActor>(Vector3i(x, y, z))
            .setEntityIdentifier(SPAWNED[nextInt(random, 4)]);
    return true;
}
