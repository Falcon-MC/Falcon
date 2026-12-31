#include "World/Actor/AI/Goal/MeleeAttackGoal.h"

#include "World/Actor/AI/Goal/MobAttack.h"
#include "World/Actor/AI/Goal/MeleeBoxAttackGoal.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace {
    // degrees a tick, the default x_max_rotation and y_max_head_rotation
    const float LOOK_RATE = 30.0f;
    // the game's min_path_time and max_path_time defaults, 0.2 and 0.55 seconds
    const int32_t MIN_REPATH_TICKS = 4;
    const int32_t MAX_REPATH_TICKS = 11;
    const float MIN_REACH_WIDTH = 0.5f;
    // from peaceful to hard
    const float FIRE_CHANCES[] = {0.0f, 0.42f, 1.14f, 1.92f};

    float randomFraction() {
        static std::mt19937 generator(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(generator);
    }

    // a rider reaches from its mount's sides, up to a horse's width
    const float MAX_MOUNT_REACH_WIDTH = 1.39f;
    const float MOUNT_REACH_MARGIN = 0.1f;

    float widthOf(const Actor &actor) {
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(actor);
        return box.mMaxX - box.mMinX;
    }
}

MeleeAttackGoal::MeleeAttackGoal(float speed, float maxRange, int32_t coolDown, float attackRangeSquared)
        : mCoolDown(coolDown), mAttackRangeSquared(attackRangeSquared), mSpeed(speed),
          mMaxRangeSquared(maxRange * maxRange) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool MeleeAttackGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    return target != nullptr && mob.distanceSquaredTo(*target) <= mMaxRangeSquared;
}

bool MeleeAttackGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const bool gaveUp = mOptions.mRandomStopInterval > 0
                        && MobActor::randomRange(0, mOptions.mRandomStopInterval - 1) == 0;
    if ((mOptions.mAttackOnce && mHasHit) || gaveUp) {
        mob.clearTarget();
        return false;
    }
    return canUse(owner, mob);
}

float MeleeAttackGoal::reachSquared(ServerNetworkHandler &owner, const MobActor &mob, const Actor &target,
                                    float multiplier) {
    const float width = std::max(MIN_REACH_WIDTH, widthOf(mob));
    float from = width;
    const Actor *mount = mob.getVehicleId() == 0 ? nullptr : owner.getActor(mob.getVehicleId());
    if (mount != nullptr)
        from = std::max(std::min(widthOf(*mount), MAX_MOUNT_REACH_WIDTH), width) + MOUNT_REACH_MARGIN;
    const float reach = multiplier * width - width + from;
    // the game adds the target's width to a squared reach, unsquared
    return reach * reach + widthOf(target);
}

void MeleeAttackGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mTicksSinceAttack = 0;
    mTicksUntilRepath = 0;
    mHasHit = false;
    mHasLastTarget = false;
}

void MeleeAttackGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
}

void MeleeAttackGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    mTicksSinceAttack++;

    Actor *target = mob.getTarget(owner);
    if (target == nullptr)
        return;

    const Vector3f targetPosition = target->getPosition();
    const int32_t blockX = (int32_t) std::floor(targetPosition.x);
    const int32_t blockY = (int32_t) std::floor(targetPosition.y);
    const int32_t blockZ = (int32_t) std::floor(targetPosition.z);
    // the game also repaths on a timer: a mob knocked back once its path ran out, by a shield say, walks back to
    // a target still on the same block
    const bool moved = !mHasLastTarget || blockX != mLastTargetX || blockY != mLastTargetY || blockZ != mLastTargetZ;
    if (mTicksUntilRepath > 0)
        mTicksUntilRepath--;
    if (moved || (mTicksUntilRepath == 0 && mob.getNavigation().isDone())) {
        mob.getNavigation().moveTo(*target, mSpeed);
        mTicksUntilRepath = MobActor::randomRange(MIN_REPATH_TICKS, MAX_REPATH_TICKS);
        mLastTargetX = blockX;
        mLastTargetY = blockY;
        mLastTargetZ = blockZ;
        mHasLastTarget = true;
    }

    mob.getLookControl().setLookAt(*target, LOOK_RATE, LOOK_RATE);
    _tryAttack(owner, mob, *target);
}

void MeleeAttackGoal::_tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) {
    if (mTicksSinceAttack > mCoolDown
        && mob.distanceSquaredTo(target) <= reachSquared(owner, mob, target, mOptions.mReachMultiplier)
        && mob.canSee(owner, target) && MeleeBoxAttackGoal::angleTo(mob, target) < mOptions.mFieldOfView)
        _attack(owner, mob, target);
}

void MeleeAttackGoal::_attack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) {
    const float damage = MobAttack::damageOf(owner, mob, target);
    if (damage <= 0.0f)
        return;

    // the swing and the wait come whether or not the hit lands
    mTicksSinceAttack = 0;
    owner.broadcastActorEvent(mob, EntityEventType::ArmSwing);
    if (!MobAttack::hit(owner, mob, target, damage))
        return;

    mHasHit = true;
    _spreadFire(owner, mob, target);
    // the events can end this goal, and its options with it
    const std::shared_ptr<json::Value> onAttack = mOptions.mOnAttack;
    const std::shared_ptr<json::Value> onKill = target.isAlive() ? nullptr : mOptions.mOnKill;
    EntityEvents::fireTrigger(owner, mob, onAttack.get(), &target);
    EntityEvents::fireTrigger(owner, mob, onKill.get(), &target);
}

void MeleeAttackGoal::_spreadFire(ServerNetworkHandler &owner, const MobActor &mob, Actor &target) const {
    if (!mOptions.mSpreadsFire || !mob.isOnFire() || !target.isAlive()
        || !mob.getEquipment().getSlot(MobEquipment::MAINHAND).isAir())
        return;

    const float chance = FIRE_CHANCES[(size_t) owner.getProperties().getDifficulty()];
    if (chance <= randomFraction())
        return;

    // the whole part of the chance: an easy mob lights nothing
    target.burnFor(2 * (int) chance);
    if (auto *player = dynamic_cast<ServerPlayer *>(&target))
        owner._sendEntityData(*player);
    else if (auto *actor = dynamic_cast<ServerActor *>(&target))
        owner.syncActorFlags(*actor);
}
