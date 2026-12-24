#include "World/Actor/Mob/Passive/ParrotActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Mob/Component/MobDance.h"

FALCON_REGISTER_ACTOR(ParrotActor, ParrotActor::IDENTIFIER);

namespace {
    // the corner of a cube two blocks around it
    const float MUSIC_RANGE = 3.4641f;
}

void ParrotActor::tick(ServerNetworkHandler &owner) {
    PassiveActor::tick(owner);
    MobDance::tick(owner, *this, MUSIC_RANGE);
}
