#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "World/Actor/Definition/EntityDefinitions.h"

#include <vector>

class MobActor;
class ServerNetworkHandler;

// minecraft:trail: blocks left where the mob goes, after it moved this tick
class MobTrail {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob);

    // the positions the trail tries, before its placement conditions and checks
    static std::vector<Vector3i> positionsOf(const EntityDefinitions::Trail &trail, const Vector3f &position,
                                             const Vector3f &rotation);

private:
    void _place(ServerNetworkHandler &owner, MobActor &mob, const EntityDefinitions::Trail &trail);

    Vector3i mLastBlock;
    bool mStarted = false;
    bool mWasOnGround = false;
};
