#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "World/Level/Block/BlockView.h"

class Actor;
struct DepenetrationComponent;

// the game's box against terrain: axis moves with penetration recovery, step-up, collision flags
namespace BlockCollisionEngine {

    struct Result {
        Vector3f mRequested;
        Vector3f mMoved;
        AxisAlignedBB mBox;
        bool mCollidedX = false;
        bool mCollidedY = false;
        bool mCollidedZ = false;
        bool mOnGround = false;
        bool mStepped = false;
        // against an unloaded chunk the game leaves the horizontal velocity alone
        bool mKeepsHorizontalVelocity = false;
        float mPenetration = 0.0f;
    };

    // flying: a flying mover steps up without standing on the ground
    // descending: the mover climbs down through the blocks that would carry it
    Result move(const BlockView &blocks, const AxisAlignedBB &start, const Vector3f &delta, float stepHeight,
                bool wasOnGround, bool flying, bool pushedToClosestSpace, bool descending,
                DepenetrationComponent &recovery, const Actor *actor);

    // a shape the box is inside of still pushes it out on the next move
    bool pushesOut(const DepenetrationComponent &recovery);

    // feet centre of a moved box, rounded the way the game does
    Vector3f feetOf(const AxisAlignedBB &box);
}
