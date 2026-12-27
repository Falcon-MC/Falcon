#include "World/Level/Block/TurtleEggBlock.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/EggHelpers.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"
#include "World/Level/LightSystem.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Core/Math/VectorMath.h"
#include "World/Level/Block/BlockNames.h"

FALCON_REGISTER_BLOCK(TurtleEggBlock, 185);

namespace {
    const char *const EGG_COUNT = "turtle_egg_count";
    const char *const EGG_COUNTS[] = {"one_egg", "two_egg", "three_egg", "four_egg"};
    const int32_t EGG_COUNT_VALUES = 4;
    const int32_t OFF_HOURS_CHANCE = 500;
    const float HATCH_WINDOW_START = 0.65f;
    const float HATCH_WINDOW_END = 0.7f;
    const float CRACK_VOLUME = 0.7f;
    const float BABY_SCALE = 0.16f;
    const char *const TURTLE = "minecraft:turtle";

    bool isSand(const std::string &identifier) {
        return identifier == "minecraft:sand" || identifier == "minecraft:red_sand"
               || identifier == "minecraft:suspicious_sand";
    }

    int32_t eggCount(const BlockState &state) {
        const std::string value = state.mStates.getString(EGG_COUNT, EGG_COUNTS[0]);
        for (int32_t index = 0; index < EGG_COUNT_VALUES; index++) {
            if (value == EGG_COUNTS[index])
                return index + 1;
        }

        return 1;
    }

    BlockState withEggs(const BlockState &state, int32_t count) {
        Tag states = state.mStates;
        states.putString(EGG_COUNT, EGG_COUNTS[count - 1]);
        return BlockState(state.mName, states);
    }

    using VectorMath::centerOf;
}

bool TurtleEggBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:turtle_egg";
}

bool TurtleEggBlock::isHatchingTime(Level &level) {
    const float angle = LightSystem::calculateCelestialAngle(level.getTime());
    return angle > HATCH_WINDOW_START && angle < HATCH_WINDOW_END;
}

void TurtleEggBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state) const {
    const BlockState below = level.getBlockState(position.x, position.y - 1, position.z);
    if (!isSand(below.mName))
        return;

    if (!isHatchingTime(level) && RandomTickSystem::nextInt(OFF_HOURS_CHANCE) != 0)
        return;

    if (EggHelpers::isFullyCracked(state)) {
        hatch(owner, level, position, state);
        return;
    }

    owner.playNamedSound(level, PlaySoundName::TURTLE_EGG_CRACK, centerOf(position), CRACK_VOLUME,
                         EggHelpers::soundPitch());
    level.setBlock(position, EggHelpers::cracked(state), true);
}

void TurtleEggBlock::breakEgg(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) {
    if (level.isSpawnProtected(position))
        return;
    owner.playNamedSound(level, PlaySoundName::TURTLE_EGG_CRACK, centerOf(position), CRACK_VOLUME,
                         EggHelpers::soundPitch());

    const int32_t count = eggCount(state);
    if (count <= 1) {
        level.setBlock(position, BlockState(BlockNames::AIR), true);
        return;
    }

    level.setBlock(position, withEggs(state, count - 1), true);
}

void TurtleEggBlock::hatch(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) {
    const int32_t turtles = eggCount(state);
    owner.playNamedSound(level, PlaySoundName::TURTLE_EGG_CRACK, centerOf(position), CRACK_VOLUME,
                         EggHelpers::soundPitch());
    level.setBlock(position, BlockState(BlockNames::AIR), true);

    for (int32_t turtle = 0; turtle < turtles; turtle++) {
        const Vector3f spawnAt((float) position.x + 0.3f + (float) turtle * 0.2f, (float) position.y,
                               (float) position.z + 0.3f);
        owner.spawnBabyActor(level, TURTLE, spawnAt, BABY_SCALE);
    }
}

bool TurtleEggBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    (void) blockFace;
    const BlockState below = level.getBlockState(position.x, position.y - 1, position.z);
    return !matches(below.mName) && below.mName != BlockNames::MAGMA && BlockSupport::canHold(below);
}

PlacementMergeResult TurtleEggBlock::mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                                    const Vector3f &clickPosition, Vector3i &position,
                                                    BlockState &state) const {
    (void) blockFace;
    (void) clickPosition;
    for (const Vector3i &at: {clickedPosition, position}) {
        const BlockState existing = level.getBlockState(at.x, at.y, at.z);
        if (!matches(existing.mName) || eggCount(existing) >= EGG_COUNT_VALUES)
            continue;
        state = withEggs(existing, eggCount(existing) + 1);
        position = at;
        return PlacementMergeResult::Merged;
    }
    return PlacementMergeResult::None;
}

BlockState TurtleEggBlock::getStateLeftByPlayer(Level &level, const ServerPlayer &player, const Vector3i &position,
                                                const ItemStack &tool) const {
    const BlockState eggs = level.getBlockState(position.x, position.y, position.z);
    const int32_t count = eggCount(eggs);
    if (player.isCreative() || count <= 1)
        return Block::getStateLeftByPlayer(level, player, position, tool);
    return withEggs(eggs, count - 1);
}
