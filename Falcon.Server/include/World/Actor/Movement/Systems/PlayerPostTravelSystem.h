#pragma once

struct PlayerMovementContext;

class PlayerPostTravelSystem {
public:
    static void tick(PlayerMovementContext &context);

    // the slime and the honey walked on or slid along; writes nothing to the player
    static void slowOnBlocks(PlayerMovementContext &context);
};
