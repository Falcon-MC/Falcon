#include "World/Level/Block/SeagrassBlock.h"

#include "Network/Handler/BlockActionHandler.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(SeagrassBlock, 329);

namespace {
    const char *const PART = "sea_grass_type";
    const char *const SHORT_PART = "default";
    const char *const TOP_PART = "double_top";
    const char *const BOTTOM_PART = "double_bot";

    bool isPart(const BlockState &state, const char *part) {
        return SeagrassBlock::matches(state.mName) && state.mStates.getString(PART, SHORT_PART) == part;
    }
}

bool SeagrassBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::SEAGRASS;
}

bool SeagrassBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    if (!level.getLiquidInfo(position.x, position.y, position.z).water)
        return false;

    const BlockState *below = level.peekBlockPtr(position.x, position.y - 1, position.z);
    if (below == nullptr)
        return true;
    if (isPart(state, TOP_PART))
        return isPart(*below, BOTTOM_PART);
    if (isPart(state, BOTTOM_PART)
        && !isPart(BlockQuery::stateAt(level, Vector3i(position.x, position.y + 1, position.z)), TOP_PART))
        return false;
    return below->mName != BlockNames::MAGMA && below->mName != BlockNames::SOUL_SAND && BlockSupport::canHold(*below);
}

bool SeagrassBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) rapid;
    const Vector3i top(position.x, position.y + 1, position.z);
    if (!isPart(state, SHORT_PART) || !BlockQuery::isInRange(level, top))
        return false;
    const BlockState water = BlockQuery::stateAt(level, top);
    if (!LiquidView(water).isWater())
        return false;

    BlockChangeSystem::StructureBlocks blocks{{position, DecorationSupport::withState(state, PART, BOTTOM_PART)},
                                              {top, DecorationSupport::withState(state, PART, TOP_PART)}};
    if (!BlockChangeSystem::allows(level, position, blocks.front().second, BlockChangeCause::Grow, nullptr, player)
        || !BlockChangeSystem::prepareStructure(level, position, blocks, player))
        return false;
    BlockChangeSystem::applyStructure(level, blocks, false);
    level.setBlockStateAtLayer(top.x, top.y, top.z, 1, water);
    BlockActionHandler::broadcastBlockUpdate(owner, level, top, water, 1);
    return true;
}
