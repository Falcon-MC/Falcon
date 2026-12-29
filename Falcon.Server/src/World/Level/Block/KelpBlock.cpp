#include "World/Level/Block/KelpBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"

FALCON_REGISTER_BLOCK(KelpBlock, 315);

using namespace PlantGrowthHelpers;

namespace {
    const char *KELP_AGE = "kelp_age";

    const int32_t MAX_KELP_AGE = 25;
    const int32_t KELP_GROWTH_PERCENT = 14;
}

bool KelpBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:kelp";
}

void KelpBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &state) const {
    if (RandomTickSystem::nextInt(100) < KELP_GROWTH_PERCENT)
        grow(owner, level, position, state, nullptr);
}

bool KelpBlock::trimTip(Level &level, const Vector3i &position, const BlockState &state) const {
    return !matches(stateAt(level, above(position)).mName)
           && trimToAge(level, position, state, KELP_AGE, MAX_KELP_AGE);
}

bool KelpBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) state;
    (void) rapid;

    Vector3i top = position;
    while (isInRange(level, above(top)) && matches(stateAt(level, above(top)).mName))
        top = above(top);
    return grow(owner, level, top, stateAt(level, top), player);
}

bool KelpBlock::grow(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                     ServerPlayer *player) {
    const int32_t age = state.mStates.getInt(KELP_AGE, 0);
    const Vector3i top = above(position);
    if (age >= MAX_KELP_AGE || !isInRange(level, top) || !WaterBlock::isSource(stateAt(level, top)))
        return false;

    if (!BlockChangeSystem::change(level, top, DecorationSupport::withState(state, KELP_AGE, age + 1),
                                   BlockChangeCause::Grow, true, player))
        return false;
    level.setBlockStateAtLayer(top.x, top.y, top.z, 1, WaterBlock::source());
    BlockActionHandler::broadcastBlockUpdate(owner, level, top, WaterBlock::source(), 1);
    return true;
}

// on another kelp or a block that holds it, but not where water rises or sinks in bubbles
bool KelpBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    if (!level.getLiquidInfo(position.x, position.y, position.z).water)
        return false;

    const BlockState *support = level.peekBlockPtr(position.x, position.y - 1, position.z);
    if (support == nullptr || matches(support->mName))
        return true;
    return support->mName != BlockNames::MAGMA && support->mName != BlockNames::SOUL_SAND
           && BlockSupport::canHold(*support);
}
