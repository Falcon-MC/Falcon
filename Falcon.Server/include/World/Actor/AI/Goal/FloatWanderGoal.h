#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>

class Level;

// minecraft:behavior.float_wander: drifts from one open spot to the next without a path nor a move control
class FloatWanderGoal : public Goal {
public:
    struct Settings {
        float mHorizontalRange = 10.0f;
        float mVerticalRange = 7.0f;
        float mVerticalOffset = 0.0f;
        // seconds on the way to one spot, with random_reselect only
        float mMinDuration = 0.0f;
        float mMaxDuration = 0.0f;
        float mHomeRadius = 0.0f;
        // navigate_around_surface: a spot needs a block this near
        int32_t mSurfaceHorizontalRange = 0;
        int32_t mSurfaceVerticalRange = 0;
        bool mRandomReselect = false;
        bool mMustReach = false;
        bool mAroundSurface = false;
        bool mThroughLiquids = false;
        bool mHasMoveControl = true;
    };

    explicit FloatWanderGoal(const Settings &settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

    // one tick of push along delta, a tenth of a block away at least
    static void push(MobActor &mob, const Vector3f &delta, float speedMultiplier);

private:
    void _selectSpot(Level &level, const MobActor &mob);

    Vector3f _randomSpot(const MobActor &mob) const;

    bool _isNearSurface(Level &level, const Vector3f &spot) const;

    bool _canReach(Level &level, const MobActor &mob) const;

    Settings mSettings;
    Vector3f mSpot;
    int32_t mRemainingTicks = 0;
};
