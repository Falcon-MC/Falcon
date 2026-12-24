#include "World/Actor/AI/Goal/FloatWanderGoal.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Level.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace {
    const float TICKS_PER_SECOND = 20.0f;
    const float MIN_SPOT_DISTANCE = 1.0f;
    const float MIN_PUSH_DISTANCE = 0.1f;
    const int32_t SURFACE_ATTEMPTS = 64;

    float randomBetween(float minimum, float maximum) {
        static std::mt19937 generator(std::random_device{}());
        return minimum + (maximum - minimum) * std::uniform_real_distribution<float>(0.0f, 1.0f)(generator);
    }

    const BlockState *blockAt(Level &level, const Vector3f &position, int32_t dx, int32_t dy, int32_t dz) {
        return level.peekBlockPtr((int32_t) std::floor(position.x) + dx, (int32_t) std::floor(position.y) + dy,
                                  (int32_t) std::floor(position.z) + dz);
    }

    bool isAir(Level &level, const Vector3f &position) {
        const BlockState *state = blockAt(level, position, 0, 0, 0);
        return state != nullptr && state->mName == BlockNames::AIR;
    }

    bool touchesLiquid(Level &level, const AxisAlignedBB &box) {
        for (int32_t x = (int32_t) std::floor(box.mMinX); x <= (int32_t) std::floor(box.mMaxX); ++x) {
            for (int32_t y = (int32_t) std::floor(box.mMinY); y <= (int32_t) std::floor(box.mMaxY); ++y) {
                for (int32_t z = (int32_t) std::floor(box.mMinZ); z <= (int32_t) std::floor(box.mMaxZ); ++z) {
                    const BlockState *state = level.peekBlockPtr(x, y, z);
                    if (state != nullptr && LiquidView(*state).isLiquid())
                        return true;
                }
            }
        }
        return false;
    }
}

FloatWanderGoal::FloatWanderGoal(const Settings &settings) : mSettings(settings) {
    setRequiredControlFlags(settings.mHasMoveControl ? (uint8_t) GoalControlFlag::Move : 0);
}

bool FloatWanderGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    return !mob.getFlags().get(ActorFlag::Resting);
}

void FloatWanderGoal::push(MobActor &mob, const Vector3f &delta, float speedMultiplier) {
    const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    const float scale = MoveControl::movementOf(mob) * speedMultiplier / std::max(MIN_PUSH_DISTANCE, length);
    const Vector3f motion = mob.getMotion();
    mob.setMotion(Vector3f(motion.x + delta.x * scale, motion.y + delta.y * scale, motion.z + delta.z * scale));
}

void FloatWanderGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    Level &level = owner.getLevelFor(mob);
    const Vector3f position = mob.getPosition();
    const float distance = std::sqrt(VectorMath::distanceSquared(position, mSpot));
    bool keeps = distance >= MIN_SPOT_DISTANCE && distance <= mob.getFollowRange() && isAir(level, mSpot)
                 && (!mSettings.mMustReach || _canReach(level, mob));
    if (mSettings.mRandomReselect && mRemainingTicks-- <= 0) {
        mRemainingTicks = (int32_t) (randomBetween(mSettings.mMinDuration, mSettings.mMaxDuration) * TICKS_PER_SECOND);
        keeps = false;
    }

    if (!keeps) {
        _selectSpot(level, mob);
        if (mSettings.mMustReach && !_canReach(level, mob)) {
            mSpot = position;
            return;
        }
        if (!isAir(level, mSpot))
            return;
    }
    push(mob, Vector3f(mSpot.x - position.x, mSpot.y - position.y, mSpot.z - position.z), 1.0f);
}

void FloatWanderGoal::_selectSpot(Level &level, const MobActor &mob) {
    mSpot = _randomSpot(mob);
    if (!mSettings.mAroundSurface)
        return;

    for (int32_t attempt = 0; attempt < SURFACE_ATTEMPTS; ++attempt) {
        if (isAir(level, mSpot) && _isNearSurface(level, mSpot))
            return;
        mSpot = _randomSpot(mob);
    }

    // nothing but sky around: down
    const float height = mob.getPosition().y;
    if (mSpot.y > (float) level.getHeightAt((int32_t) std::floor(mSpot.x), (int32_t) std::floor(mSpot.z)))
        mSpot.y = height - std::fabs(height - mSpot.y);
}

Vector3f FloatWanderGoal::_randomSpot(const MobActor &mob) const {
    const Vector3f position = mob.getPosition();
    const float horizontal = mSettings.mHorizontalRange;
    const float vertical = mSettings.mVerticalRange;
    const Vector3f spot(position.x + randomBetween(-horizontal, horizontal),
                        position.y + randomBetween(-vertical, vertical) + mSettings.mVerticalOffset,
                        position.z + randomBetween(-horizontal, horizontal));
    const float radius = mSettings.mHomeRadius;
    if (radius > 0.0f && mob.hasHome()
        && VectorMath::distanceSquared(spot, mob.getHomePosition()) > radius * radius)
        return position;
    return spot;
}

bool FloatWanderGoal::_isNearSurface(Level &level, const Vector3f &spot) const {
    if (mSettings.mSurfaceHorizontalRange <= 0 || mSettings.mSurfaceVerticalRange <= 0)
        return true;

    const auto isSurface = [&](int32_t dx, int32_t dy, int32_t dz) {
        const BlockState *state = blockAt(level, spot, dx, dy, dz);
        return state != nullptr && state->mName != BlockNames::AIR;
    };
    for (int32_t step = 1; step < mSettings.mSurfaceVerticalRange; ++step) {
        if (isSurface(0, step, 0) || isSurface(0, -step, 0))
            return true;
    }
    for (int32_t step = 1; step < mSettings.mSurfaceHorizontalRange; ++step) {
        if (isSurface(step, 0, 0) || isSurface(-step, 0, 0) || isSurface(0, 0, step) || isSurface(0, 0, -step))
            return true;
    }
    return false;
}

bool FloatWanderGoal::_canReach(Level &level, const MobActor &mob) const {
    const Vector3f position = mob.getPosition();
    const float distance = std::sqrt(VectorMath::distanceSquared(position, mSpot));
    AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob);
    for (int32_t step = 1; (float) step < distance; ++step) {
        box = box.offset((mSpot.x - position.x) / distance, (mSpot.y - position.y) / distance,
                         (mSpot.z - position.z) / distance);
        if ((!mSettings.mThroughLiquids && touchesLiquid(level, box)) || MovementPhysics::collides(level, box, &mob))
            return false;
    }
    return true;
}
