#include "World/Actor/AI/Control/BodyControl.h"

#include "World/Actor/AI/Control/LookControl.h"
#include "World/Actor/AI/Control/MoveControl.h"
#include "World/Actor/Mob/MobActor.h"

#include <algorithm>
#include <cmath>

namespace {
    // squared blocks a tick, over the ground
    const float MOVING_THRESHOLD = 3.0e-7f;
    // degrees a tick
    const float MAX_TURN = 25.0f;
    // how far a standing mob's body stays from its head, and how much the head moves before the wait starts again
    const float STANDING_RANGE = 75.0f;
    const float HEAD_TURN = 15.0f;
    // the body waits, then closes in on a still head over as many ticks
    const int32_t STILL_TICKS = 10;
}

void BodyControl::tick(MobActor &mob) {
    const Vector3f rotation = mob.getRotation();
    const Vector3f &motion = mob.getMotion();
    const ActorFlags &flags = mob.getFlags();
    const float head = rotation.z;
    const float body = mob.getBodyRotation();
    const bool blocked = flags.get(ActorFlag::BodyRotationBlocked);
    const bool riding = mob.isRiding();

    float turned = body;
    bool canTurn = !riding && !blocked;
    bool standing = false;
    if (flags.get(ActorFlag::RotationAxisAligned)) {
        // even a blocked body turns until it faces an axis
        canTurn = !riding && (!blocked || std::fmod(body, 90.0f) != 0.0f);
        turned = LookControl::turnTowards(body, rotation.y, MAX_TURN);
    } else if (motion.x * motion.x + motion.z * motion.z > MOVING_THRESHOLD || flags.get(ActorFlag::Leashed)) {
        turned = LookControl::turnTowards(body, rotation.y, MAX_TURN);
    } else if (flags.get(ActorFlag::BodyRotationAlwaysFollowsHead)) {
        turned = LookControl::turnTowards(body, head, MAX_TURN);
    } else {
        standing = std::fabs(head - mStableHeadYaw) <= HEAD_TURN;
        float range = STANDING_RANGE;
        if (standing) {
            ++mStableTicks;
            if (flags.get(ActorFlag::FacingTargetToRangeAttack))
                range = 0.0f;
            else if (mStableTicks > STILL_TICKS)
                range *= std::max(0.0f, 1.0f - (float) (mStableTicks - STILL_TICKS) / (float) STILL_TICKS);
        }
        turned = LookControl::turnTowards(head, body, range);
    }

    if (!standing) {
        mStableHeadYaw = head;
        mStableTicks = 0;
    }
    if (canTurn)
        mob.setBodyRotation(turned);
}

void BodyControl::faceMove(MobActor &mob, const MoveControl &moveControl) {
    if (!moveControl.hasWanted() || mob.getFlags().get(ActorFlag::BodyRotationBlocked))
        return;

    Vector3f rotation = mob.getRotation();
    const float wanted = LookControl::yawTowards(mob.getPosition(), moveControl.getWantedPosition());
    rotation.y = LookControl::turnTowards(rotation.y, wanted, mob.getMaxTurn());
    mob.setRotation(rotation);
}
