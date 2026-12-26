#pragma once

#include "Core/Math/Vector3f.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "World/Actor/Movement/HeldKeys.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Movement/PlayerMovementRegistry.h"

#include <cstdint>

class ServerNetworkHandler;
class ServerPlayer;

// a player moved ahead of its client with the steps the server moves players with, on a body of its own: nothing of the
// player changes. what only an input can tell is left as it is: flight, gliding, the pose
class PlayerMovementReplay {
public:
    struct Body {
        Vector3f mFeet;
        // for the next tick
        Vector3f mVelocity;
        bool mOnGround = false;
        int32_t mJumpDelay = 0;
    };

    PlayerMovementReplay(ServerNetworkHandler &owner, ServerPlayer &player, const HeldKeys &keys, int64_t inputTick);

    PlayerMovementReplay(const PlayerMovementReplay &) = delete;

    PlayerMovementReplay &operator=(const PlayerMovementReplay &) = delete;

    static HeldKeys keysOf(const ServerPlayer &player, const PlayerAuthInputPacket &packet);

    // one tick
    void advance(Body &body);

    // what the way a body made in a tick leaves it for the next one
    Vector3f velocityAfter(const Body &before, const Vector3f &to, bool onGround);

private:
    PlayerMovementContext _open(ServerNetworkHandler &owner, ServerPlayer &player, const HeldKeys &keys);

    void _begin(const Body &body);

    void _collide();

    void _slowDown();

    PlayerAuthInputPacket mInput;
    Vector3f mReported;
    PlayerMovementRegistry mRegistry;
    PlayerMovementContext mContext;
    bool mSprinting = false;
};
