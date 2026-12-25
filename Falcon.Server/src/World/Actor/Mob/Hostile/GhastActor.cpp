#include "World/Actor/Mob/Hostile/GhastActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <cstring>

FALCON_REGISTER_ACTOR(GhastActor, GhastActor::IDENTIFIER);

namespace {
    const char *const FIREBALL = "minecraft:fireball";
}

void GhastActor::onDamageLanding(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
    HostileActor::onDamageLanding(owner, amount, source);
    // a fireball sent back belongs to the player who struck it
    auto *player = dynamic_cast<ServerPlayer *>(source.mAttacker);
    if (player != nullptr && source.mDamager != nullptr && std::strcmp(source.mDamager->getIdentifier(), FIREBALL) == 0)
        PlayerAchievements::award(owner, *player, AchievementId::ReturnToSender);
}
