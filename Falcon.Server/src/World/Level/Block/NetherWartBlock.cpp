#include "World/Level/Block/NetherWartBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

#include "World/Level/Block/GrowthHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"

FALCON_REGISTER_BLOCK(NetherWartBlock, 260);

namespace {
    const char *const AGE = "age";
    const int32_t MAX_AGE = 3;
    const int32_t GROWTH_CHANCE = 10;
}

bool NetherWartBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:nether_wart";
}

void NetherWartBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) const {
    (void) owner;
    const int32_t age = state.mStates.getInt(AGE, 0);
    if (age < MAX_AGE && RandomTickSystem::nextInt(GROWTH_CHANCE) == 0)
        BlockChangeSystem::change(level, position, GrowthHelpers::withState(state, AGE, age + 1),
                                  BlockChangeCause::Grow, false);
}

bool NetherWartBlock::getDrops(const BlockState &state, const ItemStack &, int32_t fortune,
                               std::vector<BlockDrop> &drops) const {
    int count = 1;
    if (state.mStates.getInt(AGE) == MAX_AGE)
        count = 2 + RandomTickSystem::nextInt(3) + RandomTickSystem::nextInt(fortune + 1);
    drops.push_back({state.mName, count});
    return true;
}
