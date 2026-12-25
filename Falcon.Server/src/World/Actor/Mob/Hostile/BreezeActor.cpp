#include "World/Actor/Mob/Hostile/BreezeActor.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Level.h"

FALCON_REGISTER_ACTOR(BreezeActor, BreezeActor::IDENTIFIER);

namespace {
    const char *const LAND_SOUND = "land";
    const float SILENT_FALL = 3.0f;
}

void BreezeActor::causeFallDamage(ServerNetworkHandler &owner, float distance) {
    if (distance > SILENT_FALL)
        owner.playLevelSound(owner.getLevelFor(*this), LAND_SOUND, getPosition(), getIdentifier());
}
