#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"
#include "Core/Math/Vector3f.h"

#include <memory>
#include <optional>
#include <utility>

class JumpControl;
class MobActor;
class MoveControlKind;
class ServerNetworkHandler;

// what a mob wants to reach; its minecraft:movement.* component says how it gets there
class MoveControl {
public:
    // speed multiplies minecraft:movement; some kinds forget the position after one tick
    void setWantedPosition(const Vector3f &position, float speed);

    void stop() {
        mHasWanted = false;
    }

    bool hasWanted() const {
        return mHasWanted;
    }

    const Vector3f &getWantedPosition() const {
        return mWantedPosition;
    }

    float getSpeed() const {
        return mSpeed;
    }

    void setSpeed(float speed) {
        mSpeed = speed;
    }

    // degrees per tick
    float getMaxTurn() const {
        return mDefinition.has_value() ? mDefinition->mMaxTurn : EntityDefinitions::MovementControl().mMaxTurn;
    }

    // a dolphin leaps out of the water on its next tick
    void requestBreach() {
        mBreachRequested = true;
    }

    bool takeBreachRequest() {
        return std::exchange(mBreachRequested, false);
    }

    // the speed a walk has worked up to
    float getPace() const {
        return mPace;
    }

    void setPace(float pace) {
        mPace = pace;
    }

    // the game raises the flag for swimmers only
    bool isMoving() const {
        return mMoving;
    }

    void setMoving(bool moving) {
        mMoving = moving;
    }

    // nothing here moves a mob without a movement component: its goals push it, or nothing does
    void setDefinition(const std::optional<EntityDefinitions::MovementControl> &definition);

    void tick(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl);

    // minecraft:movement with the effects and the modifiers the mob has
    static float movementOf(const MobActor &mob);

private:
    std::optional<EntityDefinitions::MovementControl> mDefinition;
    std::shared_ptr<MoveControlKind> mKind;
    Vector3f mWantedPosition;
    float mSpeed = 0.0f;
    float mPace = 0.0f;
    bool mHasWanted = false;
    bool mBreachRequested = false;
    bool mMoving = false;
};
