#include "World/Actor/Mob/Hostile/MagmaCubeActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/BlockStateHasher.h"

#include <cmath>

float MagmaCubeActor::getContactDamage() const {
    if (getSizeVariant() == LARGE_SIZE)
        return 6.0f;
    if (getSizeVariant() == MEDIUM_SIZE)
        return 4.0f;
    return 3.0f;
}

const LootTable *MagmaCubeActor::getLootTable() const {
    return getSizeVariant() > SMALL_SIZE ? AbstractSlimeActor::getLootTable() : nullptr;
}

void MagmaCubeActor::_tookOff(ServerNetworkHandler &owner) {
    AbstractSlimeActor::_tookOff(owner);
    if (getMotion().y <= 0.0f)
        return;

    // its hops also sound as the block under it
    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    const BlockState *under = level.peekBlockPtr((int32_t) std::floor(position.x),
                                                 (int32_t) std::floor(position.y) - 1,
                                                 (int32_t) std::floor(position.z));
    if (under != nullptr && under->mName != BlockNames::AIR)
        owner.playBlockSound(level, "jump", position, BlockStateHasher::hash(under->mName, under->mStates),
                             getTypeId());
}

FALCON_REGISTER_ACTOR(MagmaCubeActor, MagmaCubeActor::IDENTIFIER);
