#include "World/Level/Block/PlantFeature.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/GrowthBlockManager.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"

#include <cstdint>

bool PlantFeature::grow(Level &level, const Vector3i &origin, ServerPlayer *player, const Placer &place) {
    GrowthBlockManager manager(level);
    std::mt19937 random(static_cast<uint32_t>(RandomTickSystem::nextInt(INT32_MAX)));
    place(manager, random);

    bool grown = false;
    BlockChangeSystem::StructureBlocks blocks;
    blocks.reserve(manager.getChanged().size());
    for (const Vector3i &at: manager.getChanged()) {
        if (at.y < level.getMinY() || at.y > level.getMaxY() || !level.isChunkResident(at.x >> 4, at.z >> 4))
            return false;
        blocks.emplace_back(at, manager.getBlockAt(at.x, at.y, at.z));
        grown = grown || blocks.back().second.mName != BlockNames::AIR;
    }
    // a feature without room leaves at most the plant it cleared
    if (!grown)
        return false;

    const BlockState at = manager.getBlockAt(origin.x, origin.y, origin.z);
    if (!BlockChangeSystem::allows(level, origin, at, BlockChangeCause::Grow, nullptr, player)
        || !BlockChangeSystem::prepareStructure(level, origin, blocks, player))
        return false;
    BlockChangeSystem::applyStructure(level, blocks, false);
    manager.applyBeeNest();
    return true;
}

bool PlantFeature::takes(float chance, const ServerPlayer *player, bool rapid) {
    return rapid || (player != nullptr && player->isCreative()) || RandomTickSystem::nextFloat() < chance;
}
