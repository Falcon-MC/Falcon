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
#include <cstdlib>

namespace {
    const float DROP_CHANCE_BY_FORTUNE[] = {0.33f, 0.55f, 0.77f, 1.0f};
    const int32_t MAX_FORTUNE_INDEX = 3;
    const int32_t MAX_AGE = 25;
    const float NEXT_BLOCK_CHANCE = 0.826f;
}

bool NetherVinesBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:weeping_vines" || identifier == "minecraft:twisting_vines";
}

bool NetherVinesBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                std::vector<BlockDrop> &drops) const {
    const float chance = DROP_CHANCE_BY_FORTUNE[std::min(std::max(fortuneLevel, 0), MAX_FORTUNE_INDEX)];
    if (hasSilkTouch(tool) || (float) rand() / (float) RAND_MAX < chance)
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

bool NetherVinesBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &state, ServerPlayer *player, bool rapid) const {
    using namespace PlacementOrientation;
    (void) owner;
    (void) rapid;

    const bool weeping = state.mName == BlockNames::WEEPING_VINES;
    const char *const ageState = weeping ? "weeping_vines_age" : "twisting_vines_age";
    const int away = weeping ? FACE_DOWN : FACE_UP;

    Vector3i tip = position;
    Vector3i next = relativePosition(tip, away);
    while (BlockQuery::stateAt(level, next).mName == state.mName) {
        tip = next;
        next = relativePosition(tip, away);
    }

    int32_t age = BlockQuery::stateAt(level, tip).mStates.getInt(ageState, 0);
    float chance = 1.0f;
    bool grown = false;
    while (BlockQuery::isInRange(level, next) && BlockQuery::isAirAt(level, next)
           && RandomTickSystem::nextFloat() < chance) {
        age = std::min(age + 1, MAX_AGE);
        if (!BlockChangeSystem::change(level, next, DecorationSupport::withState(state, ageState, age),
                                       BlockChangeCause::Grow, true, player))
            break;
        grown = true;
        chance *= NEXT_BLOCK_CHANCE;
        next = relativePosition(next, away);
    }
    return grown;
}
