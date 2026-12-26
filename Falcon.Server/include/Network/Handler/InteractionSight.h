#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

class BlockState;
class Level;
class ServerPlayer;

// what a player can point at: the crosshair of a client stops at the first block, a modified one reaches past it
class InteractionSight {
public:
    // clickPosition: where the client says it clicked, from the corner of the block
    static bool seesBlock(Level &level, const ServerPlayer &player, const Vector3i &position, const BlockState &state,
                          const Vector3f &clickPosition);

    static bool seesBox(Level &level, const ServerPlayer &player, const AxisAlignedBB &box);
};
