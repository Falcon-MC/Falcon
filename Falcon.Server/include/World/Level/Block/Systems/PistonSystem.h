#pragma once

#include "World/Level/Block/BlockState.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

class Level;
class PistonArmBlockActor;
class ServerNetworkHandler;

// pushed blocks are held by moving blocks until the arm animation ends in tick()
class PistonSystem {
public:
    static const int MOVE_BLOCK_LIMIT = 12;

    static bool isPiston(const std::string &identifier);

    static bool isSticky(const std::string &identifier);

    static bool isArmCollision(const std::string &identifier);

    static int getPistonFace(const BlockState &state);

    static int getStoredFacing(const BlockState &state);

    // the client draws the arm from the piston's block actor, which one that never moved has not had yet
    static void ensureArm(Level &level, const Vector3i &position, const BlockState &state);

    static bool isExtended(Level &level, const Vector3i &position, const BlockState &state);

    static bool isGettingPower(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state);

    // the piston answers its new power two ticks later
    static void onRedstoneUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state);

    // before the circuit's own tick: the pistons see the power of its last evaluation
    static void tick(ServerNetworkHandler &owner, Level &level);

    static bool isMovingNear(const Level &level, const AxisAlignedBB &area);

    // every move of `level`, or only those touching `columns` (packed chunk x << 32 | z)
    static void finishMoves(ServerNetworkHandler &owner, Level &level,
                            const std::unordered_set<int64_t> *columns = nullptr);

    // the block actor of a piston loaded in the middle of its move
    static void resumeMove(Level &level, const Vector3i &position, const PistonArmBlockActor &arm);

    static void settleLeaving(ServerNetworkHandler &owner, Level &level, const std::unordered_set<int64_t> &columns);

    static bool isMovingInto(const Level &level, const Vector3i &position);

    // the level is going away: moves its last updates started are dropped with it
    static void forgetLevel(const Level &level);

    static void onBlockBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state);

    static bool canBePushed(const BlockState &state);

    static bool canBePulled(const BlockState &state);

    static bool breaksWhenMoved(const BlockState &state);

    static bool canSticksBlock(const BlockState &state);

private:
    static void _checkState(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state);

    static bool _doMove(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        bool extending);
};
