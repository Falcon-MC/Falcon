#include "World/Actor/Mob/Passive/StriderActor.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

FALCON_REGISTER_ACTOR(StriderActor, StriderActor::IDENTIFIER);

namespace {
    const float LAVA_RIDE_DISTANCE = 50.0f;
}

void StriderActor::tick(ServerNetworkHandler &owner) {
    PassiveActor::tick(owner);
    _tickLavaRide(owner);
}

void StriderActor::_tickLavaRide(ServerNetworkHandler &owner) {
    ServerPlayer *rider = getPassengers().empty()
                                  ? nullptr
                                  : dynamic_cast<ServerPlayer *>(owner.getEntity(getPassengers().front()));
    Level &level = owner.getLevelFor(*this);
    if (rider == nullptr || level.getDimensionType() != DimensionType::Overworld
        || !LiquidBlocksFetch::at(level, getPosition()).lava) {
        mLavaRideStart.reset();
        return;
    }

    if (!mLavaRideStart.has_value())
        mLavaRideStart = getPosition();
    else if (VectorMath::distanceSquared(getPosition(), *mLavaRideStart) > LAVA_RIDE_DISTANCE * LAVA_RIDE_DISTANCE)
        PlayerAchievements::award(owner, *rider, AchievementId::StriderRiddenInLavaInOverworld);
}
