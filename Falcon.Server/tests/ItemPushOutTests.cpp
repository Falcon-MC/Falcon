#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    BlockState block(const char *name) {
        const Block *value = VanillaBlocks::fromIdentifier(name);
        require(value != nullptr, std::string("no block ") + name);
        return value->toBlockState();
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Item push out", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();

        Arena() {
            mLevel.dropChunk(0, 0);
            mLevel.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        }

        // the 3 by 3 by 3 blocks around 8, 100, 8
        void fill(const char *name) {
            const BlockState state = block(name);
            for (int32_t x = 7; x <= 9; ++x) {
                for (int32_t y = 99; y <= 101; ++y) {
                    for (int32_t z = 7; z <= 9; ++z)
                        mLevel.setBlockState(x, y, z, state);
                }
            }
        }

        ItemActor &drop(const Vector3f &position) {
            ItemActor *item = mOwner.dropItem(mLevel, position, mOwner.createItemStack("minecraft:diamond", 1),
                                              Vector3f(), 40);
            require(item != nullptr, "the item did not drop");
            ItemActorHandler::tickItemActors(mOwner);
            return *item;
        }
    };

    void waterLift() {
        Arena arena;
        arena.mLevel.setBlockState(8, 98, 8, block(BlockNames::STONE));
        ItemActor &item = arena.drop(Vector3f(8.5f, 99.0f, 8.5f));
        require(item.isOnGround(), "the dry item did not settle");
        arena.fill(BlockNames::WATER);
        for (int tick = 0; tick < 200; ++tick)
            ItemActorHandler::tickItemActors(arena.mOwner);
        require(!item.isOnGround() && item.getPosition().y > 101.0f && item.getPosition().y < 102.2f,
                "a submerged item did not rise to the surface");
        arena.fill(BlockNames::AIR);
        for (int tick = 0; tick < 24; ++tick)
            ItemActorHandler::tickItemActors(arena.mOwner);
        require(item.isOnGround() && item.getPosition().y == 99.0f, "a drained item kept floating");
    }

    // toward the open side nearest to the item's middle
    void nearestOpenSide() {
        Arena arena;
        arena.fill(BlockNames::STONE);
        arena.mLevel.setBlockState(7, 100, 8, block(BlockNames::AIR));
        arena.mLevel.setBlockState(8, 100, 9, block(BlockNames::AIR));

        // 0.2 from the open west side, 0.5 from the open south one
        const ItemActor &item = arena.drop(Vector3f(8.2f, 100.3f, 8.5f));
        require(item.getMotion().x < -0.09f && item.getMotion().x > -0.3f, "the item was not pushed west");
        require(item.getMotion().z == 0.0f, "the item was pushed south too");
        require(item.getPosition().x <= 8.1f, "the pushed item did not move west through the stone");
    }

    // with every side closed the item goes up
    void upWhenClosed() {
        Arena arena;
        arena.fill(BlockNames::STONE);
        const ItemActor &item = arena.drop(Vector3f(8.5f, 100.3f, 8.5f));
        require(item.getMotion().y > 0.09f, "a walled in item was not pushed up");
        require(item.getMotion().x == 0.0f && item.getMotion().z == 0.0f, "a walled in item went sideways");
    }

    // a block mined out of a vein: what drops in the hole stays in it, under the ceiling and between the walls
    void staysInTheHole() {
        Arena arena;
        arena.fill(BlockNames::STONE);
        const Vector3i hole(8, 100, 8);
        arena.mLevel.setBlockState(hole.x, hole.y, hole.z, block(BlockNames::AIR));
        for (int drop = 0; drop < 60; ++drop) {
            const Vector3f from = drop == 0 ? Vector3f(8.5f, 100.5f, 8.5f) : ItemActorHandler::randomPopPosition(hole);
            require(from.x > 8.0f && from.x < 9.0f && from.z > 8.0f && from.z < 9.0f && from.y >= 100.0f
                            && from.y + 0.25f <= 101.0f,
                    "a drop starts outside its block");
            ItemActor *item = arena.mOwner.dropItem(arena.mLevel, from,
                                                    arena.mOwner.createItemStack("minecraft:diamond", 1),
                                                    ItemActorHandler::randomDropMotion(), 1000);
            require(item != nullptr, "the item did not drop");
            for (int tick = 0; tick < 24; ++tick) {
                ItemActorHandler::tickItemActors(arena.mOwner);
                const Vector3f &at = item->getPosition();
                require(at.x > 8.0f && at.x < 9.0f && at.z > 8.0f && at.z < 9.0f && at.y >= 100.0f
                                && at.y + 0.25f <= 101.001f,
                        "a drop left the hole through a block");
            }
            require(item->isOnGround(), "a drop never settled in the hole");
            item->setRemoved(true);
            ItemActorHandler::tickItemActors(arena.mOwner);
        }
    }

    // frosted ice and brittle ice are not solid, yet push items out; plain ice does not
    void iceBlocks() {
        for (const char *name: {"minecraft:frosted_ice", BlockNames::BRITTLE_ICE}) {
            Arena arena;
            arena.mLevel.setBlockState(8, 100, 8, block(name));
            // 0.1 from the south side, the nearest
            const ItemActor &item = arena.drop(Vector3f(8.5f, 100.3f, 8.9f));
            require(item.getMotion().z > 0.09f, std::string("an item in ") + name + " was not pushed south");
        }

        Arena arena;
        arena.mLevel.setBlockState(8, 100, 8, block(BlockNames::ICE));
        const ItemActor &item = arena.drop(Vector3f(8.5f, 100.3f, 8.9f));
        require(item.getMotion().x == 0.0f && item.getMotion().z == 0.0f, "plain ice pushed an item out");
    }
}

int main() {
    try {
        waterLift();
        nearestOpenSide();
        upWhenClosed();
        staysInTheHole();
        iceBlocks();
        std::cout << "item push out checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
