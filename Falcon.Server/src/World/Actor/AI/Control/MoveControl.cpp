#include "World/Actor/AI/Control/MoveControl.h"

#include "World/Actor/AI/Control/JumpControl.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>

namespace {
    const float PRECISION = 1.0e-5f;
    const float SPEED_FACTOR = 0.33f;
    const float SATURATED_SPEED_RATIO = 0.4756f;
    const float MIN_JUMP_HEIGHT = 0.01f;
    const float MAX_JUMP_HEIGHT = 1.1f;
    const float FLY_APPROACH_FACTOR = 0.25f;
    const float FLY_STEERING = 0.3f;
    const char *const UNDERWATER_MOVEMENT_COMPONENT = "minecraft:underwater_movement";
    const char *const LAVA_MOVEMENT_COMPONENT = "minecraft:lava_movement";
}

void MoveControl::setWantedPosition(const Vector3f &position, float speed) {
    mWantedPosition = position;
    mSpeed = speed;
    mHasWanted = true;
}

void MoveControl::stop() {
    mHasWanted = false;
}

void MoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl) {
    _tick(owner, mob, jumpControl, mob.getNavigation().getOptions());
}

void MoveControl::_tick(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl,
                        const PathOptions &navigation) {
    mMoving = false;

    if (!mHasWanted)
        return;

    if (mFlying) {
        _tickFlying(mob);
        return;
    }

    const Vector3f motion = mob.getMotion();
    const LiquidContact feet = LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition());
    const bool inWater = feet.water;
    if (inWater && mob.canSwim()) {
        _tickSwimming(mob);
        return;
    }
    // a mob without gravity has no jump arc to wait out; a lava walker rising in lava has none either
    const bool lavaWalking = feet.lava && navigation.mCanWalkInLava;
    if (mob.hasGravity() && !jumpControl.isCoolingDown() && !mob.isOnGround() && !inWater && !lavaWalking
        && motion.y > 0.0f)
        return;

    const float speed = mSpeed * mob.getMovementSpeedMultiplier() * mob.getMovementModifierScale()
                        * (lavaWalking ? _lavaSpeedRatio(mob) : 1.0f);
    if (motion.x * motion.x + motion.z * motion.z > speed * speed * SATURATED_SPEED_RATIO)
        return;

    const Vector3f position = mob.getPosition();
    const float relativeX = mWantedPosition.x - position.x;
    const float relativeZ = mWantedPosition.z - position.z;
    const float lengthSquared = relativeX * relativeX + relativeZ * relativeZ;
    if (lengthSquared < PRECISION) {
        stop();
        return;
    }

    const float length = std::sqrt(lengthSquared);
    const float scale = speed / length * SPEED_FACTOR;
    const float dx = relativeX * scale;
    const float dz = relativeZ * scale;

    if (mob.isOnGround() && !jumpControl.isCoolingDown())
        _tryJump(owner, mob, jumpControl, dx, dz);

    mob.setMotion(Vector3f(motion.x + dx, motion.y, motion.z + dz));
    mMoving = true;

    if (length < speed)
        stop();
}

void MoveControl::_tickSwimming(MobActor &mob) {
    const json::Value *underwater = mob.getComponent(UNDERWATER_MOVEMENT_COMPONENT);
    const json::Value *value = underwater == nullptr ? nullptr : underwater->get("value");
    const float walkSpeed = mob.getMovementSpeed();
    const float multiplier = walkSpeed > 0.0f ? mSpeed / walkSpeed : 1.0f;
    const float swimSpeed = value == nullptr ? mSpeed : (float) value->number(mSpeed) * multiplier;
    _steerTowards(mob, swimSpeed * mob.getMovementSpeedMultiplier() * mob.getMovementModifierScale() * SPEED_FACTOR);
}

// the game moves a mob in lava at its minecraft:lava_movement speed in place of minecraft:movement
float MoveControl::_lavaSpeedRatio(const MobActor &mob) {
    const json::Value *lava = mob.getComponent(LAVA_MOVEMENT_COMPONENT);
    const json::Value *value = lava == nullptr ? nullptr : lava->get("value");
    const float walkSpeed = mob.getMovementSpeed();
    return value == nullptr || walkSpeed <= 0.0f ? 1.0f : (float) value->number(walkSpeed) / walkSpeed;
}

void MoveControl::_tickFlying(MobActor &mob) {
    _steerTowards(mob, mSpeed * mob.getMovementSpeedMultiplier() * SPEED_FACTOR);
}

void MoveControl::_steerTowards(MobActor &mob, float cruise) {
    const Vector3f position = mob.getPosition();
    const float relativeX = mWantedPosition.x - position.x;
    const float relativeY = mWantedPosition.y - position.y;
    const float relativeZ = mWantedPosition.z - position.z;
    const float length = std::sqrt(relativeX * relativeX + relativeY * relativeY + relativeZ * relativeZ);

    if (length < std::max(cruise, PRECISION)) {
        mob.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        stop();
        return;
    }

    const float wanted = std::min(cruise, length * FLY_APPROACH_FACTOR) / length;
    const Vector3f motion = mob.getMotion();
    mob.setMotion(Vector3f(motion.x + (relativeX * wanted - motion.x) * FLY_STEERING,
                           motion.y + (relativeY * wanted - motion.y) * FLY_STEERING,
                           motion.z + (relativeZ * wanted - motion.z) * FLY_STEERING));
    mMoving = true;
}

void MoveControl::_tryJump(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl, float dx,
                           float dz) const {
    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob).offset(dx, 0.0f, dz);
    Level &level = owner.getLevelFor(mob);

    const int32_t minX = (int32_t) std::floor(box.mMinX);
    const int32_t minY = std::max((int32_t) std::floor(box.mMinY) - 1, LevelChunk::MIN_Y);
    const int32_t minZ = (int32_t) std::floor(box.mMinZ);
    const int32_t maxX = (int32_t) std::floor(box.mMaxX);
    const int32_t maxY = std::min((int32_t) std::floor(box.mMaxY), LevelChunk::MAX_Y);
    const int32_t maxZ = (int32_t) std::floor(box.mMaxZ);

    float top = 0.0f;
    bool blocked = false;
    for (int32_t x = minX; x <= maxX; ++x) {
        for (int32_t z = minZ; z <= maxZ; ++z) {
            for (int32_t y = minY; y <= maxY; ++y) {
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr)
                    continue;

                const AxisAlignedBB shape = BlockShape::getShapeAt(*state, x, y, z, &mob);
                if (shape.mMaxY <= shape.mMinY || !shape.intersectsWith(box))
                    continue;

                blocked = true;
                if (shape.mMaxY > top)
                    top = shape.mMaxY;
            }
        }
    }

    if (!blocked)
        return;

    const float height = top - mob.getPosition().y;
    if (height > MIN_JUMP_HEIGHT && height <= MAX_JUMP_HEIGHT)
        jumpControl.jump(height);
}
