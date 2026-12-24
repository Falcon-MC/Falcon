#pragma once

#include "World/Level/Block/BlockView.h"

class Actor;
struct PlayerMovementContext;

class ClimbOutOfLiquidSystem {
public:
    static constexpr float RISE = 0.6f;
    static constexpr float SPEED = 0.3f;

    static void tick(PlayerMovementContext &context);

    // no block and no liquid in the box the actor would climb into
    static bool isFree(const BlockView &blocks, const AxisAlignedBB &probe, const Actor *actor);
};
