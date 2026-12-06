#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <optional>
#include <vector>

class Level;
class StructureFeature;

class FindUnderwaterTreasureGoal final : public Goal {
public:
    FindUnderwaterTreasureGoal(float speed, int32_t searchRange, float stopDistance);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    struct Candidate {
        const StructureFeature *mFeature;
        int32_t mChunkX;
        int32_t mChunkZ;
        float mDistanceSquared;
    };

    std::optional<Vector3f> _findChest(Level &level, const Vector3f &position) const;
    void _findCandidates(Level &level);
    void _finish(ServerNetworkHandler &owner, MobActor &mob);
    std::optional<Vector3f> _swimTarget(Level &level, const Vector3f &position) const;

    float mSpeed;
    int32_t mSearchRange;
    float mStopDistanceSquared;
    std::optional<Vector3f> mOrigin;
    std::optional<Vector3f> mDestination;
    std::optional<Vector3f> mPreviousPosition;
    std::vector<Candidate> mCandidates;
    int32_t mTicksUntilRepath = 0;
    int32_t mMisses = 0;
    bool mFoundChest = false;
};
