#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <cstdint>
#include <optional>

class FollowOwnerGoal : public Goal {
public:
    enum class Destination { Owner, OwnerUnlessNoteBlock, NoteBlock };

    FollowOwnerGoal(float speed, float startDistance, float stopDistance, Destination destination = Destination::Owner);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    std::optional<Vector3f> _target(ServerNetworkHandler &owner, MobActor &mob) const;

    float mSpeed;
    float mStartDistance;
    float mStopDistance;
    Destination mDestination;
    int32_t mTicksUntilRepath = 0;
};
