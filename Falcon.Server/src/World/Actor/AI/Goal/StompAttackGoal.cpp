#include "World/Actor/AI/Goal/StompAttackGoal.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"

StompAttackGoal::StompAttackGoal(float speed, float maxRange, int32_t coolDown, float stompMultiplier,
                                 float noDamageMultiplier)
        : MeleeAttackGoal(speed, maxRange, coolDown, 0.0f), mStompMultiplier(stompMultiplier),
          mNoDamageMultiplier(noDamageMultiplier) {}

void StompAttackGoal::_tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) {
    if (mTicksSinceAttack <= mCoolDown)
        return;

    // the game adds the target's width to a squared reach, and widens that sum for the stomp in the air
    const AxisAlignedBB own = ActorPushSystem::boundingBoxOf(mob);
    const AxisAlignedBB other = ActorPushSystem::boundingBoxOf(target);
    const float reach = (own.mMaxX - own.mMinX) * mStompMultiplier;
    const float reachSquared = reach * reach + other.mMaxX - other.mMinX;
    const float distance = mob.distanceSquaredTo(target);
    if (distance <= reachSquared && mob.canSee(owner, target)) {
        _attack(owner, mob, target);
        return;
    }

    if (distance > reachSquared * mNoDamageMultiplier)
        return;

    owner.broadcastActorEvent(mob, EntityEventType::ArmSwing);
    mTicksSinceAttack = 0;
}
