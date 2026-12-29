#include "World/Level/Block/NetherVinesBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(NetherVinesBlock, 185);

#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"

#include <algorithm>

namespace {
    const float DROP_CHANCE_BY_FORTUNE[] = {0.33f, 0.55f, 0.77f, 1.0f};
    const int32_t MAX_FORTUNE_INDEX = 3;
    const int32_t MAX_AGE = 25;
    const float NEXT_BLOCK_CHANCE = 0.826f;
    const int32_t NATURAL_GROWTH_CHANCE = 10;

    const char *ageState(const BlockState &state) {
        return state.mName == BlockNames::WEEPING_VINES ? "weeping_vines_age" : "twisting_vines_age";
    }

    int growthDirection(const BlockState &state) {
        return state.mName == BlockNames::WEEPING_VINES ? PlacementOrientation::FACE_DOWN
                                                        : PlacementOrientation::FACE_UP;
    }
}

bool NetherVinesBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:weeping_vines" || identifier == "minecraft:twisting_vines";
}

bool NetherVinesBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                std::vector<BlockDrop> &drops) const {
    const float chance = DROP_CHANCE_BY_FORTUNE[std::min(std::max(fortuneLevel, 0), MAX_FORTUNE_INDEX)];
    if (isShears(tool) || hasSilkTouch(tool) || RandomTickSystem::nextFloat() < chance)
        drops.push_back({state.mName, 1});
    return true;
}

// weeping vines hang, twisting vines stand
bool NetherVinesBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;

    const int side = state.mName == BlockNames::WEEPING_VINES ? FACE_UP : FACE_DOWN;
    return BlockQuery::stateAt(level, relativePosition(position, side)).mName == state.mName
           || BlockSupport::isHeldFrom(level, position, side);
}

void NetherVinesBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state) const {
    (void) owner;
    const char *const key = ageState(state);
    const int32_t age = state.mStates.getInt(key, 0);
    const Vector3i next = PlacementOrientation::relativePosition(position, growthDirection(state));
    if (age >= MAX_AGE || !BlockQuery::isInRange(level, next) || !BlockQuery::isAirAt(level, next)
        || RandomTickSystem::nextInt(NATURAL_GROWTH_CHANCE) != 0)
        return;

    BlockChangeSystem::change(level, next, DecorationSupport::withState(state, key, age + 1), BlockChangeCause::Grow,
                              true);
}

bool NetherVinesBlock::trimTip(Level &level, const Vector3i &position, const BlockState &state) const {
    const Vector3i next = PlacementOrientation::relativePosition(position, growthDirection(state));
    return BlockQuery::stateAt(level, next).mName != state.mName
           && trimToAge(level, position, state, ageState(state), MAX_AGE);
}

bool NetherVinesBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &state, ServerPlayer *player, bool rapid) const {
    using namespace PlacementOrientation;
    (void) owner;
    (void) rapid;

    const char *const key = ageState(state);
    const int away = growthDirection(state);

    Vector3i tip = position;
    Vector3i next = relativePosition(tip, away);
    while (BlockQuery::stateAt(level, next).mName == state.mName) {
        tip = next;
        next = relativePosition(tip, away);
    }

    int32_t age = BlockQuery::stateAt(level, tip).mStates.getInt(key, 0);
    float chance = 1.0f;
    bool grown = false;
    while (BlockQuery::isInRange(level, next) && BlockQuery::isAirAt(level, next)
           && RandomTickSystem::nextFloat() < chance) {
        age = std::min(age + 1, MAX_AGE);
        if (!BlockChangeSystem::change(level, next, DecorationSupport::withState(state, key, age),
                                       BlockChangeCause::Grow, true, player))
            break;
        grown = true;
        chance *= NEXT_BLOCK_CHANCE;
        next = relativePosition(next, away);
    }
    return grown;
}
