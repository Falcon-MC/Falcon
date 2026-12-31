#include "World/Level/Block/MovingBlock.h"

#include "World/Level/Block/Actor/MovingBlockActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"

FALCON_REGISTER_BLOCK(MovingBlock, 150);

bool MovingBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::MOVING_BLOCK;
}

const char *MovingBlock::getBlockActorId() const {
    return MovingBlockActor::BLOCK_ACTOR_ID;
}

bool MovingBlock::getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const {
    (void) state;
    (void) actor;

    shape = AxisAlignedBB(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    return true;
}
