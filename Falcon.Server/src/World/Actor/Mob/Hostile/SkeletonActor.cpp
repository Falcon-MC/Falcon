#include "World/Actor/Mob/Hostile/SkeletonActor.h"

#include "Core/Math/VectorMath.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <cstring>

FALCON_REGISTER_ACTOR(SkeletonActor, SkeletonActor::IDENTIFIER);

namespace {
    const char *const ARROW = "minecraft:arrow";
    const float DUEL_DISTANCE = 50.0f;
}

void SkeletonActor::kill(ServerNetworkHandler &owner, ServerPlayer *source, int32_t lootingLevel) {
    const ActorDamageSource *fatal = isDead() ? nullptr : getFatalSource();
    auto *shooter = fatal == nullptr || !fatal->mProjectile ? nullptr : dynamic_cast<ServerPlayer *>(fatal->mAttacker);
    if (shooter != nullptr && fatal->mDamager != nullptr
        && std::strcmp(fatal->mDamager->getIdentifier(), ARROW) == 0) {
        // the game measures from the eyes of a player
        Vector3f eyes = shooter->getPosition();
        eyes.y += MovementPhysics::PLAYER_EYE_HEIGHT;
        if (VectorMath::distanceSquared(getPosition(), eyes) >= DUEL_DISTANCE * DUEL_DISTANCE)
            PlayerAchievements::award(owner, *shooter, AchievementId::SniperDuel);
    }
    HostileActor::kill(owner, source, lootingLevel);
}
