#include "World/Level/Block/StemBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(StemBlock, 250);

#include "World/Level/Block/GrowthHelpers.h"
#include "World/Level/Block/BlockPickItem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Feature/IFeature.h"
#include "World/Level/Level.h"
#include "World/Level/Block/BlockNames.h"

using namespace GrowthHelpers;

namespace {
    const char *STEM_FACING = "facing_direction";
    const int32_t STEM_FACING_DOWN = 0;
    const int32_t STEM_FACING_NORTH = 2;
    const int32_t STEM_FACING_EAST = 5;
    const int STEM_SIDES[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
}

bool StemBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:pumpkin_stem" || identifier == "minecraft:melon_stem";
}

BlockState StemBlock::getFruitState() const {
    return getIdentifier() == "minecraft:melon_stem" ? VanillaBlocks::MELON_BLOCK().toBlockState()
                                                     : VanillaBlocks::PUMPKIN().toBlockState();
}

void StemBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) const {
    CropBlock::onNeighbourChanged(owner, level, position, state);

    const BlockState current = level.getBlockState(position.x, position.y, position.z);
    if (current.mName != state.mName)
        return;

    const int32_t facing = current.mStates.getInt(STEM_FACING, STEM_FACING_DOWN);
    if (facing < STEM_FACING_NORTH || facing > STEM_FACING_EAST)
        return;

    const int32_t side = facing - STEM_FACING_NORTH;
    const BlockState fruit = level.getBlockState(position.x + STEM_SIDES[side][0], position.y,
                                                 position.z + STEM_SIDES[side][1]);
    if (fruit.mName != getFruitState().mName)
        level.setBlock(position, withState(current, STEM_FACING, STEM_FACING_DOWN), false);
}

void StemBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &state) const {
    if (RandomTickSystem::getFullLight(level, position) < MINIMUM_LIGHT_LEVEL)
        return;

    // as fast as wheat on the same soil
    if (RandomTickSystem::nextInt(getGrowthChance(level, position, state)) != 0)
        return;

    const int32_t growth = state.mStates.getInt("growth");
    if (growth < 7) {
        BlockChangeSystem::change(level, position, withState(state, "growth", growth + 1), BlockChangeCause::Grow,
                                  false);
        return;
    }

    const BlockState fruit = getFruitState();

    // only its own fruit stops it, not one that lies beside it
    if (state.mStates.getInt(STEM_FACING, STEM_FACING_DOWN) != STEM_FACING_DOWN)
        return;

    const int chosen = RandomTickSystem::nextInt(4);
    const Vector3i target(position.x + STEM_SIDES[chosen][0], position.y, position.z + STEM_SIDES[chosen][1]);

    if (level.getBlockState(target.x, target.y, target.z).mName != BlockNames::AIR)
        return;

    const BlockState below = level.getBlockState(target.x, target.y - 1, target.z);
    if (!IFeature::isSupportDirt(below) && below.mName != "minecraft:farmland")
        return;

    if (!BlockChangeSystem::change(level, target, fruit, BlockChangeCause::Grow, true))
        return;
    level.setBlock(position, withState(state, STEM_FACING, STEM_FACING_NORTH + chosen), false);
}

bool StemBlock::getDrops(const BlockState &state, const ItemStack &, int32_t, std::vector<BlockDrop> &drops) const {
    const int growth = state.mStates.getInt(getGrowthState());
    const int seeds = rollSeeds(growth, 3);
    if (seeds > 0)
        drops.push_back({BlockPickItem::identifierFor(state.mName), seeds});
    return true;
}
