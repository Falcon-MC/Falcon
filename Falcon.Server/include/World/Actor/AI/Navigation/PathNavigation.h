#pragma once

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <utility>

class MobActor;
class MoveControl;
class ServerNetworkHandler;

class PathNavigation {
public:
    void moveTo(const Vector3f &target, float speed);

    void stop(MobActor &mob);

    bool isDone() const {
        return !mHasTarget;
    }

    const Path *getPath() const {
        return mHasTarget && !mNeedsPath ? &mPath : nullptr;
    }

    void setOptions(PathOptions options) {
        mOptions = std::move(options);
    }

    const PathOptions &getOptions() const {
        return mOptions;
    }

    void tick(ServerNetworkHandler &owner, MobActor &mob);

private:
    friend class ServerNetworkHandler;

    void _stop(MoveControl &moveControl);

    void _tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &moveControl);

    void _checkStuck(const MobActor &mob, MoveControl &moveControl, bool freeMoving);

    Path mPath;
    PathOptions mOptions;
    Vector3f mTarget;
    Vector3f mLastPosition;
    float mSpeed = 0.0f;
    bool mHasTarget = false;
    bool mNeedsPath = false;
    int32_t mStuckTicks = 0;
    int32_t mRepaths = 0;
};
