#include "World/Actor/Mob/Passive/PigActor.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"

FALCON_REGISTER_ACTOR(PigActor, PigActor::IDENTIFIER);

void PigActor::onDamageLanding(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
    PassiveActor::onDamageLanding(owner, amount, source);
    if (!DamageCause::matches("fall", source))
        return;

    for (const int64_t passenger: getPassengers()) {
        if (auto *rider = dynamic_cast<ServerPlayer *>(owner.getEntity(passenger)))
            PlayerAchievements::award(owner, *rider, AchievementId::WhenPigsFly);
    }
}
