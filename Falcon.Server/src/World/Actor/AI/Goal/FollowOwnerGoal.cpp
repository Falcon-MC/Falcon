#include "World/Actor/AI/Goal/FollowOwnerGoal.h"

#include "Core/Math/VectorMath.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/AllayActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"

namespace {
    const int32_t REPATH_INTERVAL = 10;
}

FollowOwnerGoal::FollowOwnerGoal(float speed, float startDistance, float stopDistance, Destination destination)
        : mSpeed(speed), mStartDistance(startDistance), mStopDistance(stopDistance), mDestination(destination) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool FollowOwnerGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.isSitting())
        return false;

    const auto target = _target(owner, mob);
    return target.has_value() && VectorMath::distanceSquared(mob.getPosition(), *target) > mStartDistance * mStartDistance;
}

bool FollowOwnerGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.isSitting())
        return false;

    const auto target = _target(owner, mob);
    return target.has_value() && VectorMath::distanceSquared(mob.getPosition(), *target) > mStopDistance * mStopDistance;
}

std::optional<Vector3f> FollowOwnerGoal::_target(ServerNetworkHandler &owner, MobActor &mob) const {
    if (mDestination != Destination::Owner) {
        auto *allay = dynamic_cast<AllayActor *>(&mob);
        const auto note = allay == nullptr ? std::nullopt : allay->getFavoriteNoteBlock(owner);
        if (mDestination == Destination::NoteBlock) {
            if (!note.has_value())
                return std::nullopt;
            return Vector3f((float) note->x + 0.5f, (float) note->y + 1.0f, (float) note->z + 0.5f);
        }
        if (note.has_value())
            return std::nullopt;
    }
    const ServerPlayer *player = mob.getOwner(owner);
    return player == nullptr ? std::nullopt : std::optional<Vector3f>(player->getPosition());
}

void FollowOwnerGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mTicksUntilRepath = 0;
}

void FollowOwnerGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
}

void FollowOwnerGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto target = _target(owner, mob);
    if (!target.has_value())
        return;

    const ServerPlayer *player = mDestination == Destination::NoteBlock ? nullptr : mob.getOwner(owner);
    if (player != nullptr)
        mob.getLookControl().setLookAt(*player);
    else
        mob.getLookControl().setLookAt(*target);
    if (--mTicksUntilRepath > 0)
        return;

    mTicksUntilRepath = REPATH_INTERVAL;
    if (player != nullptr)
        mob.getNavigation().moveTo(*player, mSpeed);
    else
        mob.getNavigation().moveTo(*target, mSpeed);
}
