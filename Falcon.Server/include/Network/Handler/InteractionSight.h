#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

class BlockState;
class Level;
class ServerActor;
class ServerPlayer;

// what a player can point at: the crosshair of a client stops at the first block, a modified one reaches past it
class InteractionSight {
public:
    // the blocks a modified client opens through walls: those that hold something or open a window, and the blocks of
    // packs, which may do either
    static bool isContainer(const BlockState &state);

    // clientPosition: the client's own when it clicked, at the height of the eyes; clickPosition: from the corner of
    // the block
    static bool seesBlock(Level &level, const ServerPlayer &player, const Vector3i &position, const BlockState &state,
                          const Vector3f &clientPosition, const Vector3f &clickPosition);

    static bool seesActor(Level &level, const ServerPlayer &player, const ServerActor &actor,
                          const Vector3f &clientPosition, const Vector3f &clickPosition);
};
