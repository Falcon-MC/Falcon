#include "World/Actor/AI/Goal/AvoidMobTypeGoal.h"

#include "World/Actor/AI/Goal/RandomGroundPosition.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Core/Math/VectorMath.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <utility>

namespace {
    const float STRAIGHT_FLEE_DISTANCE = 7.0f;
    const float DEFAULT_GROUP_RADIUS = 16.0f;
    // from the centre of a cube to its corner, a side counting for one
    const float BOX_CORNER = 1.7320508f;
    // the bodies count from their sides: the widest and tallest mobs still touch the box from this far
    const float MAX_BODY_REACH = 8.0f;

    std::mt19937 &avoidMobRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    using VectorMath::distanceSquared;

    bool isAvoidablePlayer(const ServerPlayer &player) {
        const int32_t gameType = player.getGameType();
        return player.isSpawned() && !player.isDead() && gameType != (int32_t) GameType::Creative
               && gameType != (int32_t) GameType::Spectator;
    }
}

AvoidMobTypeGoal::AvoidMobTypeGoal(std::vector<Entry> entries, Options options)
        : mEntries(std::move(entries)), mOptions(std::move(options)) {
    mOptions.mMinSoundInterval = std::max(1, mOptions.mMinSoundInterval);
    mOptions.mMaxSoundInterval = std::max(mOptions.mMinSoundInterval, mOptions.mMaxSoundInterval);
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

int32_t AvoidMobTypeGoal::_nextSound() const {
    return std::uniform_int_distribution<int32_t>(mOptions.mMinSoundInterval,
                                                  mOptions.mMaxSoundInterval)(avoidMobRandom());
}

bool AvoidMobTypeGoal::_isOutnumbered(ServerNetworkHandler &owner, MobActor &mob, const Entry &entry) const {
    int32_t threats = 0;
    owner.forEachActorNear(mob.getPosition(), entry.mMaxDistance, [&](const Actor &candidate) {
        if (&candidate == &mob || !candidate.isAlive() || !candidate.sharesLevelWith(mob)
            || mob.distanceSquaredTo(candidate) > entry.mMaxDistance * entry.mMaxDistance)
            return;
        if (entry.mFilters == nullptr || EntityFilter::test(*entry.mFilters, owner, mob, &candidate))
            ++threats;
    });

    const json::Value *groupSize = mob.getComponent("minecraft:group_size");
    const json::Value *radiusValue = groupSize == nullptr ? nullptr : groupSize->get("radius");
    const float radius = radiusValue == nullptr ? DEFAULT_GROUP_RADIUS
                                                : (float) radiusValue->number(DEFAULT_GROUP_RADIUS);
    const json::Value *groupFilters = groupSize == nullptr ? nullptr : groupSize->get("filters");

    int32_t allies = 0;
    owner.forEachActorNear(mob.getPosition(), radius, [&](const ServerActor &actor) {
        const MobActor *ally = dynamic_cast<const MobActor *>(&actor);
        if (ally == nullptr || !ally->isAlive() || !ally->sharesLevelWith(mob)
            || mob.distanceSquaredTo(*ally) > radius * radius)
            return;
        if (groupFilters == nullptr || EntityFilter::test(*groupFilters, owner, *ally))
            ++allies;
    });
    return threats > allies;
}

const Actor *AvoidMobTypeGoal::_findThreat(ServerNetworkHandler &owner, MobActor &mob, float reach,
                                           const Entry *&entry) const {
    const Actor *nearest = nullptr;
    float nearestDistance = 0.0f;

    // the game looks in a box around the mob, as wide as the goal says: the max_dist of each entry is not read
    const AxisAlignedBB area = ActorPushSystem::boundingBoxOf(mob).expand(reach, reach, reach);
    const auto consider = [&](const Actor &candidate) {
        if (&candidate == &mob || !candidate.isAlive() || !candidate.sharesLevelWith(mob)
            || !area.intersectsWith(ActorPushSystem::boundingBoxOf(candidate), 0.0f))
            return;

        const float distance = mob.distanceSquaredTo(candidate);
        for (const Entry &option: mEntries) {
            if (option.mFilters != nullptr && !EntityFilter::test(*option.mFilters, owner, mob, &candidate))
                continue;
            if (option.mCheckIfOutnumbered && !_isOutnumbered(owner, mob, option))
                continue;
            if (nearest == nullptr || distance < nearestDistance) {
                nearest = &candidate;
                nearestDistance = distance;
                entry = &option;
            }
        }
    };

    const float searchRadius = reach * BOX_CORNER + MAX_BODY_REACH;
    owner.forEachPlayerNear(mob.getPosition(), searchRadius, [&](const ServerPlayer &player) {
        if (isAvoidablePlayer(player))
            consider(player);
    });
    owner.forEachActorNear(mob.getPosition(), searchRadius, consider);

    return nearest;
}

bool AvoidMobTypeGoal::_plan(ServerNetworkHandler &owner, MobActor &mob, const Actor &threat, const Entry &entry) {
    if (!mOptions.mIgnoreVisibility && !mob.canSee(owner, threat))
        return false;

    const Vector3f position = mob.getPosition();
    const Vector3f from = threat.getPosition();
    const Vector3f away(position.x - from.x, 0.0f, position.z - from.z);
    Vector3i spot;
    if (RandomGroundPosition::find(owner.getLevelFor(mob), mob, mOptions.mHorizontalRange, mOptions.mVerticalRange,
                                   &away, avoidMobRandom(), spot)) {
        mDestination = Vector3f((float) spot.x + 0.5f, (float) spot.y, (float) spot.z + 0.5f);
        // never past the threat
        if (distanceSquared(from, mDestination) < distanceSquared(from, position))
            return false;
    } else if (!_fleeStraight(mob, away)) {
        return false;
    }

    mThreatId = threat.getRuntimeId();
    mEntry = &entry;
    return true;
}

// a swimmer or a flyer has no ground to run to
bool AvoidMobTypeGoal::_fleeStraight(const MobActor &mob, const Vector3f &away) {
    if (!mob.canSwim() && !mob.getNavigation().getOptions().mCanFly)
        return false;

    const Vector3f position = mob.getPosition();
    const float length = std::sqrt(away.x * away.x + away.z * away.z);
    const Vector3f direction = length < 0.001f ? Vector3f(1.0f, 0.0f, 0.0f)
                                               : Vector3f(away.x / length, 0.0f, away.z / length);
    mDestination = Vector3f(position.x + direction.x * STRAIGHT_FLEE_DISTANCE, position.y,
                            position.z + direction.z * STRAIGHT_FLEE_DISTANCE);
    return true;
}

bool AvoidMobTypeGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Entry *entry = nullptr;
    const Actor *threat = _findThreat(owner, mob, mOptions.mMaxDistance, entry);
    return threat != nullptr && _plan(owner, mob, *threat, *entry);
}

