#include "World/Level/Block/FrogSpawnBlock.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(FrogSpawnBlock, 185);

namespace {
    constexpr int32_t MIN_HATCH_TICKS = 3600;
    constexpr int32_t HATCH_TICK_RANGE = 8400;
    constexpr int32_t MIN_TADPOLES = 2;
    constexpr int32_t MAX_TADPOLES = 6;
}

bool FrogSpawnBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::FROG_SPAWN;
}

bool FrogSpawnBlock::canRestAt(Level &level, const Vector3i &position) {
    if (position.y <= level.getMinY() || position.y > level.getMaxY())
        return false;
    const auto liquid = level.getLiquidInfo(position.x, position.y - 1, position.z);
    return liquid.water && liquid.source;
}

void FrogSpawnBlock::scheduleHatch(Level &level, const Vector3i &position) {
    if (!level.isUpdateScheduled(position))
        level.scheduleUpdate(position, MIN_HATCH_TICKS + RandomTickSystem::nextInt(HATCH_TICK_RANGE));
}

void FrogSpawnBlock::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                              const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    Block::onPlaced(owner, player, position, state, usedItem, blockFace);
    onNeighbourChanged(owner, owner.getLevelFor(player), position, state);
}

void FrogSpawnBlock::onNeighbourChanged(ServerNetworkHandler &, Level &level, const Vector3i &position,
                                        const BlockState &) const {
    if (!canRestAt(level, position)) {
        BlockChangeSystem::change(level, position, BlockState(), BlockChangeCause::Fade, true);
        return;
    }
    scheduleHatch(level, position);
}

void FrogSpawnBlock::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                       const BlockState &) const {
    const bool wet = canRestAt(level, position);
    if (!BlockChangeSystem::change(level, position, BlockState(), BlockChangeCause::Fade, true) || !wet)
        return;

    const Vector3f center = VectorMath::centerOf(position);
    owner.playLevelSound(level, "block.frog_spawn.hatch", center);
    const int32_t count = MIN_TADPOLES + RandomTickSystem::nextInt(MAX_TADPOLES - MIN_TADPOLES + 1);
    for (int32_t i = 0; i < count; ++i) {
        const float x = (float) position.x + RandomTickSystem::nextInt(256) / 256.0f;
        const float z = (float) position.z + RandomTickSystem::nextInt(256) / 256.0f;
        owner.spawnActor(level, "minecraft:tadpole", Vector3f(x, center.y - 1.0f, z), {}, "minecraft:entity_born");
    }
}
