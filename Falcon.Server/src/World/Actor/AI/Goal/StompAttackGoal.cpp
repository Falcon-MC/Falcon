#include "World/Actor/AI/Goal/StompAttackGoal.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>

StompAttackGoal::StompAttackGoal(float speed, float maxRange, int32_t coolDown, float stompMultiplier,
                                 float noDamageMultiplier, bool trackTarget)
        : MeleeAttackGoal(speed, maxRange, coolDown, 0.0f), mStompMultiplier(stompMultiplier),
          mNoDamageMultiplier(noDamageMultiplier), mTrackTarget(trackTarget) {}

void StompAttackGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    MeleeAttackGoal::start(owner, mob);
    mLastSeen.reset();
}

void StompAttackGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mob.setRearingFlag(owner, false);
    MeleeAttackGoal::stop(owner, mob);
}

void StompAttackGoal::_tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) {
    // the stomp aims at the place the target was last seen; only a mob that does not track its target needs sight
    if (mTrackTarget || mob.canSee(owner, target))
        mLastSeen = target.getPosition();
    if (!mLastSeen.has_value())
        return;

    const Vector3f position = mob.getPosition();
    const float dx = position.x - mLastSeen->x;
    const float dy = position.y - mLastSeen->y;
    const float dz = position.z - mLastSeen->z;
    const float distance = dx * dx + dy * dy + dz * dz;

    // the target's width is added to a squared reach, and that sum is widened for standing up
    const AxisAlignedBB own = ActorPushSystem::boundingBoxOf(mob);
    const AxisAlignedBB other = ActorPushSystem::boundingBoxOf(target);
    const float reach = (own.mMaxX - own.mMinX) * mStompMultiplier;
    const float reachSquared = reach * reach + other.mMaxX - other.mMinX;
    const bool standing = mob.getFlags().get(ActorFlag::Rearing);
    int32_t remaining = std::max(0, mCoolDown - mTicksSinceAttack);

    // it only comes down on its target from standing
    if (distance <= reachSquared && remaining == 0 && standing) {
        mTicksSinceAttack = 0;
        mob.setRearingFlag(owner, false);
        _attack(owner, mob, target);
        return;
    }

    if (distance > reachSquared * mNoDamageMultiplier) {
        if (standing) {
            mTicksSinceAttack = 0;
            mob.setRearingFlag(owner, false);
        }
        return;
    }

    if (remaining == 0) {
        mTicksSinceAttack = 0;
        remaining = mCoolDown;
        mob.setRearingFlag(owner, false);
    }
    // down for the first half of the wait, up for the second
    if (remaining <= mCoolDown / 2)
        mob.setRearingFlag(owner, true);
}