bool AvoidMobTypeGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Entry *entry = nullptr;
    const Actor *threat = _findThreat(owner, mob, mOptions.mMaxFlee, entry);
    if (threat == nullptr)
        return false;
    if (!mob.getNavigation().isDone())
        return true;
    // still too close at the end of the path: the game draws a spot and does not set off, only a new start does. The
    // mob stands there until a draw fails and the goal starts over
    return _plan(owner, mob, *threat, *entry);
}

void AvoidMobTypeGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mSoundTicks = 0;
    if (mOptions.mRemoveTarget)
        mob.clearTarget();
    mob.setAvoidingMobs(true);
    mob.getNavigation().moveTo(mDestination, mEntry->mWalkSpeed);
}

void AvoidMobTypeGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    const Entry *entry = nullptr;
    const bool escaped = mEntry != nullptr && _findThreat(owner, mob, mOptions.mMaxDistance, entry) == nullptr;
    // out of reach, the mob walks the rest of its path
    if (mEntry != nullptr)
        mob.getNavigation().setSpeed(mEntry->mWalkSpeed);
    mEntry = nullptr;
    mThreatId = 0;
    mob.setAvoidingMobs(false);
    if (escaped)
        EntityEvents::fireTrigger(owner, mob, mOptions.mOnEscape.get());
}

void AvoidMobTypeGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (mEntry == nullptr)
        return;

    if (!mOptions.mSound.empty() && --mSoundTicks <= 0) {
        mSoundTicks = _nextSound();
        mob.playDefinitionSound(owner, mOptions.mSound);
    }

    // set on every tick: a rabbit's hops change the speed of its path
    const Actor *threat = MobActor::findActor(owner, mThreatId);
    if (threat == nullptr)
        return;
    const bool sprints = distanceSquared(mob.getPosition(), threat->getPosition())
                         < mEntry->mSprintDistance * mEntry->mSprintDistance;
    mob.getNavigation().setSpeed(sprints ? mEntry->mSprintSpeed : mEntry->mWalkSpeed);
}
