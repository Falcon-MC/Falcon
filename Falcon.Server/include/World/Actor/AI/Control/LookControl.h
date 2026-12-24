#pragma once

#include "Core/Math/Vector3f.h"

class Actor;
class MobActor;

class LookControl {
public:
    // degrees a tick, what the game's goals ask for most
    static constexpr float DEFAULT_YAW_RATE = 10.0f;
    // the mob's own rate, MobActor::getMaxHeadPitch
    static constexpr float MOB_PITCH_RATE = -1.0f;

    // for the next look tick only: a goal asks again every tick it looks
    void setLookAt(const Vector3f &position, float yawRate = DEFAULT_YAW_RATE, float pitchRate = MOB_PITCH_RATE);

    // above the actor's position, as high as its head
    void setLookAt(const Actor &target, float yawRate = DEFAULT_YAW_RATE, float pitchRate = MOB_PITCH_RATE);

    // angles in place of a position; the position goes first when both are wanted
    void setWantedRotation(float pitch, float yaw, float yawRate, float pitchRate);

    void clear();

    // does nothing, kept for the goals of internal plugins: the pitch now always follows the look
    void setPitchEnabled(bool) {}

    bool hasLookAt() const {
        return mHasLookAt;
    }

    const Vector3f &getLookAt() const {
        return mLookAt;
    }

    bool hasWantedRotation() const {
        return mHasWantedRotation;
    }

    float getWantedYaw() const {
        return mWantedYaw;
    }

    void tick(MobActor &mob);

    static Vector3f headOf(const Actor &actor);

    // the short way round, by at most `limit` degrees
    static float turnTowards(float from, float to, float limit);

    static float yawTowards(const Vector3f &from, const Vector3f &to);

    static float pitchTowards(const Vector3f &from, const Vector3f &to);

private:
    Vector3f mLookAt;
    float mWantedPitch = 0.0f;
    float mWantedYaw = 0.0f;
    float mYawRate = DEFAULT_YAW_RATE;
    float mPitchRate = MOB_PITCH_RATE;
    bool mHasLookAt = false;
    bool mHasWantedRotation = false;
};
