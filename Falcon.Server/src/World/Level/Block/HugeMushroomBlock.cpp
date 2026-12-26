#include "World/Level/Block/HugeMushroomBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"

FALCON_REGISTER_BLOCK(HugeMushroomBlock, 490);

namespace {
    const char *const BITS = "huge_mushroom_bits";
    const int32_t CAP_ON_EVERY_FACE = 14;
    const int32_t STEM_ON_EVERY_FACE = 15;

    // two breaks in ten give mushrooms: one, or two
    const int32_t DROP_ROLLS = 10;
    const int32_t DROP_MISSES = 7;
}

bool HugeMushroomBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {BlockNames::BROWN_MUSHROOM_BLOCK, BlockNames::RED_MUSHROOM_BLOCK,
                                                   BlockNames::MUSHROOM_STEM});
}

BlockState HugeMushroomBlock::getItemState() const {
    Tag states = getStates();
    states.putInt(BITS, getIdentifier() == BlockNames::MUSHROOM_STEM ? STEM_ON_EVERY_FACE : CAP_ON_EVERY_FACE);
    return BlockState(getIdentifier(), states);
}

bool HugeMushroomBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                 std::vector<BlockDrop> &drops) const {
    (void) fortuneLevel;
    if (hasSilkTouch(tool)) {
        drops.push_back({state.mName, 1});
        return true;
    }

    const int32_t count = RandomTickSystem::nextInt(DROP_ROLLS) - DROP_MISSES;
    if (state.mName != BlockNames::MUSHROOM_STEM && count > 0)
        drops.push_back({state.mName == BlockNames::BROWN_MUSHROOM_BLOCK ? BlockNames::BROWN_MUSHROOM
                                                                         : BlockNames::RED_MUSHROOM,
                         count});
    return true;
}
