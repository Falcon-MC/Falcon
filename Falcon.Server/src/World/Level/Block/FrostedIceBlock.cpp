#include "World/Level/Block/FrostedIceBlock.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/BlockStateHasher.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <cstdlib>

FALCON_REGISTER_BLOCK(FrostedIceBlock, 135);

namespace {
    const int MAX_AGE = 3;
    // the ice melts in light above 11 minus its age
    const int MELT_LIGHT_LEVEL = 11;
    const int MIN_MELT_DELAY = 20;
    const int MAX_MELT_DELAY = 40;
    // with this many frosted neighbours or more, the ice melts 1 time in 3
    const int CROWDED_NEIGHBOURS = 2;
    const int32_t LEVEL_EVENT_PARTICLES_DESTROY_BLOCK_NO_SOUND = 2021;
    const char *AGE = "age";

    // up, down, north, south, west, east: the order the game melts the neighbours in
    const Vector3i NEIGHBOUR_OFFSETS[] = {Vector3i(0, 1, 0),  Vector3i(0, -1, 0), Vector3i(0, 0, -1),
                                          Vector3i(0, 0, 1),  Vector3i(-1, 0, 0), Vector3i(1, 0, 0)};

    Vector3i offset(const Vector3i &position, const Vector3i &delta) {
        return Vector3i(position.x + delta.x, position.y + delta.y, position.z + delta.z);
    }

    // the game melts frosted ice into flowing water, not still water
    BlockState meltWater() {
        Tag states = Tag::ofCompound();
        states.putInt("liquid_depth", 0);
        return BlockState("minecraft:flowing_water", states);
    }
}

bool FrostedIceBlock::matches(const std::string &identifier) {
    return identifier == IDENTIFIER;
}

int32_t FrostedIceBlock::nextMeltDelay() {
    return MIN_MELT_DELAY + std::rand() % (MAX_MELT_DELAY - MIN_MELT_DELAY);
}

// the ice has no random tick and ignores its neighbours: this tick is all of its melting
void FrostedIceBlock::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                        const BlockState &state) const {
    if (shouldMelt(level, position, state))
        slightlyMelt(owner, level, position, state, true);

    if (matches(level.getBlockState(position.x, position.y, position.z).mName))
        level.scheduleUpdate(position, nextMeltDelay());
}

void FrostedIceBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &state) const {
    (void) owner;
    (void) state;
    level.scheduleUpdate(position, nextMeltDelay());
}

int FrostedIceBlock::countFrostedNeighbours(Level &level, const Vector3i &position) {
    int neighbours = 0;

    for (const Vector3i &delta: NEIGHBOUR_OFFSETS) {
        const Vector3i side = offset(position, delta);
        if (matches(level.getBlockState(side.x, side.y, side.z).mName) && ++neighbours >= CROWDED_NEIGHBOURS)
            return neighbours;
    }

    return neighbours;
}

bool FrostedIceBlock::shouldMelt(Level &level, const Vector3i &position, const BlockState &state) {
    if (!state.mStates.contains(AGE))
        return false;

    if (std::rand() % 3 != 0 && countFrostedNeighbours(level, position) >= CROWDED_NEIGHBOURS)
        return false;

    return RandomTickSystem::getFullLight(level, position) > MELT_LIGHT_LEVEL - state.mStates.getInt(AGE, 0);
}

void FrostedIceBlock::slightlyMelt(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state, bool source) {
    const int age = state.mStates.getInt(AGE, 0);
    const Vector3f center = VectorMath::centerOf(position);
    if (age < MAX_AGE) {
        Tag states = state.mStates;
        states.putInt(AGE, age + 1);
        const BlockState cracked(IDENTIFIER, states);
        level.setBlock(position, cracked, true);
        level.postGameEvent(GameEvents::BLOCK_CHANGE, center, nullptr, &cracked);
        return;
    }

    const BlockState melted = state;
    level.setBlock(position, meltWater(), true);
    level.postGameEvent(GameEvents::BLOCK_DESTROY, center, nullptr, &melted);
    if (!source)
        return;

    for (const Vector3i &delta: NEIGHBOUR_OFFSETS) {
        const Vector3i side = offset(position, delta);
        const BlockState neighbour = level.getBlockState(side.x, side.y, side.z);
        if (!matches(neighbour.mName))
            continue;

        const int neighbourAge = neighbour.mStates.getInt(AGE, 0);
        slightlyMelt(owner, level, side, neighbour, false);
        // the game puffs the block's particles, silently, over a neighbour that melted or first cracked
        if (neighbourAge == 0 || !matches(level.getBlockState(side.x, side.y, side.z).mName)) {
            Tag states = neighbour.mStates;
            states.putInt(AGE, 0);
            owner.broadcastLevelEvent(level, LEVEL_EVENT_PARTICLES_DESTROY_BLOCK_NO_SOUND, VectorMath::centerOf(side),
                                      (int32_t) BlockStateHasher::hash(IDENTIFIER, states));
        }
    }
}
