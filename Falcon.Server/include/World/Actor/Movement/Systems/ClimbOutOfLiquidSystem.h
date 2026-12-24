#pragma once

class Actor;
struct AxisAlignedBB;
class Level;
struct PlayerMovementContext;

class ClimbOutOfLiquidSystem {
public:
    static constexpr float RISE = 0.6f;
    static constexpr float SPEED = 0.3f;

    static void tick(PlayerMovementContext &context);

    // no block and no liquid in the box the actor would climb into
    static bool isFree(Level &level, const AxisAlignedBB &probe, const Actor *actor);
};
