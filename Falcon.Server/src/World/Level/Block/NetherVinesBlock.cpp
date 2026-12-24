#include "World/Level/Block/NetherVinesBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(NetherVinesBlock, 185);

#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"

#include <algorithm>
#include <cstdlib>

namespace {
    const float DROP_CHANCE_BY_FORTUNE[] = {0.33f, 0.55f, 0.77f, 1.0f};
    const int32_t MAX_FORTUNE_INDEX = 3;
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
