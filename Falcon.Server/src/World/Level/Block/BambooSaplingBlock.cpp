#include "World/Level/Block/BambooSaplingBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BambooBlock.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(BambooSaplingBlock, 313);

using namespace PlantGrowthHelpers;

bool BambooSaplingBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:bamboo_sapling";
}

std::string BambooSaplingBlock::getResourceItem(const BlockState &state) const {
    (void) state;
    return "minecraft:bamboo";
}

void BambooSaplingBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &state) const {
    (void) owner;

    const Vector3i top = above(position);
    if (state.mStates.getBool(AGE_BIT, false) || !isInRange(level, top) || !isAirAt(level, top))
        return;

    if (RandomTickSystem::getFullLight(level, top) < BAMBOO_MIN_LIGHT || RandomTickSystem::nextInt(3) != 0)
        return;

    grow(level, position, nullptr);
}

bool BambooSaplingBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                        const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    (void) rapid;
    return grow(level, position, player);
}

bool BambooSaplingBlock::grow(Level &level, const Vector3i &position, ServerPlayer *player) {
    const Vector3i top = above(position);
    if (!isInRange(level, top) || !isAirAt(level, top))
        return false;

    const BlockState grown = DecorationSupport::withState(VanillaBlocks::BAMBOO().toBlockState(), LEAF_SIZE,
                                                            "small_leaves");
    if (!BlockChangeSystem::allows(level, top, grown, BlockChangeCause::Grow, nullptr, player))
        return false;
    BlockChangeSystem::StructureBlocks blocks{{top, grown}};
    if (!BlockChangeSystem::prepareStructure(level, position, blocks, player))
        return false;
    BlockChangeSystem::applyStructure(level, blocks, true);
    return true;
}

void BambooSaplingBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                            const BlockState &state) const {
    PlantBlock::onNeighbourChanged(owner, level, position, state);

    const BlockState top = stateAt(level, above(position));
    if (!BambooBlock::matches(top.mName) || !matches(stateAt(level, position).mName))
        return;

    const std::string thickness = top.mStates.getString(STALK_THICKNESS, "thin");
    level.setBlock(
            position,
            DecorationSupport::withState(VanillaBlocks::BAMBOO().toBlockState(), STALK_THICKNESS, thickness.c_str()),
            true);
}
