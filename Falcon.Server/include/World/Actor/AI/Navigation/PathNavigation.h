#pragma once

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathFollower.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <optional>
#include <utility>

class Actor;
class MobActor;
class MoveControl;
class ServerNetworkHandler;

class PathNavigation {
public:
    // the path is searched on the navigation's next tick; the mob keeps following the one it has until then, and after
    // when there is no way to the target; endRadius: how close to its last point the path is over, 0 for the reach of
    // the other points
    void moveTo(const Vector3f &target, float speed, float endRadius = 0.0f);

    // where it is now; a flier goes for the middle of it
    void moveTo(const Actor &target, float speed);

    void stop(MobActor &mob);

    bool isDone() const {
        return !mNeedsPath && mPath.isDone();
    }

    const Path *getPath() const {
        return mNeedsPath || mPath.isDone() ? nullptr : &mPath;
    }

    // the one the mob is on, a new one asked for or not
    const Path &getFollowedPath() const {
        return mPath;
    }

    // whatever stood at the current point is gone
    void skipPoint() {
        mPath.advance();
    }

    void setOptions(PathOptions options) {
        mOptions = std::move(options);
        mFollower = nullptr;
    }

    const PathOptions &getOptions() const {
        return mOptions;
    }

    // minecraft:navigation.fly holds its mob in the air while it follows a path
    bool suspendsGravity() const {
        return mSuspendsGravity;
    }

    // until the next path: a rabbit stands still between two hops
    void setSpeed(float speed) {
        mSpeed = speed;
    }

    void tick(ServerNetworkHandler &owner, MobActor &mob);

private:
    friend class ServerNetworkHandler;

    void _stop(MoveControl &moveControl);

    // false when the tick had no search left for the path it wants
    bool _tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &moveControl);

    // false when the tick has no search left
    bool _search(PathFollower::Step &step);

    // drops the end of the path under an open sky, by day, for a mob that is out of the sun
    void _keepOutOfTheSun(PathFollower::Step &step);

    void _follow(PathFollower::Step &step, MoveControl &moveControl);

    Path mPath;
    PathOptions mOptions;
    // of the mob's component, looked up when first needed
    const PathFollower *mFollower = nullptr;
    Vector3f mTarget;
    float mTargetSpeed = 0.0f;
    float mTargetEndRadius = 0.0f;
    bool mTargetIsActor = false;
    float mSpeed = 0.0f;
    float mEndRadius = 0.0f;
    bool mNeedsPath = false;
    bool mSuspendsGravity = false;
    std::optional<Vector3i> mDestination;
    int32_t mTick = 0;
    int32_t mCheckTick = 0;
    Vector3f mCheckPosition;
};
